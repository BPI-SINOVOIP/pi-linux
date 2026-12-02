/*
 * Spreadtrum pmic watchdog driver
 * Copyright (C) 2020 Spreadtrum - http://www.spreadtrum.com
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * version 2 as published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 */

#include <linux/alarmtimer.h>
#include <linux/bitops.h>
#include <linux/clk.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/kernel.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/of_irq.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/rtc.h>
#include <linux/sipc.h>
#include <linux/sprd_sip_svc.h>
#include <uapi/linux/sched/types.h>


#define SPRD_PMIC_WDT_LOAD_LOW		0x0
#define SPRD_PMIC_WDT_LOAD_HIGH		0x4
#define SPRD_PMIC_WDT_CTRL		0x8
#define SPRD_PMIC_WDT_INT_CLR		0xc
#define SPRD_PMIC_WDT_INT_RAW		0x10
#define SPRD_PMIC_WDT_INT_MSK		0x14
#define SPRD_PMIC_WDT_CNT_LOW		0x18
#define SPRD_PMIC_WDT_CNT_HIGH		0x1c
#define SPRD_PMIC_WDT_LOCK			0x20
#define SPRD_PMIC_WDT_IRQ_LOAD_LOW		0x2c
#define SPRD_PMIC_WDT_IRQ_LOAD_HIGH		0x30

/* WDT_CTRL */
#define SPRD_PMIC_WDT_INT_EN_BIT		BIT(0)
#define SPRD_PMIC_WDT_CNT_EN_BIT		BIT(1)
#define SPRD_PMIC_WDT_NEW_VER_EN		BIT(2)
#define SPRD_PMIC_WDT_RST_EN_BIT		BIT(3)

/* WDT_INT_CLR */
#define SPRD_PMIC_WDT_INT_CLEAR_BIT		BIT(0)
#define SPRD_PMIC_WDT_RST_CLEAR_BIT		BIT(3)

/* WDT_INT_RAW */
#define SPRD_PMIC_WDT_INT_RAW_BIT		BIT(0)
#define SPRD_PMIC_WDT_RST_RAW_BIT		BIT(3)
#define SPRD_PMIC_WDT_LD_BUSY_BIT		BIT(4)

/* 1s equal to 32768 counter steps */
#define SPRD_PMIC_WDT_CNT_STEP		32768

#define SPRD_PMIC_WDT_UNLOCK_KEY		0xe551
#define SPRD_PMIC_WDT_MIN_TIMEOUT		3
#define SPRD_PMIC_WDT_MAX_TIMEOUT		60

#define SPRD_PMIC_WDT_CNT_HIGH_SHIFT		16
#define SPRD_PMIC_WDT_LOW_VALUE_MASK		GENMASK(15, 0)
#define SPRD_PMIC_WDT_LOAD_TIMEOUT		1000

#define SPRD_PMIC_WDT_TIMEOUT		60
#define SPRD_PMIC_WDT_PRETIMEOUT	0
#define SPRD_PMIC_WDT_FEEDTIME		45

#define SPRD_PMIC_WDTEN_MAGIC "e551"
#define SPRD_PMIC_WDTEN_MAGIC_LEN_MAX  10
#define SPRD_DSWDTEN_MAGIC "enabled"
#define SPRD_DSWDTEN_MAGIC_LEN_MAX  10

#define PMIC_WDT_WAKE_UP_MS 2000
#define SPRD_WDT_EN	0
#define SPRD_DSWDT_EN	1

static const char *const pmic_wdt_info[] = {"wdten", "dswdten"};

struct sprd_pmic_wdt {
	struct regmap		*regmap;
	struct device		*dev;
	u32			base;
	bool wdten;
	bool sleep_en;
	struct alarm wdt_timer;
	struct kthread_worker wdt_kworker;
	struct kthread_work wdt_kwork;
	struct task_struct *wdt_thread;
	u32 wdt_flag;
	const struct pmic_wdt_data *data;
};

struct pmic_wdt_data {
	bool eb_always_on;
};

static const struct pmic_wdt_data data_sc27xx = {
	.eb_always_on = false,
};

static const struct pmic_wdt_data data_sc2730 = {
	.eb_always_on = true,
};

static const struct pmic_wdt_data data_ump96xx = {
	.eb_always_on = false,
};

static int sprd_pmic_wdt_enable(struct sprd_pmic_wdt *wdt)
{
	int nwrite;
	int timeout = 100;
	char *p_cmd = "NULL";
	int len, i;

	for (i = 0; i < ARRAY_SIZE(pmic_wdt_info); i++) {
		if (!strncmp("wdten", pmic_wdt_info[i], strlen(pmic_wdt_info[i]))) {
			if (wdt->wdten)
				p_cmd = "watchdog on";
			else
				p_cmd = "watchdog rstoff";
		} else if (!strncmp("dswdten", pmic_wdt_info[i], strlen(pmic_wdt_info[i]))) {
			if (wdt->sleep_en)
				p_cmd = "dswdt on";
			else
				p_cmd = "dswdt off";
		}
		len = strlen(p_cmd) + 1;
		nwrite = sbuf_write(SIPC_ID_PM_SYS, SMSG_CH_TTY, 0,
				    p_cmd, len, msecs_to_jiffies(timeout));
		pr_err("%s watchdog on/off: len = %d, nwrite = %d\n",
		       pmic_wdt_info[i], len, nwrite);
	}

	if (nwrite != len)
		return -ENODEV;

	return 0;
}

