// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2020 Unisoc Inc.
 */

#include <linux/component.h>
#include <linux/backlight.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/of_platform.h>
#include <linux/gpio.h>
#include <linux/spi/spi.h>
#include <linux/kernel.h>
#include <linux/of_fdt.h>
#include <linux/sysfs.h>
#include <linux/fs.h>

#include <drm/drm_connector.h>
#include <drm/drm_bridge.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_encoder.h>

#include <video/of_display_timing.h>
#include <video/videomode.h>
#include <disp_lib.h>
#include <asm/uaccess.h>

#include "sprd_dpu.h"
#include "sprd_spi_panel.h"
#include "sysfs/sysfs_display.h"
#include "sprd_drm_spi.h"

#define SPI_CD_BIT			(0x80000000)
#define SPI_CD_SET_HIGH(x)		((x) |= SPI_CD_BIT)
#define SPI_CD_SET_LOW(x)		((x) &= ~SPI_CD_BIT)
#define SPI_MAX_SPEED_6MHZ		(6000000)
#define SPI_MAX_SPEED_48MHZ		(48000000)

#define SPI_2DATA_LINE_EN()		(spi_panel->spi_dev->mode |= BIT(8))
#define SPI_2DATA_LINE_DISEN()		(spi_panel->spi_dev->mode &= ~(BIT(8)))

static uint16_t bgra888_to_rgb565(uint8_t b, uint8_t g, uint8_t r)
{
	uint16_t rgb565;

	rgb565 = (((r >> 3) & 0x1f) << 11) |
		(((g >> 2) & 0x3f) << 5) |
		(((b >> 3) & 0x1f) << 0);
	return rgb565;
}

static uint32_t spi_rgb_ctrl(u32 format)
{

	u32 rgb_f = 0;

	switch (format) {
	case DRM_FORMAT_ABGR8888:
	case DRM_FORMAT_XBGR8888:
		/* rb switch */
		rgb_f = 1;
		break;
	case DRM_FORMAT_ARGB8888:
	case DRM_FORMAT_XRGB8888:
		rgb_f = 2;
		break;
	case DRM_FORMAT_BGR888:
	case DRM_FORMAT_RGB888:
		pr_err("spi dispc not support rgb888 format\n");
		break;
	default:
		break;
	}

	return rgb_f;
}

static int abgr32_to_rgb16(struct sprd_spi_panel *spi_panel, void *base)
{
	int i = 0;
	uint32_t *prgb32;
	uint16_t *prgb16;
	uint32_t rgb32;
	uint16_t rgb16;
	uint8_t r, g, b;
	uint16_t width, height;
	uint16_t line_bytes;
	struct spi_panel_info *info = &spi_panel->info;

	width = info->mode.hdisplay;
	height = info->mode.vdisplay;
	line_bytes = (width * info->bpp) / 8;

	prgb32 = (uint32_t *)base;
	prgb16 = (uint16_t *)spi_panel->pframe;
	for (i = 0; i < width * height; i++) {
		rgb32 = *prgb32++;
		r = rgb32 & 0xff;
		g = (rgb32 >> 8) & 0xff;
		b = (rgb32 >> 16) & 0xff;
		rgb16 = bgra888_to_rgb565(b, g, r);
		*prgb16 = rgb16;
		prgb16++;
	}

	return 0;
}

static int argb32_to_rgb16(struct sprd_spi_panel *spi_panel, void *base)
{
	int i = 0;
	uint32_t *prgb32;
	uint16_t *prgb16;
	uint32_t rgb32;
	uint16_t rgb16;
	uint8_t r, g, b;
	uint16_t width, height;
	uint16_t line_bytes;
	struct spi_panel_info *info = &spi_panel->info;

	width = info->mode.hdisplay;
	height = info->mode.vdisplay;
	line_bytes = (width * info->bpp) / 8;

	prgb32 = (uint32_t *)base;
	prgb16 = (uint16_t *)spi_panel->pframe;
	for (i = 0; i < width * height; i++) {
		rgb32 = *prgb32++;
		b = rgb32 & 0xff;
		g = (rgb32 >> 8) & 0xff;
		r = (rgb32 >> 16) & 0xff;
		rgb16 = bgra888_to_rgb565(b, g, r);
		*prgb16 = rgb16;
		prgb16++;
	}

	return 0;
}

static int copy_to_pframe(struct sprd_spi_panel *spi_panel, void *base,
		uint16_t stride, uint16_t line_bytes)
{
	int i = 0;
	uint8_t *pbase;
	uint32_t *ptemp;
	uint16_t height;
	struct spi_panel_info *info = &spi_panel->info;

	pbase = base;
	height = info->mode.vdisplay;

	ptemp = spi_panel->pframe;
	for (i = 0; i < height; i++)
		memcpy(ptemp + i * line_bytes,
			pbase + i * stride, line_bytes);

	return 0;
}

