// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
#include <linux/etherdevice.h>
#include <linux/hex.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/slab.h>

struct address {
	const char *compatible;
	const char *property;
	bool low_first;
	u8 value[ETH_ALEN];
};

static struct address wifi = {
	.compatible = "qcom,ath10k",
	.property = "local-mac-address",
};

static struct address bluetooth = {
	.compatible = "qcom,qca9377-bt",
	.property = "local-bd-address",
	.low_first = true,
};

static int address_set(const char *text, const struct kernel_param *kp)
{
	struct address *a = kp->arg;
	struct device_node *np;
	struct property *prop;
	u8 mac[ETH_ALEN], *data;
	int i, ret;

	if (!mac_pton(text, mac) || !is_valid_ether_addr(mac))
		return -EINVAL;
	if (is_valid_ether_addr(a->value))
		return -EBUSY;

	np = of_find_compatible_node(NULL, NULL, a->compatible);
	if (!np)
		return -ENODEV;

	prop = kzalloc(sizeof(*prop), GFP_KERNEL);
	data = kzalloc(ETH_ALEN, GFP_KERNEL);
	if (!prop || !data) {
		ret = -ENOMEM;
		goto fail;
	}
	for (i = 0; i < ETH_ALEN; i++)
		data[i] = mac[a->low_first ? ETH_ALEN - 1 - i : i];
	prop->name = (char *)a->property;
	prop->value = data;
	prop->length = ETH_ALEN;
	ret = of_add_property(np, prop);
	if (ret)
		goto fail;

	ether_addr_copy(a->value, mac);
	of_node_put(np);
	return 0;

fail:
	kfree(data);
	kfree(prop);
	of_node_put(np);
	return ret;
}

static int address_get(char *buf, const struct kernel_param *kp)
{
	const struct address *a = kp->arg;

	return sysfs_emit(buf, "%pM\n", a->value);
}

static const struct kernel_param_ops address_ops = {
	.set = address_set,
	.get = address_get,
};

module_param_cb(wifi, &address_ops, &wifi, 0600);
MODULE_PARM_DESC(wifi, "Wi-Fi address; can be set once, before the driver starts");
module_param_cb(bluetooth, &address_ops, &bluetooth, 0600);
MODULE_PARM_DESC(bluetooth, "Bluetooth address; can be set once, before the driver starts");
