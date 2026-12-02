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

#define pr_fmt(fmt) "sfp_iprelay: " fmt

#include <net/genetlink.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/netdevice.h>
#include <linux/inetdevice.h>
#include <linux/etherdevice.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <net/ipv6.h>
#include <linux/if_arp.h>
#include <linux/if_vlan.h>

#include "sfp.h"
#include "sfp_iprelay.h"

static int global_index;
spinlock_t bind_lock; /* Spinlock for sfp iprelay bind */

LIST_HEAD(relay_binds);

static int tmp_debug __read_mostly;
module_param(tmp_debug, int, 0644);
MODULE_PARM_DESC(tmp_debug, "debug trace switch");

#define DEBUG_LEN 28

static struct nla_policy sfp_iprelay_genl_policy[SFP_IPRELAY_A_MAX + 1] = {
	[SFP_IPRELAY_A_LAN_IFNAME] = {.type = NLA_STRING},
	[SFP_IPRELAY_A_WAN_IFNAME] = {.type = NLA_STRING},
};

static void sfp_skb_len_trim(struct sk_buff *skb, enum sfp_relay_type type, bool uplink)
{
	struct iphdr *iph;
	struct ipv6hdr *ipv6h;
	struct net_device *dev;
	unsigned int real_len = 0;
	unsigned int payload_len;
	unsigned int arphdr_len = 0;
	bool ip_arp = true;
	struct vlan_ethhdr *vethdr;

	dev = skb->dev;

	switch (ntohs(skb->protocol)) {
	case ETH_P_IP:
		iph = ip_hdr(skb);
		real_len = ntohs(iph->tot_len);
		break;
	case ETH_P_IPV6:
		ipv6h = ipv6_hdr(skb);
		payload_len = ntohs(ipv6h->payload_len);
		real_len = payload_len + sizeof(struct ipv6hdr);
		break;
	case ETH_P_ARP:
		real_len = arp_hdr_len(dev);
		break;
	case ETH_P_8021Q:
		vethdr = (struct vlan_ethhdr *)(skb->head + skb->mac_header);
		switch (ntohs(vethdr->h_vlan_encapsulated_proto)) {
		case ETH_P_IP:
			iph = (struct iphdr *)(skb->data + ETH_HLEN +
					sizeof(struct vlan_hdr));
			real_len = ntohs(iph->tot_len) +
					sizeof(struct vlan_hdr);
			break;
		case ETH_P_IPV6:
			ipv6h = (struct ipv6hdr *)(skb->data + ETH_HLEN +
					sizeof(struct vlan_hdr));
			payload_len = ntohs(ipv6h->payload_len);
			real_len = payload_len + sizeof(struct ipv6hdr) +
					sizeof(struct vlan_hdr);
			break;
		case ETH_P_ARP:
			arphdr_len = arp_hdr_len(dev);
			real_len = arphdr_len + sizeof(struct vlan_hdr);
			break;
		default:
			ip_arp = false;
			pr_info_ratelimited("skb %p has vlan, support v4/v6/arp only\n",
					skb);
			break;
		}
		break;
	default:
		ip_arp = false;
		pr_info_ratelimited("skb %p, just support v4/v6/arp\n", skb);
		break;
	}

	if ((type == SFP_IPRELAY_ETHER) && !uplink)
		real_len += ETH_HLEN;

	if (ip_arp)
		skb_trim(skb, real_len);
}

struct net_device *sfp_iprelay_get_wandev_by_lan(struct net_device *lan_dev)
{
	struct sfp_iprelay_bind *bind;

	if (!get_sfp_iprelay_enable())
		goto out;

	if (!lan_dev)
		goto out;

	rcu_read_lock_bh();

	if (list_empty(&relay_binds)) {
		rcu_read_unlock_bh();
		pr_err("no bind exist\n");
		goto out;
	}

	list_for_each_entry_rcu(bind, &relay_binds, node) {
		if (lan_dev->ifindex == bind->lan_ifindex) {
			rcu_read_unlock_bh();
			return bind->wan_netdev;
		}
	}
	rcu_read_lock_bh();
out:
	return NULL;
}
EXPORT_SYMBOL(sfp_iprelay_get_wandev_by_lan);

