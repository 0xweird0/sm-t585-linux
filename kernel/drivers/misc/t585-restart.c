// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
#include <linux/init.h>
#include <linux/mfd/syscon.h>
#include <linux/of.h>
#include <linux/reboot.h>
#include <linux/regmap.h>

#define NOTE		0x0808
#define NOTE_RESTART	0x12345678

static struct regmap *pmu;

static int leave_note(struct sys_off_data *data)
{
	regmap_write(pmu, NOTE, NOTE_RESTART);
	return NOTIFY_DONE;
}

static int __init t585_restart_init(void)
{
	struct sys_off_handler *handler;
	struct device_node *np;

	if (!of_machine_is_compatible("samsung,gtaxllte"))
		return 0;

	np = of_find_compatible_node(NULL, NULL, "samsung,exynos7870-pmu");
	if (!np)
		return -ENODEV;
	pmu = syscon_node_to_regmap(np);
	of_node_put(np);
	if (IS_ERR(pmu))
		return PTR_ERR(pmu);

	handler = register_sys_off_handler(SYS_OFF_MODE_RESTART,
					   SYS_OFF_PRIO_HIGH + 1, leave_note, NULL);
	return PTR_ERR_OR_ZERO(handler);
}
late_initcall(t585_restart_init);