static void sprd_pimc_wdt_init(int event, void *data)
{
	struct sprd_pmic_wdt *pmic_wdt = data;

	switch (event) {
	case SBUF_NOTIFY_READY:
		dev_info(pmic_wdt->dev, "sbuf ready for pmic wdt init!\n");
		pm_wakeup_event(pmic_wdt->dev, PMIC_WDT_WAKE_UP_MS);
		kthread_queue_work(&pmic_wdt->wdt_kworker, &pmic_wdt->wdt_kwork);
		pmic_wdt->wdt_flag = 1;
		break;
	case SBUF_NOTIFY_READ:
		if (!pmic_wdt->wdt_flag) {
			dev_info(pmic_wdt->dev, "sbuf read for pmic wdt init!\n");
			pm_wakeup_event(pmic_wdt->dev, PMIC_WDT_WAKE_UP_MS);
			kthread_queue_work(&pmic_wdt->wdt_kworker, &pmic_wdt->wdt_kwork);
			pmic_wdt->wdt_flag = 1;
		}
		break;
	default:
		return;
	}
}

static void sprd_pimc_wdt_work(struct kthread_work *work)
{
	struct sprd_pmic_wdt *pmic_wdt = container_of(work,
						 struct sprd_pmic_wdt,
						 wdt_kwork);

	dev_info(pmic_wdt->dev, "sprd pmic wdt work enter!\n");

	if (sprd_pmic_wdt_enable(pmic_wdt))
		dev_err(pmic_wdt->dev, "failed to set pmic wdt %d!\n", pmic_wdt->wdten);
}

static bool sprd_pimc_wdt_en(const char *wdten_name)
{
	struct device_node *cmdline_node;
	const char *cmd_line, *wdten_name_p;
	char wdten_value[SPRD_PMIC_WDTEN_MAGIC_LEN_MAX] = "NULL";
	int ret, i;

	cmdline_node = of_find_node_by_path("/chosen");
	ret = of_property_read_string(cmdline_node, "bootargs", &cmd_line);
	if (ret) {
		pr_err("sprd_pmic_wdt can't parse bootargs property\n");
		return false;
	}

	for (i = 0; i < ARRAY_SIZE(pmic_wdt_info); i++) {
		ret = strncmp(wdten_name, pmic_wdt_info[i], strlen(pmic_wdt_info[i]));
		if (!ret) {
			switch (i) {
			case SPRD_WDT_EN:
				wdten_name_p = strstr(cmd_line, "sprdboot.wdten=");
				if (!wdten_name_p) {
					pr_err("sprd_pmic_wdt can't find sprdboot.wdten\n");
					return false;
				}
				sscanf(wdten_name_p, "sprdboot.wdten=%8s", wdten_value);
				if (strncmp(wdten_value, SPRD_PMIC_WDTEN_MAGIC,
					    strlen(SPRD_PMIC_WDTEN_MAGIC)))
					return false;
				break;
			case SPRD_DSWDT_EN:
				wdten_name_p = strstr(cmd_line, "sprdboot.dswdten=");
				if (!wdten_name_p) {
					pr_err("sprd_pmic_wdt can't find sprdboot.dswdten\n");
					return false;
				}
				sscanf(wdten_name_p, "sprdboot.dswdten=%8s", wdten_value);
				if (strncmp(wdten_value, SPRD_DSWDTEN_MAGIC,
					    strlen(SPRD_DSWDTEN_MAGIC)))
					return false;
				break;
			default:
				return false;
			}
		}
	}

	return true;
}

static irqreturn_t  sprd_pmic_wdg_interrupt(int irq, void *dev_id)
{
	int ret;
	struct sprd_sip_svc_handle *svc_handle;

	pr_err("%s:SP exception! All cores will be halted after socdump in sml\n", __func__);

	disable_irq_nosync(irq);

	svc_handle = sprd_sip_svc_get_handle();
	if (!svc_handle) {
		pr_err("%s: failed to get svc handle\n", __func__);
		return IRQ_NONE;
	}

	ret = svc_handle->socdump_ops.socdump_func_api();
	pr_info("%s: sip.socdump enable cfg , ret=0x%x", __func__, ret);

	return IRQ_HANDLED;
}