static void sfp_iprelay_may_print_data(struct sk_buff *skb, int len,
				       struct sfp_iprelay_bind *bind,
				       bool uplink)
{
	int i;
	char str[100] = {0};
	char *off = str;
	unsigned char *p;

	p = skb->data;
	for (i = 0; i < len; i++) {
		if (i > 0 && i % 16 == 0) {
			pr_info("%s\n", str);
			memset(str, 0, sizeof(str));
			off = str;
		}
		off += sprintf(off, "%02x ", *(p + i));
	}

	pr_info("%s %s -> %s\n",
		uplink ? "uplink" : "downlink",
		bind->lan_netdev->name,
		bind->wan_netdev->name);
	pr_info("skb %p, dev %s len %d, %s\n", skb, skb->dev->name, skb->len, str);
}

bool sfp_is_netdev_vlan_rx_offload(struct net_device *netdev)
{
	if (netdev->features & NETIF_F_HW_VLAN_CTAG_RX)
		return true;

	return false;
}

bool sfp_skb_vlan_tag_present(const struct sk_buff *skb)
{
	struct ethhdr *ethh;

	ethh = eth_hdr(skb);
	if (ntohs(ethh->h_proto) == ETH_P_8021Q)
		return true;

	return false;
}

int sfp_iprelay_process(struct sk_buff *skb)
{
	int ret = 0;
	struct sfp_iprelay_bind *bind;
	struct net_device *netdev = skb->dev;
	int ifindex = netdev->ifindex;
	bool match = false;
	bool uplink = false;

	if (!get_sfp_iprelay_enable()) {
		pr_debug("sfp iprelay disabled\n");
		return 1;
	}

	rcu_read_lock_bh();

	if (list_empty(&relay_binds)) {
		rcu_read_unlock_bh();
		pr_err("no bind exist\n");
		return -EINVAL;
	}

	list_for_each_entry_rcu(bind, &relay_binds, node) {
		if (ifindex == bind->lan_ifindex) {
			skb->dev = bind->wan_netdev;
			match = true;
			uplink = true;
			break;
		} else if (ifindex == bind->wan_ifindex) {
			skb->dev = bind->lan_netdev;
			match = true;
			break;
		}
	}

	if (!match) {
		rcu_read_unlock_bh();
		pr_err("no bind for this skb\n");
		ret = -EINVAL;
		return ret;
	}
	rcu_read_unlock_bh();

	/*
	 * SFP_IPRELAY_ETHER: for 5glan
	 * SFP_IPRELAY_RAWIP: for mbim
	 */
	if (bind->type == SFP_IPRELAY_ETHER) {

		skb_set_network_header(skb, uplink ? 0 : ETH_HLEN);

		ret = skb_linearize(skb);
		if (unlikely(ret))
			return -ENOMEM;

		sfp_skb_len_trim(skb, SFP_IPRELAY_ETHER, uplink);

		if (uplink)
			skb_push(skb, ETH_HLEN);
	} else {
		sfp_skb_len_trim(skb, SFP_IPRELAY_RAWIP, false);
	}

	/* debug only, echo 1 > /sys/module/parameters/sfp_iprelay/tmp_debug */
	if (tmp_debug)
		sfp_iprelay_may_print_data(skb, DEBUG_LEN, bind, uplink);

	ret = dev_queue_xmit(skb);
	if (ret) {
		if (skb) {
			pr_debug("relay to %s fail, err %d\n", skb->dev->name,
			       ret);
		}
	}
	return 0;
}
EXPORT_SYMBOL(sfp_iprelay_process);

struct net_device *sfp_netdev_get_by_name(const char *name)
{
	struct net_device *netdev;

	netdev = dev_get_by_name(&init_net, name);
	if (netdev)
		dev_hold(netdev);

	return netdev;
}

