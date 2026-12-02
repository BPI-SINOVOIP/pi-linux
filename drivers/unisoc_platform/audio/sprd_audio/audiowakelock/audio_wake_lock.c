/*
 * SPDX-FileCopyrightText: 2015-2022 Unisoc (Shanghai) Technologies Co., Ltd
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include <linux/interrupt.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/string.h>

#define SPRD_POWER_NAME_MAX 64

enum AUDIO_WAKE_LOCK_STATE {
	AUDIO_POWER_RELAX = 0,
	AUDIO_POWER_AWAKE
};

struct aud_wake_lock_device {
	struct miscdevice misc_dev;

	char device_name[SPRD_POWER_NAME_MAX];

	/* if wake_locked >0, not allow system sleep.
	 * if wake_locked =0, allow system sleep.
	 */
	u32 wake_locked;

	/* wake_lock is a system power wake lock */
	struct wakeup_source *p_wake_lock;

	struct mutex mutex;

	/* user_cnt is number of users who open this device */
	u32 user_cnt;

	/* if wake_lock_enable = 1, allow use this device */
	u32 wake_lock_enable;
};

static int aud_wake_lock_open(struct inode *inode, struct file *filp)
{
	/*
	 * The miscdevice layer puts our struct miscdevice into the
	 * filp->private_data field. We use this to find our private
	 * data and then overwrite it with our own private structure.
	 */
	struct aud_wake_lock_device *aud_wake_lock_dev = container_of(filp->private_data,
			struct aud_wake_lock_device, misc_dev);

	if (!aud_wake_lock_dev || !aud_wake_lock_dev->wake_lock_enable)
		return -EINVAL;

	filp->private_data = aud_wake_lock_dev;
	mutex_lock(&aud_wake_lock_dev->mutex);

	/* only first user who open this device can init wake_lock  */
	if (!aud_wake_lock_dev->wake_locked && !aud_wake_lock_dev->user_cnt) {
		aud_wake_lock_dev->p_wake_lock = wakeup_source_create("audio system power");
		wakeup_source_add(aud_wake_lock_dev->p_wake_lock);
		pr_info("%s, init wake_lock\n", __func__);
	}
	aud_wake_lock_dev->user_cnt++;

	mutex_unlock(&aud_wake_lock_dev->mutex);
	return 0;
}

static int aud_wake_lock_release(struct inode *inode, struct file *filp)
{
	struct aud_wake_lock_device *aud_wake_lock_dev = filp->private_data;

	if (!aud_wake_lock_dev)
		return -EINVAL;

	mutex_lock(&aud_wake_lock_dev->mutex);

	/* only last user who close this device can trash wake_lock  */
	aud_wake_lock_dev->user_cnt--;
	if (!aud_wake_lock_dev->wake_locked && !aud_wake_lock_dev->user_cnt) {
		wakeup_source_remove(aud_wake_lock_dev->p_wake_lock);
		wakeup_source_destroy(aud_wake_lock_dev->p_wake_lock);
		pr_info("%s, trash wake_lock\n", __func__);
	}

	mutex_unlock(&aud_wake_lock_dev->mutex);
	return 0;
}

static ssize_t aud_wake_lock_read(struct file *filp,
	char __user *buf, size_t count, loff_t *ppos)
{
	return 0;
}

static ssize_t aud_wake_lock_write(struct file *filp,
	const char __user *buf, size_t count, loff_t *ppos)
{
	return 0;
}

static long aud_wake_lock_ioctl(struct file *filp,
	unsigned int cmd, unsigned long arg)
{
	struct aud_wake_lock_device *aud_wake_lock_dev = filp->private_data;

	if (!aud_wake_lock_dev)
		return -EINVAL;

	pr_info("%s, wake_locked is %d, cmd is %d\n",
			__func__, aud_wake_lock_dev->wake_locked, cmd);

	mutex_lock(&aud_wake_lock_dev->mutex);

	switch (cmd) {
	case AUDIO_POWER_RELAX:
		if (!aud_wake_lock_dev->wake_locked) {
			pr_err("%s, can't decrease because wake_locked is zero\n", __func__);
			return -EINVAL;
		}

		aud_wake_lock_dev->wake_locked--;
		if (!aud_wake_lock_dev->wake_locked) {
			pr_info("%s, wake_lock released\n", __func__);
			__pm_relax(aud_wake_lock_dev->p_wake_lock);
		}
		break;
	case AUDIO_POWER_AWAKE:
		if (!aud_wake_lock_dev->wake_locked) {
			__pm_stay_awake(aud_wake_lock_dev->p_wake_lock);
			pr_info("%s, buff done wake_lock\n", __func__);
		}
		aud_wake_lock_dev->wake_locked++;
		break;
	default:
		mutex_unlock(&aud_wake_lock_dev->mutex);
		return -EINVAL;
	}

	mutex_unlock(&aud_wake_lock_dev->mutex);

	pr_info("%s, wake_locked is modified to %d\n",
			__func__, aud_wake_lock_dev->wake_locked);

	return 0;
}