static int exchange_pixels(struct sprd_spi_panel *spi_panel, void *base)
{
	uint32_t i;
	uint16_t height;
	uint16_t width;
	uint16_t *pbase;
	struct spi_panel_info *info = &spi_panel->info;

	pbase = (uint16_t *)base;
	height = info->mode.vdisplay;
	width = info->mode.hdisplay;

	for (i = 0; i < height * width; i += 2)
		swap(pbase[i], pbase[i+1]);

	return 0;
}

#ifdef 0
static int exchange_words(struct sprd_spi_panel *spi_panel, void *base)
{
	uint32_t i;
	uint16_t height;
	uint16_t width;
	uint8_t *pbase;
	struct spi_panel_info *info = &spi_panel->info;

	pbase = (uint8_t *)base;
	height = info->mode.vdisplay;
	width = info->mode.hdisplay;

	for (i = 0; i < height * width * 2; i += 2)
		swap(pbase[i], pbase[i+1]);

	return 0;
}
#endif
static int sprd_spi_config(struct sprd_spi_panel *spi_panel)
{
	uint16_t width, height, bpp;
	struct spi_panel_info *info = &spi_panel->info;

	bpp = info->bpp;
	width = info->mode.hdisplay;
	height = info->mode.vdisplay;
	spi_panel->refresh_len = width * height * bpp / 8;
	spi_panel->sprd_refresh_xfer.len = spi_panel->refresh_len;
	spi_panel->sprd_refresh_xfer.bits_per_word = info->spi_bits_1word;
	//spi_panel->sprd_refresh_xfer.spi_word_swap = info->spi_word_swap;
	spi_panel->sprd_refresh_data[0][2] = ((width - 1) >> 8) & 0xff;
	spi_panel->sprd_refresh_data[0][3] = (width - 1) & 0xff;
	spi_panel->sprd_refresh_data[1][2] = ((height - 1) >> 8) & 0xff;
	spi_panel->sprd_refresh_data[1][3] = (height - 1) & 0xff;
	init_completion(&spi_panel->spi_complete);
	spi_panel->spi_complete.done = 1;
	return 0;
}

static void sprd_spi_cmd(struct sprd_spi_panel *spi_panel, int n)
{
	struct spi_message msg;
	struct spi_panel_info *info = &spi_panel->info;

	spi_message_init(&msg);

	if (info->cd_gpio)
		gpiod_direction_output(info->cd_gpio, 0);
	else
		SPI_CD_SET_LOW(spi_panel->sprd_refresh_transfers[n].len);
	spi_message_add_tail(&spi_panel->sprd_refresh_transfers[n], &msg);
	spi_sync(spi_panel->spi_dev, &msg);
}

static void sprd_spi_data(struct sprd_spi_panel *spi_panel, int n)
{
	struct spi_message msg;
	struct spi_panel_info *info = &spi_panel->info;

	spi_message_init(&msg);
	if (info->cd_gpio)
		gpiod_direction_output(info->cd_gpio, 1);
	else
		SPI_CD_SET_HIGH(spi_panel->sprd_refresh_transfers[n].len);
	spi_message_add_tail(&spi_panel->sprd_refresh_transfers[n], &msg);
	spi_sync(spi_panel->spi_dev, &msg);
}

static int sprd_spi_flip_bg(struct sprd_spi_panel *spi_panel)
{
	struct spi_panel_info *info;
	uint16_t width, height, line_bytes;
	unsigned char i = 0;
	int ret;

	info = &spi_panel->info;
	height = info->mode.vdisplay;
	width = info->mode.hdisplay;
	line_bytes = (width * info->bpp) / 8;

	memset(spi_panel->pframe, 0x00, line_bytes * height);
	spi_panel->sprd_refresh_xfer.tx_buf = spi_panel->pframe;
	if (spi_panel->sprd_refresh_xfer.bits_per_word == 32)
		exchange_pixels(spi_panel, spi_panel->pframe);
	else if (spi_panel->sprd_refresh_xfer.bits_per_word == 8)
		exchange_words(spi_panel, spi_panel->pframe);

	spi_message_init(&spi_panel->sprd_refresh_msg);

	if (info->cd_gpio)
		gpiod_direction_output(info->cd_gpio, 1);
	else
		SPI_CD_SET_HIGH(spi_panel->sprd_refresh_xfer.len);

	spi_message_add_tail(&spi_panel->sprd_refresh_xfer, &spi_panel->sprd_refresh_msg);

	do {
		ret = spi_sync(spi_panel->spi_dev, &spi_panel->sprd_refresh_msg);
		i++;
	} while ((ret < 0) && (i < 6));

	return 0;

}

