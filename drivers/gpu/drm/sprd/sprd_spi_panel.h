/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (C) 2020 Unisoc Inc.
 */

#ifndef _SPRD_SPI_PANEL_H_
#define _SPRD_SPI_PANEL_H_

#include <linux/backlight.h>
#include <linux/of.h>
#include <linux/regulator/consumer.h>
#include <linux/workqueue.h>
#include <linux/spi/spi.h>

#include <drm/drm_modes.h>
#include <drm/drm_panel.h>

#include "sprd_plane.h"
#include "sprd_crtc.h"

enum {
	SPI_CMD_CODE_INIT = 0,
	SPI_CMD_CODE_SLEEP_IN,
	SPI_CMD_CODE_SLEEP_OUT,
	SPI_CMD_CODE_MAX,
};

struct spi_cmd_desc {
	u8 data_type;
	u8 wait;
	u8 wc_h;
	u8 wc_l;
	u8 payload[];
};

struct spi_reset_sequence {
	u32 items;
	struct gpio_timing *timing;
};

struct spi_panel_info {
	/* common parameters */
	struct device_node *of_node;
	struct drm_display_mode mode;
	struct drm_display_mode *buildin_modes;
	struct gpio_desc *avdd_gpio;
	struct gpio_desc *avee_gpio;
	struct gpio_desc *reset_gpio;
	struct spi_reset_sequence rst_on_seq;
	struct spi_reset_sequence rst_off_seq;
	int display_mode_count;
	int num_buildin_modes;
	int cmds_len[SPI_CMD_CODE_MAX];
	const void *cmds[SPI_CMD_CODE_MAX];
	char lcd_name[50];
	bool gpio_request_result;

	/* esd check parameters*/
	bool esd_check_en;
	u8 esd_check_mode;
	u16 esd_check_period;
	u32 esd_check_reg;
	u32 esd_check_val;

	/* spi interface spec parameters */
	struct gpio_desc *cd_gpio;
	uint8_t bpp;
	uint16_t spi_bus_mode;
	uint16_t spi_te_pol;
	uint16_t spi_mode;
	uint16_t spi_cd_gpio;
	uint16_t spi_te_gpio;
	uint32_t spi_freq;
	uint32_t spi_sync_delay;
	uint8_t spi_bus_num;
	uint8_t spi_pol_mode;
	uint8_t spi_cs;
	uint8_t spi_endian;
	uint8_t spi_2data_en;
	uint8_t spi_bits_1word;
	uint32_t spi_word_swap;
	uint32_t width;
	uint32_t height;
};

/* spi interface parameters */
struct sprd_spi_panel {
	struct device dev;
	struct drm_panel base;
	struct spi_device *spi_dev;
	struct spi_panel_info info;
	struct drm_display_mode mode;
	struct device_node *lcd_node;
	struct backlight_device *backlight;
	struct completion spi_complete;
	struct semaphore transfer_lock;
	struct delayed_work esd_work;
	struct spi_transfer sprd_refresh_transfers[5];
	struct spi_message sprd_refresh_msg;
	struct spi_transfer sprd_refresh_xfer;
	unsigned char sprd_refresh_cmd[3];
	unsigned char sprd_refresh_data[2][4];
	uint32_t refresh_len;
	uint32_t *pframe;
	bool first_frame;
	bool esd_work_pending;
	bool enabled;
};

#define to_sprd_spi_panel(panel) container_of(panel, struct sprd_spi_panel, base)
struct device_node *sprd_panel_find_node_by_name(void);
int sprd_spi_refresh(struct sprd_spi_panel *spi_panel,
				struct sprd_layer_state *hwlayer, uint8_t bg_flag);

#endif /* _SPRD_SPI_PANEL_H_ */