int sfp_iprelay_add_bind(const char *lan_ifname,
			 const char *wan_ifname,
			 bool added_by_user)
{
	int ret = 0;
	struct sfp_iprelay_bind *bind;
	struct sfp_iprelay_bind *iprelay_bind;
	struct net_device *lan_netdev;
	struct net_device *wan_netdev;

	if (!lan_ifname || !wan_ifname) {
		pr_err("illegal lan/wan name\n");
		return -EINVAL;
	}

	lan_netdev = sfp_netdev_get_by_name(lan_ifname);
	if (!lan_netdev) {
		pr_err("fail to find lan_ifname %s to add\n", lan_ifname);
		ret = -EINVAL;
		goto out1;
	}

	wan_netdev = sfp_netdev_get_by_name(wan_ifname);
	if (!wan_netdev) {
		pr_err("fail to find wan_ifname %s to add\n", wan_ifname);
		ret = -EINVAL;
		goto out2;
	}

	spin_lock_bh(&bind_lock);
	rcu_read_lock_bh();
	list_for_each_entry_rcu(bind, &relay_binds, node) {
		if (bind->lan_ifindex == lan_netdev->ifindex ||
		    bind->wan_ifindex == wan_netdev->ifindex) {
			ret = -EEXIST;
			pr_info("bind exist, index %d, lan [%d, %s] <-> wan[%d, %s]\n",
				bind->index,
				bind->lan_ifindex, lan_netdev->name,
				bind->wan_ifindex, wan_netdev->name);
			goto out3;
		}
	}

	iprelay_bind = kzalloc(sizeof(*iprelay_bind), GFP_KERNEL);
	if (!iprelay_bind) {
		ret = -ENOMEM;
		goto out3;
	}

	iprelay_bind->index = global_index++;
	iprelay_bind->lan_ifindex = lan_netdev->ifindex;
	iprelay_bind->wan_ifindex = wan_netdev->ifindex;
	iprelay_bind->lan_netdev = lan_netdev;
	iprelay_bind->wan_netdev = wan_netdev;
	/* ugly */
	if (!strncmp(lan_netdev->name, "sipa_mbim", 9))
		iprelay_bind->type = SFP_IPRELAY_RAWIP;
	else
		iprelay_bind->type = SFP_IPRELAY_ETHER;

	iprelay_bind->added_by_user = added_by_user;

	list_add_rcu(&iprelay_bind->node, &relay_binds);
	pr_info("add bind index %d, lan [%d, %s] <-> wan[%d, %s]\n",
		iprelay_bind->index,
		iprelay_bind->lan_ifindex, lan_netdev->name,
		iprelay_bind->wan_ifindex, wan_netdev->name);
out3:
	rcu_read_unlock_bh();
	spin_unlock_bh(&bind_lock);
	dev_put(wan_netdev);
out2:
	dev_put(lan_netdev);
out1:
	return ret;
}

static void sfp_iprelay_bind_destroy(struct rcu_head *head)
{
	struct sfp_iprelay_bind *bind = container_of(head, struct sfp_iprelay_bind, rcu);

	dev_put(bind->lan_netdev);
	dev_put(bind->wan_netdev);
	kfree(bind);
}

int sfp_iprelay_del_bind(const char *lan_ifname, const char *wan_ifname)
{
	int ret = 0;
	struct sfp_iprelay_bind *bind;
	struct net_device *lan_netdev;
	struct net_device *wan_netdev;

	lan_netdev = sfp_netdev_get_by_name(lan_ifname);
	if (!lan_netdev) {
		pr_err("fail to find lan_ifname %s to del\n", lan_ifname);
		ret = -EINVAL;
		goto out1;
	}

	wan_netdev = sfp_netdev_get_by_name(wan_ifname);
	if (!wan_netdev) {
		pr_err("fail to find wan_ifname %s to del\n", wan_ifname);
		ret = -EINVAL;
		goto out2;
	}

	spin_lock_bh(&bind_lock);
	rcu_read_lock_bh();
	list_for_each_entry_rcu(bind, &relay_binds, node) {
		if (bind->lan_ifindex == lan_netdev->ifindex ||
		    bind->wan_ifindex == wan_netdev->ifindex) {
			pr_info("del bind, index %d, lan [%d, %s] <-> wan[%d, %s]\n",
				bind->index,
				bind->lan_ifindex, lan_netdev->name,
				bind->wan_ifindex, wan_netdev->name);
			list_del_rcu(&bind->node);
			call_rcu(&bind->rcu, sfp_iprelay_bind_destroy);
			break;
		}
	}

	rcu_read_unlock_bh();
	spin_unlock_bh(&bind_lock);
	dev_put(wan_netdev);
out2:
	dev_put(lan_netdev);
out1:
	return ret;
}