static void sprd_spi_flip_layer(struct sprd_spi_panel *spi_panel, struct sprd_layer_state *hwlayer)
{
	struct spi_panel_info *info;
	unsigned int layer_base;
	void *layer_vbase;
	unsigned int layer_bpp;
	unsigned int rgbf;
	uint16_t width, height, line_bytes, stride;
	unsigned char i = 0;
	const struct drm_format_info *format_info;
	int ret;

	format_info = drm_format_info(hwlayer->format);
	layer_bpp = format_info->cpp[0];
	rgbf = spi_rgb_ctrl(hwlayer->format);

	info = &spi_panel->info;
	height = info->mode.vdisplay;
	width = info->mode.hdisplay;
	layer_base = hwlayer->addr[0];

/*	if (!layer_base) {
		DRM_WARN("layer base is null\n");
		return;
	}
*/
	layer_vbase = phys_to_virt(layer_base);
	line_bytes = (width * info->bpp) / 8;
	stride = hwlayer->pitch[0];

	if (!layer_vbase)
		return;
	if (layer_bpp == 32) {
		if (rgbf == 1)
			abgr32_to_rgb16(spi_panel, layer_vbase);
		else if (rgbf == 2)
			argb32_to_rgb16(spi_panel, layer_vbase);
		else
			return;
		if (!spi_panel->pframe)
			return;

	/*	if (spi_panel->sprd_refresh_xfer.bits_per_word == 32)
			exchange_pixels(spi_panel, spi_panel->pframe);
		else if (spi_panel->sprd_refresh_xfer.bits_per_word == 8)
			exchange_words(spi_panel, spi_panel->pframe);
	*/
		spi_panel->sprd_refresh_xfer.tx_buf = spi_panel->pframe;
	} else {
		copy_to_pframe(spi_panel, layer_vbase, stride, line_bytes);
		if (!spi_panel->pframe)
			return;
	/*	if (spi_panel->sprd_refresh_xfer.bits_per_word == 32)
			exchange_pixels(spi_panel, spi_panel->pframe);
		else if (spi_panel->sprd_refresh_xfer.bits_per_word == 8)
			exchange_words(spi_panel, spi_panel->pframe);
	*/
		spi_panel->sprd_refresh_xfer.tx_buf = spi_panel->pframe;
	}
	spi_message_init(&spi_panel->sprd_refresh_msg);

	if (info->cd_gpio)
		gpiod_direction_output(info->cd_gpio, 1);
	else
		SPI_CD_SET_HIGH(spi_panel->sprd_refresh_xfer.len);

	spi_message_add_tail(&spi_panel->sprd_refresh_xfer, &spi_panel->sprd_refresh_msg);

	if (spi_panel->first_frame)
		spi_panel->first_frame = false;
	DRM_INFO("%s() pframe:0x%p\n", __func__, spi_panel->pframe);
	do {
		ret = spi_sync(spi_panel->spi_dev, &spi_panel->sprd_refresh_msg);
		i++;
	} while ((ret < 0) && (i < 6));
}

static int sprd_spi_transfer(struct sprd_spi_panel *spi_panel,
		struct sprd_layer_state *hwlayer, uint8_t bg_flag)
{
	struct spi_panel_info *info = &spi_panel->info;

	if (!completion_done(&spi_panel->spi_complete))
		wait_for_completion(&spi_panel->spi_complete);
	down(&spi_panel->transfer_lock);

	if (info->spi_2data_en) {
		SPI_2DATA_LINE_EN();
	} else {
		sprd_spi_cmd(spi_panel, 0);
		sprd_spi_data(spi_panel, 1);
		sprd_spi_cmd(spi_panel, 2);
		sprd_spi_data(spi_panel, 3);
		sprd_spi_cmd(spi_panel, 4);
	}

	if (!bg_flag)
		sprd_spi_flip_layer(spi_panel, hwlayer);
	else
		sprd_spi_flip_bg(spi_panel);

	if (info->spi_2data_en)
		SPI_2DATA_LINE_DISEN();

	up(&spi_panel->transfer_lock);
	return 0;
}

int sprd_spi_refresh(struct sprd_spi_panel *spi_panel,
		struct sprd_layer_state *hwlayer, uint8_t bg_flag)
{
	int ret = 0;

	ret = sprd_spi_transfer(spi_panel, hwlayer, bg_flag);

	if (ret)
		DRM_ERROR("sprd:%s error\n", __func__);

	return ret;
}

static void spi_write_data(struct sprd_spi_panel *spi_panel, struct spi_transfer *xfer)
{
	struct spi_device *spi_dev = spi_panel->spi_dev;
	struct spi_panel_info *info = &spi_panel->info;
	struct spi_message msg;

	if (info->cd_gpio)
		gpiod_direction_output(info->cd_gpio, 1);
	else if (IS_ERR(info->cd_gpio))
		SPI_CD_SET_HIGH(xfer->len);

	spi_message_init(&msg);
	spi_message_add_tail(xfer, &msg);
	spi_sync(spi_dev, &msg);
}

static void spi_write_cmd(struct sprd_spi_panel *spi_panel, struct spi_transfer *xfer)
{
	struct spi_device *spi_dev = spi_panel->spi_dev;
	struct spi_panel_info *info = &spi_panel->info;
	struct spi_message msg;

	if (info->cd_gpio)
		gpiod_direction_output(info->cd_gpio, 0);
	else if (IS_ERR(info->cd_gpio))
		SPI_CD_SET_LOW(xfer->len);

	spi_message_init(&msg);
	spi_message_add_tail(xfer, &msg);
	spi_sync(spi_dev, &msg);
}

