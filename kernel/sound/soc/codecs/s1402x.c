// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/regmap.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>

#define S1402X_REG(x)		((x) * 4)

#define S1402X_SOFT_RSTB	S1402X_REG(0x00)
#define  SOFT_RSTB_DATA		BIT(1)
#define  SOFT_RSTB_SYS		BIT(0)
#define S1402X_IN1_CTL1		S1402X_REG(0x01)
#define S1402X_IN1_CTL2		S1402X_REG(0x02)
#define S1402X_IN1_CTL3		S1402X_REG(0x03)
#define S1402X_IN2_CTL1		S1402X_REG(0x04)
#define S1402X_IN2_CTL2		S1402X_REG(0x05)
#define S1402X_IN2_CTL3		S1402X_REG(0x06)
#define S1402X_IN3_CTL1		S1402X_REG(0x07)
#define S1402X_IN3_CTL2		S1402X_REG(0x08)
#define S1402X_IN3_CTL3		S1402X_REG(0x09)
#define S1402X_HQ_CTL		S1402X_REG(0x0a)
#define  HQ_CTL_MCKO_EN		BIT(2)
#define  HQ_CTL_BCK4_MODE	BIT(1)
#define  HQ_CTL_HQ_EN		BIT(0)
#define S1402X_SLOT_L		S1402X_REG(0x0b)
#define S1402X_SLOT_R		S1402X_REG(0x0c)
#define S1402X_RMIX_CTL		S1402X_REG(0x0d)
#define S1402X_TSLOT		S1402X_REG(0x0e)
#define S1402X_DIG_EN		S1402X_REG(0x0f)
#define  DIG_EN_MIX_EN		BIT(3)
#define  DIG_EN_AP0_EN		BIT(0)
#define S1402X_DMIX1		S1402X_REG(0x10)
#define  DMIX1_MIX_EN1		BIT(3)
#define  DMIX1_MIX_EN2		BIT(7)
#define S1402X_DMIX2		S1402X_REG(0x11)
#define  DMIX2_MIX_EN3		BIT(3)
#define  DMIX2_MIX_EN4		BIT(7)
#define S1402X_DOUTMX1		S1402X_REG(0x16)
#define S1402X_DOUTMX2		S1402X_REG(0x17)
#define S1402X_INAMP_CTL	S1402X_REG(0x18)
#define S1402X_OUTAP1_CTL	S1402X_REG(0x19)
#define S1402X_OUTCP1_CTL	S1402X_REG(0x1a)
#define S1402X_ALC_CTL		S1402X_REG(0x68)
#define S1402X_ALC_SGR		S1402X_REG(0x72)

#define INCTL1_MASTER		BIT(4)
#define INCTL1_MPCM_SLOT_32BCK	(1 << 2)
#define INCTL2_XFS_SHIFT	5
#define INCTL2_XFS_MASK		(0x3 << INCTL2_XFS_SHIFT)
#define  XFS_32FS		0
#define  XFS_48FS		1
#define  XFS_64FS		2
#define INCTL2_DL_MASK		0x3
#define  DL_16BIT		0
#define  DL_24BIT		3
#define INCTL3_PCM_DAD_0BCK	(1 << 5)
#define INCTL3_PCM_DF_SHORT	4
#define INAMP_CTL_RSVD		(2 << 4)
#define INAMP_CTL_XFS_64FS	(XFS_64FS << 2)
#define INAMP_CTL_DL_24BIT	2

#define S1402X_SYSCLK_48K	(24576000U + 100)
#define S1402X_SYSCLK_192K	(49152000U + 100)

struct s1402x {
	struct device *dev;
	struct regmap *regmap;
	struct clk *sysclk;
	struct clk *pclk;
	struct regmap *pmu;
	u32 alive_reg, alive_bit;
	bool alive_active_high;
	bool alive_valid;
	bool bck4_mcko;
};

static bool s1402x_volatile(struct device *dev, unsigned int reg)
{
	return reg == S1402X_SOFT_RSTB;
}

static bool s1402x_accessible(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case S1402X_SOFT_RSTB ... S1402X_DMIX2:
	case S1402X_DOUTMX1 ... S1402X_OUTCP1_CTL:
	case S1402X_ALC_CTL ... S1402X_ALC_SGR:
		return true;
	default:
		return false;
	}
}

