// SPDX-License-Identifier: GPL-2.0
/*
 * M2C（2026-11-16）：CPU 頻率上限跟著電池電壓走（開機初期固定上限＋之後依 VBAT 下陷自動升降）。
 *
 * 測試台（電池座接電源供應器、約 0.8 Ω；充電器 A 轉 C 在 1 A 左右 VBUS 就掉到 4.2 V 附近）上，openSUSE、Fedora 等
 * systemd 開機約 7 秒 udev 8 核全速並行載入模組、桌面登入時（SD 52 MB/s 讀取＋全速 CPU）尖峰電流讓 VBAT 掉到 UVLO
 * （POR_OFF_FLAG 0x2800）重開。VBUS 能給的電有限，其餘從電池座抽，電池座內阻大，負載一大電壓就掉。
 *
 * 每個 cpufreq policy 建立時加一個 FREQ_QOS_MAX 要求（之後才上線的 CPU、maxcpus=、udev 自動上線一樣套用）：
 *   - 開機後 120 秒固定 1228800 kHz（與 m2c-usba-host 的開機上限相同；實測 8 核滿載電池座只要 -125 mA）；
 *   - 之後每 200 ms 讀 sc27xx-fgu 的 VBAT：低於 3.60 V 降一級、低於 3.40 V 直接降到最低級；
 *     連續 5 秒高於 3.80 V 才升一級。電源夠時（VBAT 不下陷）就是不限速。真電池只有低電量重負載才會降，也避免掉電。
 *   - 電池路徑內阻上限：電壓迴圈 200 ms 一次，擋不住「閒置瞬間跳到 8 核全速」的負載階躍（11-16 實測直接 UVLO），
 *     所以同時用 FGU 的電壓、電流變化估電池路徑內阻（ΔV/ΔI，電流變化超過 200 mA 才算）：超過 450 mΩ（測試台約 880 mΩ，
 *     真電池約 100～250 mΩ）或還沒估到時，上限最高只到 1536000 kHz（測試台 8 核滿載 VBAT 最低 3.71 V、1.8 GHz 3.59 V、全速 UVLO）。
 * 用 QoS 而不是改 scaling_max_freq：使用者與服務（m2c-usba-host）的 scaling_max_freq 照常生效、不會被這裡蓋掉。
 * 核心參數 m2c.bootcap=<kHz>[,<秒>]（開機上限；0 關掉整個功能）、m2c.powercap=0 只關執行中的電壓調整。
 */
#include <linux/cpufreq.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/pm_qos.h>
#include <linux/power_supply.h>
#include <linux/math64.h>
#include <linux/slab.h>
#include <linux/workqueue.h>

static unsigned int m2c_bootcap_khz = 1228800;
static unsigned int m2c_bootcap_sec = 120;
static bool m2c_powercap_on = true;
static DEFINE_MUTEX(m2c_bootcap_lock);

/* 上限級距（kHz）：0＝不限；QoS 會夾到各 cluster 實際有的頻率 */
static const s32 m2c_levels[] = { FREQ_QOS_MAX_DEFAULT_VALUE, 2000000, 1800000, 1536000, 1228800, 936000 };
#define M2C_LEVEL_LAST	(ARRAY_SIZE(m2c_levels) - 1)
#define M2C_V_DOWN	3600000
#define M2C_V_EMERG	3400000
#define M2C_V_UP	3800000
#define M2C_UP_TICKS	25	/* 5 秒 */
#define M2C_TICK_MS	200
#define M2C_WEAK_LEVEL	3	/* 1536000 kHz */
#define M2C_WEAK_MOHM	450

static int m2c_level = 3;	/* 執行中的級距（開機期間另由 m2c_booting 固定）；從內阻上限開始 */
static bool m2c_booting = true;
static int m2c_up_cnt;
static struct power_supply *m2c_fgu;
static int m2c_prev_uv, m2c_prev_ua;
static int m2c_r_mohm;		/* 電池路徑內阻估計（0＝還沒估到） */
static int m2c_ceiling = M2C_WEAK_LEVEL;	/* 執行中上限最高到哪一級（0＝不限） */

struct m2c_bootcap_req {
	struct list_head node;
	struct freq_qos_request req;
};
static LIST_HEAD(m2c_bootcap_reqs);

static int __init m2c_bootcap_setup(char *s)
{
	unsigned int khz = 0, sec = 0;

	if (sscanf(s, "%u,%u", &khz, &sec) >= 1) {
		m2c_bootcap_khz = khz;
		if (sec)
			m2c_bootcap_sec = sec;
	}
	return 1;
}
__setup("m2c.bootcap=", m2c_bootcap_setup);

static int __init m2c_powercap_setup(char *s)
{
	m2c_powercap_on = !(s[0] == '0' && s[1] == '\0');
	return 1;
}
__setup("m2c.powercap=", m2c_powercap_setup);

static s32 m2c_cur_khz(void)
{
	s32 v = m2c_levels[m2c_level];

	if (m2c_booting && (s32)m2c_bootcap_khz < v)
		v = m2c_bootcap_khz;
	return v;
}

/* 呼叫時持有 m2c_bootcap_lock */
static void m2c_apply(void)
{
	struct m2c_bootcap_req *r;
	s32 v = m2c_cur_khz();

	list_for_each_entry(r, &m2c_bootcap_reqs, node)
		freq_qos_update_request(&r->req, v);
}