static void spi_send_cmds(struct sprd_spi_panel *spi_panel, const u8 *data, uint16_t len)
{
	struct spi_transfer xfer;

	memset(&xfer, 0, sizeof(xfer));
	xfer.len = 1;
	xfer.tx_buf = &(data[0]);
	xfer.bits_per_word = 8;
	DRM_INFO("spi_write_cmd:0x%x\n", data[0]);
	spi_write_cmd(spi_panel, &xfer);

	if (len == 1)
		return;

	xfer.len = len - 1;
	xfer.tx_buf = &(data[1]);
	xfer.bits_per_word = 8;
	DRM_INFO("spi_write_data:0x%x\n", data[1]);
	spi_write_data(spi_panel, &xfer);
}

static int spi_panel_send_cmds(struct sprd_spi_panel *spi_panel, const void *data, int size)
{
	const struct spi_cmd_desc *cmds = data;
	u16 len;

	if ((cmds == NULL) || (spi_panel == NULL))
		return -1;

	while (size > 0) {
		len = (cmds->wc_h << 8) | cmds->wc_l;

		spi_send_cmds(spi_panel, cmds->payload, len);
		if (cmds->wait)
			msleep(cmds->wait);
		cmds = (const struct spi_cmd_desc *)(cmds->payload + len);
		size -= (len + 4);
	}

	return 0;
}

static int sprd_panel_disable(struct drm_panel *p)
{
	struct sprd_spi_panel *spi_panel = to_sprd_spi_panel(p);

	/*
	 * FIXME:
	 * The cancel work should be executed before DPU stop,
	 * otherwise the esd check will be failed if the DPU
	 * stopped in video mode and the spi has not change to
	 * CMD mode yet. Since there is no VBLANK timing for
	 * LP cmd transmission.
	 */
	if (spi_panel->esd_work_pending) {
		cancel_delayed_work_sync(&spi_panel->esd_work);
		spi_panel->esd_work_pending = false;
	}

	if (spi_panel->backlight) {
		spi_panel->backlight->props.power = FB_BLANK_POWERDOWN;
		spi_panel->backlight->props.state |= BL_CORE_FBBLANK;
		backlight_update_status(spi_panel->backlight);
	}
	spi_panel_send_cmds(spi_panel,
				spi_panel->info.cmds[SPI_CMD_CODE_SLEEP_IN],
				spi_panel->info.cmds_len[SPI_CMD_CODE_SLEEP_IN]);

	spi_panel->enabled = false;

	return 0;
}

static int sprd_panel_enable(struct drm_panel *p)
{
	struct sprd_spi_panel *spi_panel = to_sprd_spi_panel(p);

	spi_panel_send_cmds(spi_panel,
				spi_panel->info.cmds[SPI_CMD_CODE_INIT],
				spi_panel->info.cmds_len[SPI_CMD_CODE_INIT]);

	if (spi_panel->backlight) {
		spi_panel->backlight->props.power = FB_BLANK_UNBLANK;
		spi_panel->backlight->props.state &= ~BL_CORE_FBBLANK;
		backlight_update_status(spi_panel->backlight);
	}

	if (spi_panel->info.esd_check_en) {
		schedule_delayed_work(&spi_panel->esd_work,
					msecs_to_jiffies(1000));
		spi_panel->esd_work_pending = true;
	}

	spi_panel->enabled = true;

	return 0;
}
/*
static struct sprd_dpu *sprd_dpu_get_by_spi(struct sprd_spi *spi)
{
	struct device *dev;
	struct sprd_dpu *dpu;

	dev = sprd_disp_pipe_get_input(spi->dev);
	if (!dev) {
		DRM_ERROR("dpu pipe get input failed\n");
		return NULL;
	}

	dpu = dev_get_drvdata(dev);
	if (!dpu) {
		DRM_ERROR("dpu find failed\n");
		return NULL;
	}

	return dpu;
}
*/
/*
static struct sprd_spi *sprd_spi_get_by_node(void)
{
	struct device *dev;
	struct sprd_spi *spi;
	struct platform_device *remote_pdev;
	struct device_node *spi_node;

	spi_node = of_find_node_by_name(NULL, "spi-connector");
	if (spi_node == NULL)
		pr_err("spi_node is null !!\n");

	remote_pdev = of_find_device_by_node(spi_node);
	if (remote_pdev == NULL) {
		DRM_ERROR("find spi platform device failed\n");
		return NULL;
	}

	dev = &remote_pdev->dev;
	if (!dev) {
		DRM_ERROR(" pipe get input failed\n");
		return NULL;
	}

	spi = dev_get_drvdata(dev);
	if (!spi) {
		DRM_ERROR("find spi failed\n");
		return NULL;
	}

	return spi;
}
*/
static int32_t spi_panel_esd_check(struct sprd_spi_panel *spi_panel)
{
	int ret = 0;
	uint8_t esd_data[4] = {0};
	struct spi_panel_info *info = &spi_panel->info;
	//struct sprd_spi *spi = sprd_spi_get_by_node();
	//struct sprd_dpu *dpu = sprd_dpu_get_by_spi(spi);
	//struct drm_connector *connector = &spi->connector;

//	mutex_lock(&dpu->ctx.spi_transfer_lock);
	down(&spi_panel->transfer_lock);

	spi_panel->spi_dev->max_speed_hz = SPI_MAX_SPEED_6MHZ;
//	gpiod_direction_output(info->cd_gpio, 0);

	spi_write_then_read(spi_panel->spi_dev, &info->esd_check_reg, 2,
		&esd_data, 2);
//	gpiod_direction_output(info->cd_gpio, 1);
	spi_panel->spi_dev->max_speed_hz = SPI_MAX_SPEED_48MHZ;

	DRM_INFO("read esd data = 0x%x, 0x%x, 0x%x, 0x%x\n",
		esd_data[0], esd_data[1], esd_data[2], esd_data[3]);

	if (info->esd_check_val == esd_data[0]) {
		ret = 0;
	} else {
		DRM_ERROR("esd check err!\n");
		ret = -1;
	}

	up(&spi_panel->transfer_lock);
	return ret;
}