static const struct file_operations audio_wake_lock_fops = {
	.open = aud_wake_lock_open,
	.release = aud_wake_lock_release,
	.read = aud_wake_lock_read,
	.write = aud_wake_lock_write,
	.unlocked_ioctl = aud_wake_lock_ioctl,
	.owner = THIS_MODULE,
};

static const struct of_device_id audio_wake_lock_match_table[] = {
	{.compatible = "sprd,audio_wake_lock"},
	{ },
};

static int aud_wake_lock_parse_dt(struct device *dev,
	struct aud_wake_lock_device *aud_wake_lock_dev)
{
	struct device_node *np = dev->of_node;
	int ret;
	const struct of_device_id *of_id;
	//long type;

	if (!np) {
		ret = -EPROBE_DEFER;
		pr_err("%s defer\n", __func__);
		goto error;
	}

	of_id = of_match_node(audio_wake_lock_match_table, np);
	if (!of_id) {
		pr_err("%s Get device id failed deffer!\n", __func__);
		ret = -EPROBE_DEFER;
		goto error;
	}

	ret = of_property_read_u32(np,
		"sprd,wake-lock-enable", &(aud_wake_lock_dev->wake_lock_enable));
	if (ret) {
		pr_err("%s  sprd,wake-lock-enable, failed\n", __func__);
		goto error;
	}

	ret = 0;

	return ret;
error:
	pr_err("%s failed", __func__);

	return ret;
}

static int audio_wake_lock_probe(struct platform_device *pdev)
{
	int rval = 0;
	struct aud_wake_lock_device *aud_wake_lock_dev;

	aud_wake_lock_dev = devm_kzalloc(&pdev->dev, sizeof(struct aud_wake_lock_device),
		GFP_KERNEL);
	if (!aud_wake_lock_dev)
		return -ENOMEM;
	memset(aud_wake_lock_dev, 0, sizeof(struct aud_wake_lock_device));

	rval = aud_wake_lock_parse_dt(&pdev->dev, aud_wake_lock_dev);
	if (rval != 0) {
		pr_err("%s, parse dt failed\n", __func__);
		return rval;
	}

	strncpy(aud_wake_lock_dev->device_name,
			"audio_wake_lock", SPRD_POWER_NAME_MAX);

	aud_wake_lock_dev->misc_dev.minor = MISC_DYNAMIC_MINOR;
	aud_wake_lock_dev->misc_dev.name = aud_wake_lock_dev->device_name;
	aud_wake_lock_dev->misc_dev.fops = &audio_wake_lock_fops;
	aud_wake_lock_dev->misc_dev.parent = NULL;
	rval = misc_register(&aud_wake_lock_dev->misc_dev);
	if (rval != 0) {
		pr_err("Failed to alloc audio_power chrdev\n");
		return rval;
	}

	mutex_init(&aud_wake_lock_dev->mutex);
	dev_set_drvdata(&pdev->dev, aud_wake_lock_dev);

	return 0;
}

static int audio_wake_lock_remove(struct platform_device *pdev)
{
	struct aud_wake_lock_device *aud_wake_lock_dev = platform_get_drvdata(pdev);

	if (aud_wake_lock_dev) {
		misc_deregister((struct miscdevice *)&aud_wake_lock_dev->misc_dev);
		devm_kfree(&pdev->dev, aud_wake_lock_dev);
	}
	platform_set_drvdata(pdev, NULL);

	return 0;
}

static struct platform_driver audio_wake_lock_driver = {
	.driver = {
		.owner = THIS_MODULE,
		.name = "sprd_audio_wake_lock",
		.of_match_table = audio_wake_lock_match_table,
	},
	.probe = audio_wake_lock_probe,
	.remove = audio_wake_lock_remove,
};

static int __init audio_wake_lock_init(void)
{
	return platform_driver_register(&audio_wake_lock_driver);
}

static void __exit audio_wake_lock_exit(void)
{
	platform_driver_unregister(&audio_wake_lock_driver);
}

module_init(audio_wake_lock_init);
module_exit(audio_wake_lock_exit);

MODULE_AUTHOR("SPRD");
MODULE_DESCRIPTION("SYSTEM/AUDIO_WAKE_LOCK driver");
MODULE_LICENSE("GPL");
