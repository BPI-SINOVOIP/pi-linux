// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2020 Unisoc Inc.
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_fdt.h>
#include <linux/sysfs.h>
#include <linux/pm_runtime.h>
#include <linux/platform_device.h>

#include <drm/drm_crtc_helper.h>
#include <video/videomode.h>

#include "disp_lib.h"
#include "../sprd_spi_panel.h"
#include "sysfs_display.h"

static ssize_t name_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);
	struct spi_panel_info *info = &panel->info;
	int ret;

	ret = snprintf(buf, PAGE_SIZE, "%s\n", info->of_node->name);

	return ret;
}
static DEVICE_ATTR_RO(name);

static ssize_t pixel_clock_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);
	struct spi_panel_info *info = &panel->info;
	int ret;

	ret = snprintf(buf, PAGE_SIZE, "%u\n", info->mode.clock * 1000);

	return ret;
}
static DEVICE_ATTR_RO(pixel_clock);

static ssize_t resolution_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);
	struct spi_panel_info *info = &panel->info;
	int ret;

	ret = snprintf(buf, PAGE_SIZE, "%ux%u\n", info->mode.hdisplay,
						info->mode.vdisplay);

	return ret;
}
static DEVICE_ATTR_RO(resolution);

static ssize_t screen_size_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);
	struct spi_panel_info *info = &panel->info;
	int ret;

	ret = snprintf(buf, PAGE_SIZE, "%umm x %umm\n", info->mode.width_mm,
						info->mode.height_mm);

	return ret;
}
static DEVICE_ATTR_RO(screen_size);

static ssize_t esd_check_enable_show(struct device *dev,
			       struct device_attribute *attr,
			       char *buf)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);

	pr_err("drm:%s enter\n", __func__);
	return snprintf(buf, PAGE_SIZE, "%u\n", panel->info.esd_check_en);
}

static ssize_t esd_check_enable_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);
	struct spi_panel_info *info = &panel->info;
	int enable;

	if (kstrtoint(buf, 10, &enable)) {
		pr_err("invalid input for esd check enable\n");
		return -EINVAL;
	}

	if (enable) {
		info->esd_check_en = true;
		if (!panel->esd_work_pending) {
			pr_info("schedule esd work\n");
			schedule_delayed_work(&panel->esd_work,
			      msecs_to_jiffies(info->esd_check_period));
			panel->esd_work_pending = true;
		}
	} else {
		if (panel->esd_work_pending) {
			pr_info("cancel esd work\n");
			cancel_delayed_work_sync(&panel->esd_work);
			panel->esd_work_pending = false;
		}
		info->esd_check_en = false;
	}

	return count;

}
static DEVICE_ATTR_RW(esd_check_enable);

static ssize_t esd_check_mode_show(struct device *dev,
			       struct device_attribute *attr,
			       char *buf)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);

	return snprintf(buf, PAGE_SIZE, "%u\n", panel->info.esd_check_mode);
}

static ssize_t esd_check_mode_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);
	u32 mode;

	if (kstrtouint(buf, 10, &mode)) {
		pr_err("invalid input for esd check mode\n");
		return -EINVAL;
	}

	panel->info.esd_check_mode = mode;

	return count;

}
static DEVICE_ATTR_RW(esd_check_mode);

static ssize_t esd_check_period_show(struct device *dev,
			       struct device_attribute *attr,
			       char *buf)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);

	return snprintf(buf, PAGE_SIZE, "%u\n", panel->info.esd_check_period);
}

static ssize_t esd_check_period_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);
	u32 period;

	if (kstrtouint(buf, 10, &period)) {
		pr_err("invalid input for esd check period\n");
		return -EINVAL;
	}

	panel->info.esd_check_period = period;

	return count;

}
static DEVICE_ATTR_RW(esd_check_period);

static ssize_t esd_check_register_show(struct device *dev,
			       struct device_attribute *attr,
			       char *buf)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);

	return snprintf(buf, PAGE_SIZE, "0x%02x\n", panel->info.esd_check_reg);
}

static ssize_t esd_check_register_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);
	u32 reg;

	if (kstrtouint(buf, 16, &reg)) {
		pr_err("invalid input for esd check register\n");
		return -EINVAL;
	}

	panel->info.esd_check_reg = reg;

	return count;

}
static DEVICE_ATTR_RW(esd_check_register);

static ssize_t esd_check_value_show(struct device *dev,
			       struct device_attribute *attr,
			       char *buf)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);

	return snprintf(buf, PAGE_SIZE, "0x%02x\n",
			panel->info.esd_check_val);
}

static ssize_t esd_check_value_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);
	u32 value;

	if (kstrtouint(buf, 16, &value)) {
		pr_err("invalid input for esd check value\n");
		return -EINVAL;
	}

	panel->info.esd_check_val = value;

	return count;

}
static DEVICE_ATTR_RW(esd_check_value);

static ssize_t suspend_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);

	drm_panel_disable(&panel->base);
	drm_panel_unprepare(&panel->base);

	return count;
}
static DEVICE_ATTR_WO(suspend);

static ssize_t resume_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct sprd_spi_panel *panel = dev_get_drvdata(dev);

	drm_panel_prepare(&panel->base);
	drm_panel_enable(&panel->base);

	return count;
}
static DEVICE_ATTR_WO(resume);

static struct attribute *panel_attrs[] = {
	&dev_attr_name.attr,
	&dev_attr_resolution.attr,
	&dev_attr_screen_size.attr,
	&dev_attr_pixel_clock.attr,
	&dev_attr_esd_check_enable.attr,
	&dev_attr_esd_check_mode.attr,
	&dev_attr_esd_check_period.attr,
	&dev_attr_esd_check_register.attr,
	&dev_attr_esd_check_value.attr,
	&dev_attr_suspend.attr,
	&dev_attr_resume.attr,
	NULL,
};
ATTRIBUTE_GROUPS(panel);

int sprd_spi_panel_sysfs_init(struct device *dev)
{
	int rc;

	rc = sysfs_create_groups(&(dev->kobj), panel_groups);
	if (rc)
		pr_err("create panel attr node failed, rc=%d\n", rc);

	return rc;
}
EXPORT_SYMBOL(sprd_spi_panel_sysfs_init);
