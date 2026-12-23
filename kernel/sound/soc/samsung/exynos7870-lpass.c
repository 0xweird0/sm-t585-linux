// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

#define DISPAUD_CFG_MIXER_SWRST		BIT(0)
#define DISPAUD_CFG_MI2S_SWRST		BIT(1)
#define DISPAUD_CFG_AMP_SWRST		BIT(2)
#define DISPAUD_CFG_ADMA_SWRST		BIT(3)
#define DISPAUD_CFG_ALL_SWRST		(DISPAUD_CFG_MIXER_SWRST | \
					 DISPAUD_CFG_MI2S_SWRST | \
					 DISPAUD_CFG_AMP_SWRST | \
					 DISPAUD_CFG_ADMA_SWRST)

#define PMU_GPIO_MODE_AUD_SYS_PWR_REG	0x1340
#define PMU_PAD_RETENTION_AUD_OPTION	0x3028
#define PAD_INITIATE_WAKEUP_FROM_LOWPWR	BIT(28)

struct exynos7870_lpass {
	struct device *dev;
	void __iomem *cfg;
	struct regmap *pmu;
	struct clk_bulk_data *clks;
	int num_clks;
};

static void exynos7870_lpass_reset(struct exynos7870_lpass *lpass)
{
	u32 val = readl(lpass->cfg);

	dev_dbg(lpass->dev, "DISPAUD_CFG before reset: %#x\n", val);
	writel(val | DISPAUD_CFG_ALL_SWRST, lpass->cfg);
	udelay(100);
	writel(val & ~DISPAUD_CFG_ALL_SWRST, lpass->cfg);
}

static void exynos7870_lpass_release_pads(struct exynos7870_lpass *lpass)
{
	if (!lpass->pmu)
		return;

	regmap_update_bits(lpass->pmu, PMU_GPIO_MODE_AUD_SYS_PWR_REG,
			   BIT(0), BIT(0));
	regmap_update_bits(lpass->pmu, PMU_PAD_RETENTION_AUD_OPTION,
			   PAD_INITIATE_WAKEUP_FROM_LOWPWR,
			   PAD_INITIATE_WAKEUP_FROM_LOWPWR);
}

static int exynos7870_lpass_enable(struct exynos7870_lpass *lpass)
{
	int ret;

	ret = clk_bulk_prepare_enable(lpass->num_clks, lpass->clks);
	if (ret)
		return ret;

	exynos7870_lpass_reset(lpass);
	exynos7870_lpass_release_pads(lpass);

	return 0;
}

static int exynos7870_lpass_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct exynos7870_lpass *lpass;
	int ret;

	lpass = devm_kzalloc(dev, sizeof(*lpass), GFP_KERNEL);
	if (!lpass)
		return -ENOMEM;

	lpass->dev = dev;

	lpass->cfg = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(lpass->cfg))
		return PTR_ERR(lpass->cfg);

	lpass->pmu = syscon_regmap_lookup_by_phandle_optional(dev->of_node,
							"samsung,pmu-syscon");
	if (IS_ERR(lpass->pmu))
		return dev_err_probe(dev, PTR_ERR(lpass->pmu),
				     "bad samsung,pmu-syscon\n");

	lpass->num_clks = devm_clk_bulk_get_all(dev, &lpass->clks);
	if (lpass->num_clks < 0)
		return dev_err_probe(dev, lpass->num_clks,
				     "failed to get clocks\n");

	ret = exynos7870_lpass_enable(lpass);
	if (ret)
		return dev_err_probe(dev, ret, "failed to enable clocks\n");

	platform_set_drvdata(pdev, lpass);

	ret = devm_of_platform_populate(dev);
	if (ret) {
		clk_bulk_disable_unprepare(lpass->num_clks, lpass->clks);
		return dev_err_probe(dev, ret, "failed to populate children\n");
	}

	dev_info(dev, "audio subsystem up (%d clocks)\n", lpass->num_clks);
	return 0;
}

static void exynos7870_lpass_remove(struct platform_device *pdev)
{
	struct exynos7870_lpass *lpass = platform_get_drvdata(pdev);

	clk_bulk_disable_unprepare(lpass->num_clks, lpass->clks);
}

static int exynos7870_lpass_resume(struct device *dev)
{
	struct exynos7870_lpass *lpass = dev_get_drvdata(dev);

	exynos7870_lpass_release_pads(lpass);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(exynos7870_lpass_pm, NULL,
				exynos7870_lpass_resume);

static const struct of_device_id exynos7870_lpass_of_match[] = {
	{ .compatible = "samsung,exynos7870-lpass" },
	{ }
};
MODULE_DEVICE_TABLE(of, exynos7870_lpass_of_match);

static struct platform_driver exynos7870_lpass_driver = {
	.driver = {
		.name = "exynos7870-lpass",
		.of_match_table = exynos7870_lpass_of_match,
		.pm = pm_sleep_ptr(&exynos7870_lpass_pm),
	},
	.probe = exynos7870_lpass_probe,
	.remove = exynos7870_lpass_remove,
};
module_platform_driver(exynos7870_lpass_driver);

MODULE_DESCRIPTION("Exynos7870 audio subsystem glue");
MODULE_LICENSE("GPL");