static const struct of_device_id sprd_pmic_wdt_of_match[] = {
	{
		.compatible = "sprd,sc2723t-wdt",
		.data = &data_sc27xx,
	},
	{
		.compatible = "sprd,sc2731-wdt",
		.data = &data_sc27xx,
	},
	{
		.compatible = "sprd,sc2730-wdt",
		.data = &data_sc2730,
	},
	{
		.compatible = "sprd,sc2721-wdt",
		.data = &data_sc27xx,
	},
	{
		.compatible = "sprd,sc2720-wdt",
		.data = &data_sc27xx,
	},
	{
		.compatible = "sprd,ump9620-wdt",
		.data = &data_ump96xx,
	},
	{}
};

static int sprd_pmic_wdt_probe(struct platform_device *pdev)
{
	int ret, rval;
	uint32_t irq;
	struct device_node *node = pdev->dev.of_node;
	struct sprd_pmic_wdt *pmic_wdt;
	struct sched_param param = { .sched_priority = MAX_RT_PRIO - 1 };

	pmic_wdt = devm_kzalloc(&pdev->dev, sizeof(*pmic_wdt), GFP_KERNEL);
	if (!pmic_wdt)
		return -ENOMEM;

	pmic_wdt->regmap = dev_get_regmap(pdev->dev.parent, NULL);
	if (!pmic_wdt->regmap) {
		dev_err(&pdev->dev, "sprd pmic wdt probe failed!\n");
		return -EINVAL;
	}

	ret = of_property_read_u32(node, "reg", &pmic_wdt->base);
	if (ret) {
		dev_err(&pdev->dev, "failed to get pmic wdt base address\n");
		return ret;
	}

	pmic_wdt->data = of_device_get_match_data(&pdev->dev);
	if (!pmic_wdt->data) {
		dev_err(&pdev->dev, "can not get private data!\n");
		return -ENODEV;
	}
	if (pmic_wdt->data->eb_always_on) {
		irq = irq_of_parse_and_map(node, 0);
		if (irq <= 0)
			dev_err(&pdev->dev, "can't parse PMIC WDT irq\n");

		ret = request_threaded_irq(irq, NULL, sprd_pmic_wdg_interrupt,
			IRQF_NO_SUSPEND | IRQF_ONESHOT, "pmic_wdt", pmic_wdt);
		if (ret)
			dev_err(&pdev->dev, "Failed to add PMIC WDT irq\n");
	}
	pmic_wdt->dev = &pdev->dev;
	device_init_wakeup(pmic_wdt->dev, true);

	kthread_init_worker(&pmic_wdt->wdt_kworker);
	kthread_init_work(&pmic_wdt->wdt_kwork, sprd_pimc_wdt_work);
	pmic_wdt->wdt_thread = kthread_run(kthread_worker_fn, &pmic_wdt->wdt_kworker,
					   "pmic_wdt_worker");
	if (IS_ERR(pmic_wdt->wdt_thread)) {
		pmic_wdt->wdt_thread = NULL;
		dev_err(&pdev->dev, "failed to run pmic_wdt_thread:\n");
		return PTR_ERR(pmic_wdt->wdt_thread);
	} else {
		sched_setscheduler(pmic_wdt->wdt_thread, SCHED_FIFO, &param);
	}

	pmic_wdt->wdten = sprd_pimc_wdt_en("wdten");
	pmic_wdt->sleep_en = sprd_pimc_wdt_en("dswdten");
	rval = sbuf_register_notifier(SIPC_ID_PM_SYS, SMSG_CH_TTY, 0,
				      sprd_pimc_wdt_init, pmic_wdt);
	if (rval) {
		dev_err(&pdev->dev, "sbuf notifier failed rval = %d\n", rval);
		return EPROBE_DEFER; //depends on SPRD_SIPC_SPIPE for SP9863-GO
	}
	platform_set_drvdata(pdev, pmic_wdt);

	return ret;
}

static int sprd_pmic_wdt_remove(struct platform_device *pdev)
{
	struct sprd_pmic_wdt *pmic_wdt = dev_get_drvdata(&pdev->dev);
	int rval;

	rval = sbuf_register_notifier(SIPC_ID_PM_SYS, SMSG_CH_TTY,
				      0, NULL, NULL);
	if (rval) {
		dev_err(&pdev->dev, "sbuf unregitster notifier failed rval = %d\n", rval);
		return rval;
	}

	kthread_flush_worker(&pmic_wdt->wdt_kworker);
	kthread_stop(pmic_wdt->wdt_thread);

	return 0;
}

static struct platform_driver sprd_pmic_wdt_driver = {
	.probe = sprd_pmic_wdt_probe,
	.remove = sprd_pmic_wdt_remove,
	.driver = {
		.name = "sprd-pmic-wdt",
		.of_match_table = sprd_pmic_wdt_of_match,
	},
};
module_platform_driver(sprd_pmic_wdt_driver);

MODULE_AUTHOR("Ling Xu <ling_ling.xu@unisoc.com>");
MODULE_DESCRIPTION("Spreadtrum PMIC Watchdog Timer Controller Driver");
MODULE_LICENSE("GPL v2");
