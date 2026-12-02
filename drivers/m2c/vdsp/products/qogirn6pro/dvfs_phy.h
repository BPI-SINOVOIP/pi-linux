/*
* SPDX-FileCopyrightText: 2019-2023 Unisoc (Shanghai) Technologies Co., Ltd
* SPDX-License-Identifier: LicenseRef-Unisoc-General-1.0
*
* Copyright 2019-2023 Unisoc (Shanghai) Technologies Co., Ltd.
* Licensed under the Unisoc General Software License, version 1.0 (the License);
* you may not use this file except in compliance with the License.
* You may obtain a copy of the License at
* https://www.unisoc.com/en_us/license/UNISOC_GENERAL_LICENSE_V1.0-EN_US
* Software distributed under the License is distributed on an "AS IS" BASIS,
* WITHOUT WARRANTIES OF ANY KIND, either express or implied.
* See the Unisoc General Software License, version 1.0 for more details.
*/

#ifndef _DVFS_PHY_H_
#define _DVFS_PHY_H_
#include <linux/types.h>

struct dvfs_phy_ops {
	int (*enable)(void *hw_arg);
	int (*disable)(void *hw_arg);
	uint32_t (*level_to_freq)(uint32_t level);
	int (*setdvfs)(void *hw_arg,uint32_t level);
	int (*set_voltage) (void *hw_arg, uint32_t voltage);
	int (*set_freq) (void *hw_arg, uint32_t freq);
};

struct dvfs_phy_desc {
	struct dvfs_phy_ops *ops;
};

struct dvfs_phy_desc *get_dvfs_phy_desc(void);

#endif


