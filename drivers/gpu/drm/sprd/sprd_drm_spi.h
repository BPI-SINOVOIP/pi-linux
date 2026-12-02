/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (C) 2020 Unisoc Inc.
 */

#ifndef _SPRD_SPI_H_
#define _SPRD_SPI_H_

#include <linux/of.h>
#include <linux/device.h>

#include <drm/drm_connector.h>
#include <drm/drm_encoder.h>
#include <drm/drm_print.h>
#include <drm/drm_panel.h>

#include <video/videomode.h>

#include "disp_lib.h"
#include "sprd_spi_panel.h"

struct sprd_spi {
	struct drm_encoder encoder;
	struct drm_connector connector;
	struct drm_panel *panel;
	struct device *dev;
};

void sprd_spi_encoder_disable(struct drm_encoder *encoder);
void sprd_spi_encoder_enable(struct drm_encoder *encoder);

#endif /* _SPRD_SPI_H_ */