static const struct regmap_config s1402x_regmap = {
	.reg_bits = 32,
	.val_bits = 32,
	.reg_stride = 4,
	.max_register = S1402X_ALC_SGR,
	.volatile_reg = s1402x_volatile,
	.readable_reg = s1402x_accessible,
	.writeable_reg = s1402x_accessible,
	.cache_type = REGCACHE_MAPLE,
};

static void s1402x_reset_data(struct s1402x *mx)
{
	regmap_update_bits(mx->regmap, S1402X_SOFT_RSTB, SOFT_RSTB_DATA, 0);
	regmap_update_bits(mx->regmap, S1402X_SOFT_RSTB, SOFT_RSTB_DATA,
			   SOFT_RSTB_DATA);
}

static void s1402x_set_alive(struct s1402x *mx, bool on)
{
	bool set = mx->alive_active_high ? on : !on;

	if (mx->alive_valid)
		regmap_update_bits(mx->pmu, mx->alive_reg, BIT(mx->alive_bit),
				   set ? BIT(mx->alive_bit) : 0);
}

static void s1402x_hw_init(struct s1402x *mx)
{
	struct regmap *map = mx->regmap;

	regmap_write(map, S1402X_SOFT_RSTB, SOFT_RSTB_DATA | SOFT_RSTB_SYS);

	regmap_write(map, S1402X_IN1_CTL2, (XFS_32FS << INCTL2_XFS_SHIFT) | DL_16BIT);
	regmap_write(map, S1402X_IN2_CTL2, (XFS_32FS << INCTL2_XFS_SHIFT) | DL_16BIT);
	regmap_write(map, S1402X_IN3_CTL1, INCTL1_MPCM_SLOT_32BCK);
	regmap_write(map, S1402X_IN3_CTL2, (XFS_32FS << INCTL2_XFS_SHIFT) | DL_16BIT);
	regmap_write(map, S1402X_IN3_CTL3, INCTL3_PCM_DAD_0BCK | INCTL3_PCM_DF_SHORT);
	regmap_write(map, S1402X_SLOT_L, 1);
	regmap_write(map, S1402X_SLOT_R, 2);
	regmap_write(map, S1402X_TSLOT, 1);
	regmap_write(map, S1402X_INAMP_CTL,
		     INAMP_CTL_RSVD | INAMP_CTL_XFS_64FS | INAMP_CTL_DL_24BIT);
	regmap_write(map, S1402X_OUTAP1_CTL, 0);
	regmap_write(map, S1402X_OUTCP1_CTL, 0);
	regmap_write(map, S1402X_HQ_CTL, HQ_CTL_MCKO_EN |
		     (mx->bck4_mcko ? HQ_CTL_BCK4_MODE : 0));

	s1402x_reset_data(mx);

	regmap_write(map, S1402X_DMIX1, DMIX1_MIX_EN1 | DMIX1_MIX_EN2);
	regmap_write(map, S1402X_DMIX2, DMIX2_MIX_EN3 | DMIX2_MIX_EN4);
	regmap_write(map, S1402X_DOUTMX1, 0);
	regmap_write(map, S1402X_DOUTMX2, 0);
	regmap_write(map, S1402X_DIG_EN,
		     DIG_EN_MIX_EN | DIG_EN_AP0_EN);
}

static int s1402x_set_fmt(struct snd_soc_dai *dai, unsigned int fmt)
{
	if ((fmt & SND_SOC_DAIFMT_FORMAT_MASK) != SND_SOC_DAIFMT_I2S)
		return -EINVAL;
	if ((fmt & SND_SOC_DAIFMT_INV_MASK) != SND_SOC_DAIFMT_NB_NF)
		return -EINVAL;
	return 0;
}

