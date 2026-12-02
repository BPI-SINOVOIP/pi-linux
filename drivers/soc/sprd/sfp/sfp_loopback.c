// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (C) 2019 Spreadtrum Communications Inc.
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

#define pr_fmt(fmt) "sfp_loopback: " fmt

#include <linux/kernel.h>
#include <linux/skbuff.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include <linux/udp.h>

#include "sfp.h"

int sfp_loopback_process(struct sk_buff *skb)
{
	int copy_num = 0;
	struct iphdr *iph;
	struct udphdr *uh;
	struct ethhdr *eh;
	struct sk_buff *copy_skb;
	__be32 tmpaddr;
	char tmpmac[ETH_ALEN];
	int ihlen;

	copy_num = get_sfp_loopback_enable();
	if (!copy_num)
		return 1;

	skb_reset_network_header(skb);
	iph = ip_hdr(skb);
	if (iph->version == 0x6) {
		return 1;
	} else if (iph->version == 0x4) {
		if (iph->protocol != IPPROTO_UDP)
			return 1;

		ihlen = iph->ihl << 2;
		skb_set_transport_header(skb, ihlen);
		uh = udp_hdr(skb);
		if (ntohs(uh->dest) == 5001 || ntohs(uh->dest) == 5201) {
			/* swap src/dst addr */
			tmpaddr = iph->saddr;
			iph->saddr = iph->daddr;
			iph->daddr = tmpaddr;

			skb_push(skb, ETH_HLEN);
			eh = eth_hdr(skb);

			memcpy(tmpmac, eh->h_dest, ETH_ALEN);
			memcpy(eh->h_dest, eh->h_source, ETH_ALEN);
			memcpy(eh->h_source, tmpmac, ETH_ALEN);
			while (--copy_num) {
				copy_skb = skb_clone(skb, GFP_ATOMIC);
				dev_queue_xmit(copy_skb);
			}
			dev_queue_xmit(skb);
			return 0;
		}
	}
	return 1;
}
EXPORT_SYMBOL(sfp_loopback_process);