static void sprd_panel_spi_esd_work_func(struct work_struct *work)
{
	struct sprd_spi_panel *spi_panel = container_of(work, struct sprd_spi_panel,
			esd_work.work);
	struct spi_panel_info *info = &spi_panel->info;
//	struct sprd_spi *spi = sprd_spi_get_by_node();
	//struct sprd_dpu *dpu = sprd_dpu_get_by_spi(spi);
	//struct drm_connector *connector = &spi->connector;
	const struct drm_encoder_helper_funcs *encoder_funcs;
	//const struct drm_connector_helper_funcs *conn_funcs;
	struct drm_encoder *encoder;
	int ret = 0;

	if (!spi_panel->enabled) {
		DRM_INFO("spi panel is suspended, skip esd work\n");
		return;
	}

	ret = spi_panel_esd_check(spi_panel);
	if (ret && spi_panel->base.connector && spi_panel->base.connector->encoder){
		encoder = spi_panel->base.connector->encoder;
		encoder_funcs = encoder->helper_private;
		spi_panel->esd_work_pending = false;

		if(!encoder->crtc || (encoder->crtc->state && !encoder->crtc->state->active)){
			DRM_INFO("skip esd recovery during panel suspend\n");
			return;
		}
		DRM_INFO("====== esd recovery start ========\n");
		encoder_funcs->disable(encoder);
		encoder_funcs->enable(encoder);
		DRM_INFO("======= esd recovery end =========\n");
	} else
		schedule_delayed_work(&spi_panel->esd_work,
			msecs_to_jiffies(info->esd_check_period));
/*
	if (!sprd_check_crtc_active_state(connector->dev, 0)) {
		DRM_INFO("crtc is inactive, skip esd work\n");
		schedule_delayed_work(&spi_panel->esd_work,
			msecs_to_jiffies(info->esd_check_period));
		return;
	}
*/

/*	if (ret && connector && connector->encoder) {
		conn_funcs = connector->helper_private;
		encoder = conn_funcs->best_encoder(connector);
		encoder_funcs = encoder->helper_private;
		spi_panel->esd_work_pending = false;

		if (!sprd_check_crtc_active_state(connector->dev, 0)) {
			DRM_INFO("skip esd recovery during panel suspend\n");
			return;
		}

		DRM_INFO("====== esd recovery start ========\n");
		encoder_funcs->disable(encoder);
		encoder_funcs->enable(encoder);
		if (!spi_panel->esd_work_pending && spi_panel->enabled)
			schedule_delayed_work(&spi_panel->esd_work,
					msecs_to_jiffies(info->esd_check_period));
		DRM_INFO("======= esd recovery end =========\n");
	} else
		schedule_delayed_work(&spi_panel->esd_work,
			msecs_to_jiffies(info->esd_check_period));
			*/
}

static int sprd_panel_get_modes(struct drm_panel *p)
{
	struct drm_display_mode *mode;
	struct sprd_spi_panel *spi_panel = to_sprd_spi_panel(p);
	struct spi_panel_info *info = &spi_panel->info;

	mode = drm_mode_duplicate(p->drm, &spi_panel->info.mode);
	if (!mode) {
		DRM_ERROR("failed to add mode %ux%ux\n",
				info->mode.hdisplay,
				info->mode.vdisplay);
		return -ENOMEM;
	}

	drm_mode_set_name(mode);

	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(p->connector, mode);

	p->connector->display_info.width_mm = info->mode.width_mm;
	p->connector->display_info.height_mm = info->mode.width_mm;

	return 1;
}

static const struct drm_panel_funcs sprd_panel_funcs = {
	.enable = sprd_panel_enable,
	.disable = sprd_panel_disable,
	.get_modes = sprd_panel_get_modes,
};

static int sprd_panel_gpio_request(struct device *dev,
			struct spi_panel_info *info)
{