void sfp_iprelay_flush_bind(void)
{
	struct sfp_iprelay_bind *bind;

	pr_info("flush all iprelay bind");
	spin_lock_bh(&bind_lock);
	rcu_read_lock_bh();
	list_for_each_entry_rcu(bind, &relay_binds, node) {
		list_del_rcu(&bind->node);
		call_rcu(&bind->rcu, sfp_iprelay_bind_destroy);
	}
	rcu_read_unlock_bh();
	spin_unlock_bh(&bind_lock);
}
EXPORT_SYMBOL(sfp_iprelay_flush_bind);

static int
sfp_iprelay_do_add_bind(struct sk_buff *skb, struct genl_info *info)
{
	int ret;
	struct nlattr *nla;
	char *lan_ifname;
	char *wan_ifname;

	nla = info->attrs[SFP_IPRELAY_A_LAN_IFNAME];
	if (!nla) {
		pr_err("add bind, LAN_IFNAME attr not exist!");
		return -EINVAL;
	}
	lan_ifname = (char *)nla_data(nla);

	nla = info->attrs[SFP_IPRELAY_A_WAN_IFNAME];
	if (!nla) {
		pr_err("add bind, WAN_IFNAME attr not exist!");
		return -EINVAL;
	}
	wan_ifname = (char *)nla_data(nla);

	ret = sfp_iprelay_add_bind(lan_ifname, wan_ifname, false);

	return ret;
}

static int
sfp_iprelay_do_del_bind(struct sk_buff *skb, struct genl_info *info)
{
	int ret;
	struct nlattr *nla;
	char *lan_ifname;
	char *wan_ifname;

	nla = info->attrs[SFP_IPRELAY_A_LAN_IFNAME];
	if (!nla) {
		pr_err("del bind, LAN_IFNAME attr not exist!");
		return -EINVAL;
	}
	lan_ifname = (char *)nla_data(nla);

	nla = info->attrs[SFP_IPRELAY_A_WAN_IFNAME];
	if (!nla) {
		pr_err("del bind, WAN_IFNAME attr not exist!");
		return -EINVAL;
	}
	wan_ifname = (char *)nla_data(nla);

	ret = sfp_iprelay_del_bind(lan_ifname, wan_ifname);

	return ret;
}

static int
sfp_iprelay_do_flush_bind(struct sk_buff *skb, struct genl_info *info)
{
	sfp_iprelay_flush_bind();

	return 0;
}

static struct genl_ops sfp_iprelay_genl_ops[] = {
	{
		.cmd = SFP_IPRELAY_C_ADD_BIND,
		.flags = GENL_ADMIN_PERM,
		.doit = sfp_iprelay_do_add_bind,
	},
	{
		.cmd = SFP_IPRELAY_C_DEL_BIND,
		.flags = GENL_ADMIN_PERM,
		.doit = sfp_iprelay_do_del_bind,
	},
	{
		.cmd = SFP_IPRELAY_C_FLUSH_BIND,
		.flags = GENL_ADMIN_PERM,
		.doit = sfp_iprelay_do_flush_bind,
	},
};

static struct genl_family sfp_iprelay_genl_family = {
	.hdrsize	= 0,
	.name		= SFP_IPRELAY_GENL_NAME,
	.version	= SFP_IPRELAY_GENL_VER,
	.maxattr	= SFP_IPRELAY_A_MAX,
	.policy		= sfp_iprelay_genl_policy,
	.ops		= sfp_iprelay_genl_ops,
	.n_ops		= ARRAY_SIZE(sfp_iprelay_genl_ops),
};

int __init sfp_iprelay_init(void)
{
	int err;

	spin_lock_init(&bind_lock);
	INIT_LIST_HEAD(&relay_binds);

	err = genl_register_family(&sfp_iprelay_genl_family);
	pr_info("genl_register_family err %d\n", err);
	return err;
}

void sfp_iprelay_exit(void)
{
	sfp_iprelay_flush_bind();
	genl_unregister_family(&sfp_iprelay_genl_family);
}