static int m2c_bootcap_notify(struct notifier_block *nb, unsigned long event, void *data)
{
	struct cpufreq_policy *policy = data;
	struct m2c_bootcap_req *r;

	if (event != CPUFREQ_CREATE_POLICY)
		return NOTIFY_OK;
	mutex_lock(&m2c_bootcap_lock);
	r = kzalloc(sizeof(*r), GFP_KERNEL);
	if (r && freq_qos_add_request(&policy->constraints, &r->req, FREQ_QOS_MAX, m2c_cur_khz()) >= 0) {
		list_add(&r->node, &m2c_bootcap_reqs);
		pr_info("m2c-bootcap: cpu%u policy capped at %d kHz (boot %u s, then by battery voltage)\n",
			policy->cpu, m2c_cur_khz(), m2c_bootcap_sec);
	} else {
		kfree(r);
	}
	mutex_unlock(&m2c_bootcap_lock);
	return NOTIFY_OK;
}

static struct notifier_block m2c_bootcap_nb = {
	.notifier_call = m2c_bootcap_notify,
};

static void m2c_powercap_work_fn(struct work_struct *work);
static DECLARE_DELAYED_WORK(m2c_powercap_work, m2c_powercap_work_fn);

static void m2c_powercap_work_fn(struct work_struct *work)
{
	union power_supply_propval val;
	int old, uv, ua, ceiling;

	if (!m2c_fgu)
		m2c_fgu = power_supply_get_by_name("sc27xx-fgu");
	if (!m2c_fgu || power_supply_get_property(m2c_fgu, POWER_SUPPLY_PROP_VOLTAGE_NOW, &val))
		goto again;
	uv = val.intval;
	if (uv <= 0)
		goto again;
	ua = power_supply_get_property(m2c_fgu, POWER_SUPPLY_PROP_CURRENT_NOW, &val) ? 0 : val.intval;

	/* 內阻估計：電流變化夠大才算（同號：放電變大時電壓下降），指數平均 */
	if (m2c_prev_uv && ua) {
		int di = ua - m2c_prev_ua, dv = uv - m2c_prev_uv;

		if (abs(di) > 200000 && abs(dv) < 1500000 && ((di > 0) == (dv > 0) || dv == 0)) {
			int r = (int)div_s64((s64)abs(dv) * 1000, abs(di));

			if (r < 3000)
				m2c_r_mohm = m2c_r_mohm ? (3 * m2c_r_mohm + r) / 4 : r;
		}
	}
	m2c_prev_uv = uv;
	m2c_prev_ua = ua;
	ceiling = (m2c_r_mohm && m2c_r_mohm < M2C_WEAK_MOHM) ? 0 : M2C_WEAK_LEVEL;

	mutex_lock(&m2c_bootcap_lock);
	old = m2c_level;
	if (ceiling != m2c_ceiling) {
		pr_info("m2c-powercap: battery path ~%d mOhm, CPU cap ceiling %d kHz\n", m2c_r_mohm,
			ceiling ? m2c_levels[ceiling] : 0);
		m2c_ceiling = ceiling;
	}
	if (uv < M2C_V_EMERG) {
		m2c_level = M2C_LEVEL_LAST;
		m2c_up_cnt = 0;
	} else if (uv < M2C_V_DOWN) {
		if (m2c_level < M2C_LEVEL_LAST)
			m2c_level++;
		m2c_up_cnt = 0;
	} else if (uv > M2C_V_UP && m2c_level > m2c_ceiling) {
		if (++m2c_up_cnt >= M2C_UP_TICKS) {
			m2c_level--;
			m2c_up_cnt = 0;
		}
	} else {
		m2c_up_cnt = 0;
	}
	if (m2c_level < m2c_ceiling)
		m2c_level = m2c_ceiling;
	if (m2c_level != old) {
		m2c_apply();
		pr_info_ratelimited("m2c-powercap: VBAT %d mV, CPU cap %d kHz\n", uv / 1000,
				    m2c_level ? m2c_levels[m2c_level] : 0);
	}
	mutex_unlock(&m2c_bootcap_lock);
again:
	queue_delayed_work(system_freezable_wq, &m2c_powercap_work, msecs_to_jiffies(M2C_TICK_MS));
}

static void m2c_bootcap_release(struct work_struct *work)
{
	mutex_lock(&m2c_bootcap_lock);
	m2c_booting = false;
	m2c_apply();
	pr_info("m2c-bootcap: boot cap released, CPU cap now %d kHz (follows battery voltage%s)\n",
		m2c_level ? m2c_levels[m2c_level] : 0, m2c_powercap_on ? "" : ": off");
	mutex_unlock(&m2c_bootcap_lock);
}
static DECLARE_DELAYED_WORK(m2c_bootcap_work, m2c_bootcap_release);

/* cpufreq 驅動註冊前就要掛上通知（core_initcall 之後、驅動 probe 之前） */
static int __init m2c_bootcap_init(void)
{
	if (!m2c_bootcap_khz)
		return 0;
	cpufreq_register_notifier(&m2c_bootcap_nb, CPUFREQ_POLICY_NOTIFIER);
	schedule_delayed_work(&m2c_bootcap_work, m2c_bootcap_sec * HZ);
	return 0;
}
postcore_initcall(m2c_bootcap_init);

/* 電壓監看等 power supply 都註冊完再開始（開機期間有固定上限，晚一點沒關係） */
static int __init m2c_powercap_init(void)
{
	if (m2c_bootcap_khz && m2c_powercap_on)
		queue_delayed_work(system_freezable_wq, &m2c_powercap_work, 10 * HZ);
	return 0;
}
late_initcall(m2c_powercap_init);