	info->reset_gpio = devm_gpiod_get_optional(dev,
					"reset", GPIOD_ASIS);
	if (IS_ERR_OR_NULL(info->reset_gpio))
		DRM_WARN("can't get panel reset gpio: %ld\n",
					PTR_ERR(info->reset_gpio));

	info->cd_gpio = devm_gpiod_get(dev, "cd", GPIOD_ASIS);
	if (IS_ERR(info->cd_gpio))
		DRM_WARN("failed to get te detection GPIO %p\n", info->cd_gpio);

	return 0;
}

struct device_node *sprd_panel_find_node_by_name(void)
{
	int rc;
	int ret = 0;
	struct device_node *lcd_node, *cmdline_node;
	const char *cmd_line, *lcd_name_p;
	char lcd_name[50];
	char lcd_path[60];

	cmdline_node = of_find_node_by_path("/chosen");
	rc = of_property_read_string(cmdline_node, "bootargs", &cmd_line);
	if (!rc) {
		lcd_name_p = strstr(cmd_line, "lcd_name=");
		if (lcd_name_p) {
			ret = sscanf(lcd_name_p, "lcd_name=%s", lcd_name);
			DRM_INFO("lcd name: %s\n", lcd_name);
			if (ret != 1) {
				DRM_ERROR("lcd name is wrong\n");
				return NULL;
			}
		}
	} else {
		DRM_ERROR("can't not parse bootargs property\n");
		return NULL;
	}

	sprintf(lcd_path, "/lcds/%s", lcd_name);
	lcd_node = of_find_node_by_path(lcd_path);
	return lcd_node;
}

static int sprd_panel_parse_dt(struct device_node *np, struct sprd_spi_panel *spi_panel)
{
	int rc;
	const void *p;
	int bytes;
	u32 temp;
	struct device_node *lcd_node;
	struct spi_panel_info *info = &spi_panel->info;

	lcd_node = sprd_panel_find_node_by_name();
	if (!lcd_node) {
		DRM_ERROR("%pOF: could not find %s node\n", np, info->lcd_name);
		return -ENODEV;
	}

	spi_panel->lcd_node = lcd_node;
	spi_panel->info.of_node = lcd_node;

	rc = of_property_read_u32(lcd_node, "sprd,width-mm", &temp);
	if (!rc)
		info->mode.width_mm = temp;
	else
		info->mode.width_mm = 68;

	rc = of_property_read_u32(lcd_node, "sprd,height-mm", &temp);
	if (!rc)
		info->mode.height_mm = temp;
	else
		info->mode.height_mm = 121;

	rc = of_get_drm_display_mode(lcd_node, &info->mode, 0,
					OF_USE_NATIVE_MODE);
/*	if (rc) {
		DRM_ERROR("get display timing failed\n");
		return rc;
	}
*/
	rc = of_property_read_u32(lcd_node, "hactive", &temp);
	if (!rc)
		info->width = temp;
	pr_info("hactive = %d\n", info->width);

	rc = of_property_read_u32(lcd_node, "vactive", &temp);
	if (!rc)
		info->height = temp;
	pr_info("vactive = %d\n", info->height);

	rc = of_property_read_u32(lcd_node, "bpp", &temp);
	if (!rc)
		info->bpp = temp;
	else
		info->bpp = 24;

	rc = of_property_read_u32(lcd_node, "spi_bus_num", &temp);
	if (!rc)
		info->spi_bus_num = temp;
	pr_info("spi_bus_num = %d\n", info->spi_bus_num);

	rc = of_property_read_u32(lcd_node, "spi_cs", &temp);
	if (!rc)
		info->spi_cs = temp;
	pr_info("spi_cs = %d\n", info->spi_cs);

	rc = of_property_read_u32(lcd_node, "spi_mode", &temp);
	if (!rc)
		info->spi_mode = temp;
	pr_info("spi_mode = %d\n", info->spi_mode);

	rc = of_property_read_u32(lcd_node, "spi_te_gpio", &temp);
	if (!rc)
		info->spi_te_gpio = temp;
	pr_info("spi_te_gpio = %d\n", info->spi_te_gpio);

	rc = of_property_read_u32(lcd_node, "spi_pol_mode", &temp);
	if (!rc)
		info->spi_pol_mode = temp;
	pr_info("spi_pol_mode = %d\n", info->spi_pol_mode);

	rc = of_property_read_u32(lcd_node, "spi_bits_1word", &temp);
	if (!rc)
		info->spi_bits_1word = temp;
	else
		info->spi_bits_1word = 32;
	pr_info("spi_bits_1word = %d\n", info->spi_bits_1word);

	rc = of_property_read_u32(lcd_node, "spi_word_swap", &temp);
	if (!rc)
		info->spi_word_swap = temp;
	else
		info->spi_word_swap = 0;
	pr_info("spi_word_swap = %d\n", info->spi_word_swap);

	rc = of_property_read_u32(lcd_node, "spi_2data_en", &temp);
	if (!rc)
		info->spi_2data_en = temp;
	else
		info->spi_2data_en = 0;
	pr_info("spi_2data_en = %d\n", info->spi_2data_en);


	rc = of_property_read_u32(lcd_node, "sprd,esd-check-enable", &temp);
	if (!rc)
		info->esd_check_en = temp;

	rc = of_property_read_u32(lcd_node, "sprd,esd-check-mode", &temp);
	if (!rc)
		info->esd_check_mode = temp;
	else
		info->esd_check_mode = 1;

	rc = of_property_read_u32(lcd_node, "sprd,esd-check-period", &temp);
	if (!rc)
		info->esd_check_period = temp;
	else
		info->esd_check_period = 1000;

	rc = of_property_read_u32(lcd_node, "sprd,esd-check-register", &temp);
	if (!rc)
		info->esd_check_reg = temp;
	else
		info->esd_check_reg = 0x0A;

	rc = of_property_read_u32(lcd_node, "sprd,esd-check-value", &temp);
	if (!rc)
		info->esd_check_val = temp;
	else
		info->esd_check_val = 0x9C;

	p = of_get_property(lcd_node, "init-data", &bytes);
	if (p) {
		info->cmds[SPI_CMD_CODE_INIT] = p;
		info->cmds_len[SPI_CMD_CODE_INIT] = bytes;
	} else
		DRM_ERROR("can't find sprd,initial-command property\n");

	p = of_get_property(lcd_node, "sleep-in", &bytes);
	if (p) {
		info->cmds[SPI_CMD_CODE_SLEEP_IN] = p;
		info->cmds_len[SPI_CMD_CODE_SLEEP_IN] = bytes;
	} else
		DRM_ERROR("can't find sprd,sleep-in-command property\n");

	p = of_get_property(lcd_node, "sleep-out", &bytes);
	if (p) {
		info->cmds[SPI_CMD_CODE_SLEEP_OUT] = p;
		info->cmds_len[SPI_CMD_CODE_SLEEP_OUT] = bytes;
	} else
		DRM_ERROR("can't find sprd,sleep-out-command property\n");

	rc = of_property_read_u32(lcd_node, "spi_cd_gpio", &temp);
	if (!rc)
		info->spi_cd_gpio = temp;
	else
		info->spi_cd_gpio = 0;

	rc = of_property_read_u32(lcd_node, "spi_endian", &temp);
	if (!rc)
		info->spi_endian = temp;

	rc = of_property_read_u32(lcd_node, "spi_freq", &temp);
	if (!rc)
		info->spi_freq = temp;

	return 0;
}