static int s1402x_set_bclk_ratio(struct snd_soc_dai *dai, unsigned int ratio)
{
	struct s1402x *mx = snd_soc_component_get_drvdata(dai->component);
	unsigned int xfs;

	switch (ratio) {
	case 32:
		xfs = XFS_32FS;
		break;
	case 48:
		xfs = XFS_48FS;
		break;
	case 64:
		xfs = XFS_64FS;
		break;
	default:
		dev_err(mx->dev, "unsupported bclk ratio %u\n", ratio);
		return -EINVAL;
	}

	return regmap_update_bits(mx->regmap, S1402X_IN1_CTL2, INCTL2_XFS_MASK,
				  xfs << INCTL2_XFS_SHIFT);
}

static int s1402x_hw_params(struct snd_pcm_substream *substream,
			    struct snd_pcm_hw_params *params,
			    struct snd_soc_dai *dai)
{
	struct s1402x *mx = snd_soc_component_get_drvdata(dai->component);
	unsigned int dl, sysclk, hq;
	int ret;

	switch (params_width(params)) {
	case 16:
		dl = DL_16BIT;
		break;
	case 24:
		dl = DL_24BIT;
		break;
	default:
		return -EINVAL;
	}

	switch (params_rate(params)) {
	case 48000:
		sysclk = S1402X_SYSCLK_48K;
		hq = 0;
		break;
	case 192000:
		sysclk = S1402X_SYSCLK_192K;
		hq = HQ_CTL_HQ_EN;
		break;
	default:
		dev_err(mx->dev, "unsupported rate %u\n", params_rate(params));
		return -EINVAL;
	}

	ret = clk_set_rate(mx->sysclk, sysclk);
	if (ret) {
		dev_err(mx->dev, "failed to set sysclk %u: %d\n", sysclk, ret);
		return ret;
	}

	regmap_update_bits(mx->regmap, S1402X_IN1_CTL2, INCTL2_DL_MASK, dl);
	regmap_update_bits(mx->regmap, S1402X_HQ_CTL, HQ_CTL_HQ_EN, hq);

	if (snd_soc_dai_active(dai) == 1)
		s1402x_reset_data(mx);

	return 0;
}

static const struct snd_soc_dai_ops s1402x_dai_ops = {
	.set_fmt = s1402x_set_fmt,
	.set_bclk_ratio = s1402x_set_bclk_ratio,
	.hw_params = s1402x_hw_params,
};

#define S1402X_RATES	(SNDRV_PCM_RATE_48000 | SNDRV_PCM_RATE_192000)
#define S1402X_FORMATS	(SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S24_LE)

static struct snd_soc_dai_driver s1402x_dai = {
	.name = "s1402x-ap0",
	.playback = {
		.stream_name = "AP0 Playback",
		.channels_min = 2,
		.channels_max = 2,
		.rates = S1402X_RATES,
		.formats = S1402X_FORMATS,
	},
	.capture = {
		.stream_name = "AP0 Capture",
		.channels_min = 2,
		.channels_max = 2,
		.rates = S1402X_RATES,
		.formats = S1402X_FORMATS,
	},
	.ops = &s1402x_dai_ops,
	.symmetric_rate = 1,
	.symmetric_channels = 1,
	.symmetric_sample_bits = 1,
};

static const struct snd_kcontrol_new s1402x_controls[] = {
	SOC_SINGLE("RMIX Control", S1402X_RMIX_CTL, 0, 0xff, 0),
	SOC_SINGLE("DMIX1 Control", S1402X_DMIX1, 0, 0xff, 0),
	SOC_SINGLE("DMIX2 Control", S1402X_DMIX2, 0, 0xff, 0),
	SOC_SINGLE("DOUT Mux1", S1402X_DOUTMX1, 0, 0x3f, 0),
	SOC_SINGLE("DOUT Mux2", S1402X_DOUTMX2, 0, 0x7, 0),
	SOC_SINGLE("MCKO Switch", S1402X_HQ_CTL, 2, 1, 0),
	SOC_SINGLE("AP0 En", S1402X_DIG_EN, 0, 1, 0),
	SOC_SINGLE("Mixer En", S1402X_DIG_EN, 3, 1, 0),
	SOC_SINGLE("CH1 Mixer En", S1402X_DMIX1, 3, 1, 0),
	SOC_SINGLE("CH2 Mixer En", S1402X_DMIX1, 7, 1, 0),
	SOC_SINGLE("CH3 Mixer En", S1402X_DMIX2, 3, 1, 0),
	SOC_SINGLE("CH4 Mixer En", S1402X_DMIX2, 7, 1, 0),
};

