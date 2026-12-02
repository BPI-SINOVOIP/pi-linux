/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Copyright (C) 2020 Spreadtrum Communications Inc.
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
#ifndef SFP_IPRELAY_H_
#define SFP_IPRELAY_H_

#include <linux/list.h>

#define SFP_IPRELAY_GENL_NAME "iprelay"
#define SFP_IPRELAY_GENL_VER 0x1

extern struct list_head relay_binds;

enum sfp_relay_attr {
	SFP_IPRELAY_A_UNSEPC,
	SFP_IPRELAY_A_LAN_IFNAME,
	SFP_IPRELAY_A_WAN_IFNAME,
	__SFP_IPRELAY_A_MAX
};

#define SFP_IPRELAY_A_MAX (__SFP_IPRELAY_A_MAX - 1)

enum sfp_relay_cmds {
	SFP_IPRELAY_C_UNSPEC,
	SFP_IPRELAY_C_ADD_BIND,
	SFP_IPRELAY_C_DEL_BIND,
	SFP_IPRELAY_C_FLUSH_BIND,
	__SFP_IPRELAY_C_MAX
};

#define SFP_IPRELAY_C_MAX (__SFP_IPRELAY_C_MAX - 1)

enum sfp_relay_type {
	SFP_IPRELAY_UNSPEC,
	SFP_IPRELAY_RAWIP,
	SFP_IPRELAY_ETHER,
};

struct sfp_iprelay_bind {
	struct list_head node;
	struct rcu_head rcu;
	int index;
	int lan_ifindex;
	int wan_ifindex;
	struct net_device *lan_netdev;
	struct net_device *wan_netdev;
	enum sfp_relay_type type;
	bool added_by_user;
};

int sfp_iprelay_add_bind(const char *lan_ifname, const char *wan_ifname,
			 bool added_by_user);
int sfp_iprelay_del_bind(const char *lan_ifname, const char *wan_ifname);
void sfp_iprelay_flush_bind(void);

#endif