static int sprd_panel_bind(struct device *dev,
		struct device *master, void *data)
{
	/* do nothing */
	return 0;
}

static void sprd_panel_unbind(struct device *dev,
			struct device *master, void *data)
{
	/* do nothing */
}

static const struct component_ops panel_component_ops = {
	.bind	= sprd_panel_bind,
	.unbind	= sprd_panel_unbind,
};

static int sprd_panel_device_create(struct device *parent,
					struct sprd_spi_panel *panel)
{
	panel->dev.class = display_class;
	panel->dev.parent = parent;
	panel->dev.of_node = panel->info.of_node;
	dev_set_name(&panel->dev, "spi");
	dev_set_drvdata(&panel->dev, panel);

	return device_register(&panel->dev);
}

static void sprd_spi_panel_context_init(struct sprd_spi_panel *spi_panel)
{
	spi_panel->sprd_refresh_cmd[0] = 0x2a;
	spi_panel->sprd_refresh_cmd[1] = 0x2b;
	spi_panel->sprd_refresh_cmd[2] = 0x2c;

	spi_panel->sprd_refresh_data[0][0] = 0x00;
	spi_panel->sprd_refresh_data[0][1] = 0x00;
	spi_panel->sprd_refresh_data[0][2] = 0x00;
	spi_panel->sprd_refresh_data[0][3] = 0xef;

	spi_panel->sprd_refresh_data[1][0] = 0x00;
	spi_panel->sprd_refresh_data[1][1] = 0x00;
	spi_panel->sprd_refresh_data[1][2] = 0x01;
	spi_panel->sprd_refresh_data[1][3] = 0x3f;

	spi_panel->sprd_refresh_transfers[0].len = 1;
	spi_panel->sprd_refresh_transfers[0].tx_buf = &(spi_panel->sprd_refresh_cmd[0]);
	spi_panel->sprd_refresh_transfers[0].bits_per_word = 8;

	spi_panel->sprd_refresh_transfers[1].len = 4;
	spi_panel->sprd_refresh_transfers[1].tx_buf = &(spi_panel->sprd_refresh_data[0][0]);
	spi_panel->sprd_refresh_transfers[1].bits_per_word = 8;

	spi_panel->sprd_refresh_transfers[2].len = 1;
	spi_panel->sprd_refresh_transfers[2].tx_buf = &(spi_panel->sprd_refresh_cmd[1]);
	spi_panel->sprd_refresh_transfers[2].bits_per_word = 8;

	spi_panel->sprd_refresh_transfers[3].len = 4;
	spi_panel->sprd_refresh_transfers[3].tx_buf = &(spi_panel->sprd_refresh_data[1][0]);
	spi_panel->sprd_refresh_transfers[3].bits_per_word = 8;

	spi_panel->sprd_refresh_transfers[4].len = 1;
	spi_panel->sprd_refresh_transfers[4].tx_buf = &(spi_panel->sprd_refresh_cmd[2]);
	spi_panel->sprd_refresh_transfers[4].bits_per_word = 8;
}

