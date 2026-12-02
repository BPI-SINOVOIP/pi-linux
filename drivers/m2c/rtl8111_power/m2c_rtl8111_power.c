// SPDX-License-Identifier: GPL-2.0
/*
 * BPI-M2C：板載 RTL8111H（26100000.pcie）開機上電。
 *
 * 網卡 3.3V 的開關是 LAN_PWR_EN。H26001 版主板（2026-04）這條線同時接 ap_gpio 127（EXTINT9 pad）與
 * ap_gpio 147（AUD_DSP_RTCK pad）；新版主板（v10 原理圖）只留 127。兩支一起驅動、永遠同電位：
 * 舊板兩支在同一條線上，新板 147 沒接，同一個映像兩種板子都能用（power_gpio=127,147）。
 * U-Boot 把這兩個 pad 設成 GPIO、沒有上下拉，所以暖重開後到核心接手前是浮接的，網卡可能處在半上電狀態；
 * sprd-pcie 開機時也等不到 link 就關掉 RC，之後不會再試。
 *
 * RTL8111H 資料手冊第 10 節：3.3V 關了再開，必須降到 0V 並關閉至少 50 ms；3.3V 穩定到 PERST#
 * 放開至少 100 ms（原廠 rtl8111hcg-ethernet-uis7885.patch）。在 DTB 以 gpio-hog 開機即上電，
 * 是從浮接狀態直接拉高，m2c5 實機 7 次開機有 1 次在 r8169 載入前 link 就斷了。
 *
 * 本模組載入時依手冊時序重新上電：
 *   1. 開機時若意外已有 link（網卡已列舉），先 sprd_pcie_unconfigure_device()（移除匯流排上的裝置、PERST#）；
 *   2. 3.3V 關 off_ms（預設 200 ms），再開，等 on_ms（預設 150 ms）；
 *   3. sprd_pcie_configure_device()：重新初始化 RC、等 link、掃描匯流排，r8169 由 udev 依 PCI 別名載入；
 *   4. 匯流排上找不到 10ec:8168 就收掉重來，最多 tries 次；都失敗則關 3.3V，載入失敗。
 * 卸載時移除裝置、關 RC、關 3.3V。
 */
#include <linux/delay.h>
#include <linux/gpio.h>
#include <linux/gpio/driver.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/pci.h>
#include <linux/platform_device.h>

int sprd_pcie_configure_device(struct platform_device *pdev);
int sprd_pcie_unconfigure_device(struct platform_device *pdev);

#define AP_GPIO_PATH	"/soc/aon/gpio@170000"
#define PCIE_PATH	"/soc/pcie@26100000"
#define RTL8111_ID	0x8168

#define MAX_GPIOS	4
static unsigned int power_gpio[MAX_GPIOS] = { 127, 147 };
static int n_power_gpio = 2;
module_param_array(power_gpio, uint, &n_power_gpio, 0444);
MODULE_PARM_DESC(power_gpio, "ap_gpio lines driving the RTL8111H 3.3V enable (LAN_PWR_EN), all switched together (default 127,147: new board uses 127, H26001 board has both)");

static unsigned int off_ms = 200;
module_param(off_ms, uint, 0444);
MODULE_PARM_DESC(off_ms, "3.3V off time before power-on (ms, datasheet >= 50 and down to 0V)");

static unsigned int on_ms = 150;
module_param(on_ms, uint, 0444);
MODULE_PARM_DESC(on_ms, "3.3V stable time before PCIe link training (ms, datasheet >= 100)");

static unsigned int tries = 3;
module_param(tries, uint, 0444);
MODULE_PARM_DESC(tries, "power-cycle attempts");

static struct platform_device *pcie_pdev;
static int gpio_num[MAX_GPIOS];
static int n_gpio;

/* 所有 LAN_PWR_EN 腳一起設成同一電位 */
static void set_power(int v)
{
	int i;

	for (i = 0; i < n_gpio; i++)
		gpio_set_value(gpio_num[i], v);
}