static const struct snd_soc_component_driver s1402x_component = {
	.controls = s1402x_controls,
	.num_controls = ARRAY_SIZE(s1402x_controls),
	.idle_bias_on = 1,
	.endianness = 1,
};

static int s1402x_parse_alive(struct s1402x *mx)
{
	struct device_node *np = mx->dev->of_node;
	u32 prop[3];

	if (of_property_read_u32_array(np, "samsung,pmu-alive", prop, 3))
		return 0;

	mx->pmu = syscon_regmap_lookup_by_phandle(np, "samsung,pmu-syscon");
	if (IS_ERR(mx->pmu))
		return dev_err_probe(mx->dev, PTR_ERR(mx->pmu),
				     "samsung,pmu-alive needs samsung,pmu-syscon\n");

	mx->alive_reg = prop[0];
	mx->alive_bit = prop[1];
	mx->alive_active_high = !!prop[2];
	mx->alive_valid = true;
	return 0;
}

static int s1402x_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	void __iomem *base;
	struct s1402x *mx;
	int ret;

	mx = devm_kzalloc(dev, sizeof(*mx), GFP_KERNEL);
	if (!mx)
		return -ENOMEM;
	mx->dev = dev;
	mx->bck4_mcko = of_property_read_bool(dev->of_node, "samsung,bck-mcko-mode");

	base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(base))
		return PTR_ERR(base);

	ret = s1402x_parse_alive(mx);
	if (ret)
		return ret;

	mx->pclk = devm_clk_get_enabled(dev, "pclk");
	if (IS_ERR(mx->pclk))
		return dev_err_probe(dev, PTR_ERR(mx->pclk), "no pclk\n");

	mx->sysclk = devm_clk_get_enabled(dev, "sysclk");
	if (IS_ERR(mx->sysclk))
		return dev_err_probe(dev, PTR_ERR(mx->sysclk), "no sysclk\n");

	ret = clk_set_rate(mx->sysclk, S1402X_SYSCLK_48K);
	if (ret)
		dev_warn(dev, "sysclk 24.576 MHz not set: %d\n", ret);

	mx->regmap = devm_regmap_init_mmio(dev, base, &s1402x_regmap);
	if (IS_ERR(mx->regmap))
		return PTR_ERR(mx->regmap);

	platform_set_drvdata(pdev, mx);

	s1402x_set_alive(mx, true);
	s1402x_hw_init(mx);

	dev_info(dev, "S1402X mixer, sysclk %lu Hz\n", clk_get_rate(mx->sysclk));

	return devm_snd_soc_register_component(dev, &s1402x_component,
					       &s1402x_dai, 1);
}

static int s1402x_suspend(struct device *dev)
{
	struct s1402x *mx = dev_get_drvdata(dev);

	regcache_cache_only(mx->regmap, true);
	regcache_mark_dirty(mx->regmap);
	s1402x_set_alive(mx, false);
	return 0;
}

static int s1402x_resume(struct device *dev)
{
	struct s1402x *mx = dev_get_drvdata(dev);
	int ret;

	s1402x_set_alive(mx, true);
	regcache_cache_only(mx->regmap, false);
	ret = regcache_sync(mx->regmap);
	s1402x_reset_data(mx);
	return ret;
}

static DEFINE_SIMPLE_DEV_PM_OPS(s1402x_pm, s1402x_suspend, s1402x_resume);

static const struct of_device_id s1402x_of_match[] = {
	{ .compatible = "samsung,s1402x" },
	{ }
};
MODULE_DEVICE_TABLE(of, s1402x_of_match);

static struct platform_driver s1402x_driver = {
	.driver = {
		.name = "s1402x",
		.of_match_table = s1402x_of_match,
		.pm = pm_sleep_ptr(&s1402x_pm),
	},
	.probe = s1402x_probe,
};
module_platform_driver(s1402x_driver);

MODULE_DESCRIPTION("Samsung S1402X (Exynos7870) audio mixer");
MODULE_LICENSE("GPL");