static int sprd_spi_panel_probe(struct spi_device *spi_dev)
{
	int ret;
	struct device_node *bl_node;
	struct sprd_spi_panel *spi_panel;
	struct spi_panel_info *info;
	uint16_t width, height, line_bytes;

	spi_panel = devm_kzalloc(&spi_dev->dev, sizeof(*spi_panel), GFP_KERNEL);
	if (!spi_panel)
		return -ENOMEM;

	bl_node = of_parse_phandle(spi_dev->dev.of_node,
					"sprd,backlight", 0);
	if (bl_node) {
		spi_panel->backlight = of_find_backlight_by_node(bl_node);
		of_node_put(bl_node);

		if (spi_panel->backlight) {
			spi_panel->backlight->props.state &= ~BL_CORE_FBBLANK;
			spi_panel->backlight->props.power = FB_BLANK_UNBLANK;
			backlight_update_status(spi_panel->backlight);
			DRM_WARN("backlight set ok\n");
		} else {
			DRM_WARN("backlight is not ready, panel probe deferred\n");
			return -EPROBE_DEFER;
		}
	} else
		DRM_WARN("backlight node not found\n");

	sprd_spi_panel_context_init(spi_panel);

	ret = sprd_panel_parse_dt(spi_dev->dev.of_node, spi_panel);
	if (ret) {
		DRM_ERROR("parse panel info failed\n");
		goto err;
	}
	ret = sprd_panel_gpio_request(&spi_dev->dev, &spi_panel->info);
	if (ret) {
		DRM_WARN("gpio is not ready, panel probe deferred\n");
		return -EPROBE_DEFER;
	}

	ret = sprd_panel_device_create(&spi_dev->dev, spi_panel);
	if (ret) {
		DRM_ERROR("panel device create failed\n");
		goto err;
	}

	info = &spi_panel->info;
	height = info->mode.vdisplay;
	width = info->mode.hdisplay;
	line_bytes = (width * info->bpp) / 8;

	spi_panel->pframe = kzalloc(line_bytes * height, GFP_KERNEL);
	if (!spi_panel->pframe)
		goto err;

	spi_panel->base.dev = &spi_panel->dev;
	spi_panel->base.funcs = &sprd_panel_funcs;
	drm_panel_init(&spi_panel->base);
	drm_panel_add(&spi_panel->base);

	sprd_spi_panel_sysfs_init(&spi_panel->dev);
	spi_panel->spi_dev = spi_dev;
	spi_dev->bits_per_word = spi_panel->info.spi_bits_1word;
	spi_dev->max_speed_hz = spi_panel->info.spi_freq;
	spi_dev->mode = spi_panel->info.spi_mode;
	spi_dev->chip_select = spi_panel->info.spi_cs;
	sprd_spi_config(spi_panel);

	ret = spi_setup(spi_dev);
	if (ret < 0) {
		DRM_ERROR("spi setup failed\n");
		goto err_pframe;
	}

	device_init_wakeup(&spi_dev->dev, 1);
	spi_set_drvdata(spi_dev, spi_panel);
	INIT_DELAYED_WORK(&spi_panel->esd_work, sprd_panel_spi_esd_work_func);

	if (spi_panel->info.esd_check_en) {
		schedule_delayed_work(&spi_panel->esd_work,
					msecs_to_jiffies(2000));
		spi_panel->esd_work_pending = true;
	}

	component_add(&spi_dev->dev, &panel_component_ops);
	sema_init(&spi_panel->transfer_lock, 1);
	spi_panel->enabled = true;
	DRM_INFO("%s success!\n", __func__);

	return 0;

err_pframe:
	kfree(spi_panel->pframe);
err:
	kfree(spi_panel);
	return -ENODEV;
}

static int sprd_spi_panel_remove(struct spi_device *spi)
{
	struct sprd_spi_panel *spi_panel = spi_get_drvdata(spi);

	sprd_panel_disable(&spi_panel->base);
	drm_panel_remove(&spi_panel->base);

	spi_panel->spi_dev = NULL;
	spi_set_drvdata(spi, NULL);

	return 0;
}

static const struct spi_device_id spi_panel_id[] = {
	{"sprd-spi-panel", 0 },
	{ }
};

static const struct of_device_id rgb_panel_of_match[] = {
	{ .compatible = "sprd,generic-spi-panel", },
	{ }
};
MODULE_DEVICE_TABLE(of, rgb_panel_of_match);

struct spi_driver sprd_spi_panel_driver = {
	.driver = {
		.name = "sprd-spi-panel-drv",
		.of_match_table = rgb_panel_of_match,
	},
	.probe = sprd_spi_panel_probe,
	.remove = sprd_spi_panel_remove,
	.id_table = spi_panel_id,
};