static void free_power(void)
{
	int i;

	set_power(0);
	for (i = 0; i < n_gpio; i++)
		gpio_free(gpio_num[i]);
	n_gpio = 0;
}

static int match_of_node(struct gpio_chip *gc, void *data)
{
	return gc->of_node == data;
}

/* 匯流排上有沒有 RTL8111H（開機 probe 時意外 link up，或上一次嘗試列舉到了） */
static bool nic_present(void)
{
	struct pci_dev *nic = pci_get_device(PCI_VENDOR_ID_REALTEK, RTL8111_ID, NULL);

	if (!nic)
		return false;
	pci_dev_put(nic);
	return true;
}

static int power_on(void)
{
	unsigned int i;
	int ret = -ENODEV;

	for (i = 1; i <= tries; i++) {
		if (nic_present())
			sprd_pcie_unconfigure_device(pcie_pdev);
		set_power(0);
		msleep(off_ms);
		set_power(1);
		msleep(on_ms);

		ret = sprd_pcie_configure_device(pcie_pdev);
		if (!ret && nic_present()) {
			dev_info(&pcie_pdev->dev, "m2c-rtl8111-power: RTL8111H up (attempt %u, off %u ms, on %u ms, %d enable line(s))\n",
				 i, off_ms, on_ms, n_gpio);
			return 0;
		}
		if (!ret)
			ret = -ENODEV;
		dev_warn(&pcie_pdev->dev, "m2c-rtl8111-power: attempt %u failed (%d)\n", i, ret);
	}
	if (nic_present())
		sprd_pcie_unconfigure_device(pcie_pdev);
	return ret;
}

static int __init m2c_rtl8111_power_init(void)
{
	struct device_node *np;
	struct gpio_chip *gc;
	int i, ret;

	np = of_find_node_by_path(AP_GPIO_PATH);
	if (!np)
		return -ENODEV;
	gc = gpiochip_find(np, match_of_node);
	of_node_put(np);
	if (!gc || n_power_gpio < 1)
		return -ENODEV;
	for (i = 0; i < n_power_gpio; i++) {
		if (power_gpio[i] >= gc->ngpio) {
			pr_err("m2c-rtl8111-power: ap_gpio %u not found\n", power_gpio[i]);
			return -ENODEV;
		}
	}

	np = of_find_node_by_path(PCIE_PATH);
	if (!np)
		return -ENODEV;
	pcie_pdev = of_find_device_by_node(np);
	of_node_put(np);
	if (!pcie_pdev)
		return -ENODEV;
	/* sprd-pcie 還沒 probe（或 DT 標了 no-pcie）時沒有 drvdata，configure 會直接失敗 */
	if (!platform_get_drvdata(pcie_pdev)) {
		dev_err(&pcie_pdev->dev, "m2c-rtl8111-power: host not probed\n");
		ret = -ENODEV;
		goto put;
	}

	n_gpio = 0;
	for (i = 0; i < n_power_gpio; i++) {
		ret = gpio_request_one(gc->base + power_gpio[i], GPIOF_OUT_INIT_LOW, "rtl8111-3v3-en");
		if (ret) {
			dev_err(&pcie_pdev->dev, "m2c-rtl8111-power: ap_gpio %u busy (%d)\n", power_gpio[i], ret);
			free_power();
			goto put;
		}
		gpio_num[n_gpio++] = gc->base + power_gpio[i];
	}

	ret = power_on();
	if (!ret)
		return 0;

	free_power();
put:
	put_device(&pcie_pdev->dev);
	return ret;
}

static void __exit m2c_rtl8111_power_exit(void)
{
	if (nic_present())
		sprd_pcie_unconfigure_device(pcie_pdev);
	free_power();
	put_device(&pcie_pdev->dev);
}

module_init(m2c_rtl8111_power_init);
module_exit(m2c_rtl8111_power_exit);

MODULE_DESCRIPTION("BPI-M2C RTL8111H power sequencing and PCIe bring-up");
MODULE_LICENSE("GPL v2");
