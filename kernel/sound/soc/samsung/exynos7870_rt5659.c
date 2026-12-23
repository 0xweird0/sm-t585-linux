// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */

#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>

#include "i2s.h"
#include "../codecs/rt5659.h"

#define GTAXL_MCLK_RATE		26000000

static int exynos7870_rt5659_hw_params(struct snd_pcm_substream *substream,
				       struct snd_pcm_hw_params *params)
{
	struct snd_soc_pcm_runtime *rtd = snd_soc_substream_to_rtd(substream);
	struct snd_soc_dai *cpu_dai = snd_soc_rtd_to_cpu(rtd, 0);
	struct snd_soc_dai *mixer_dai = snd_soc_rtd_to_codec(rtd, 0);
	struct snd_soc_dai *codec_dai = snd_soc_rtd_to_codec(rtd, 1);
	struct device *dev = rtd->card->dev;
	unsigned int rate = params_rate(params);
	unsigned int rfs, bfs, pll_out;
	int ret;

	if (rate == 192000) {
		rfs = 128;
		bfs = 64;
		pll_out = 49152000;
	} else {
		rfs = 512;
		bfs = 32;
		pll_out = 24576000;
	}

	ret = snd_soc_dai_set_sysclk(cpu_dai, SAMSUNG_I2S_CDCLK, rfs,
				     SND_SOC_CLOCK_OUT);
	if (ret < 0)
		goto err;
	ret = snd_soc_dai_set_sysclk(cpu_dai, SAMSUNG_I2S_OPCLK, 0,
				     SAMSUNG_I2S_OPCLK_PCLK);
	if (ret < 0)
		goto err;
	ret = snd_soc_dai_set_sysclk(cpu_dai, SAMSUNG_I2S_RCLKSRC_1, 0, 0);
	if (ret < 0)
		goto err;
	ret = snd_soc_dai_set_clkdiv(cpu_dai, SAMSUNG_I2S_DIV_BCLK, bfs);
	if (ret < 0)
		goto err;

	ret = snd_soc_dai_set_bclk_ratio(mixer_dai, bfs);
	if (ret < 0)
		goto err;

	if (rate == 192000)
		ret = snd_soc_dai_set_pll(codec_dai, 0, RT5659_PLL1_S_BCLK1,
					  rate * bfs, pll_out);
	else
		ret = snd_soc_dai_set_pll(codec_dai, 0, RT5659_PLL1_S_MCLK,
					  GTAXL_MCLK_RATE, pll_out);
	if (ret < 0)
		goto err;

	ret = snd_soc_dai_set_sysclk(codec_dai, RT5659_SCLK_S_PLL1, pll_out,
				     SND_SOC_CLOCK_IN);
	if (ret < 0)
		goto err;

	ret = snd_soc_component_update_bits(codec_dai->component, RT5659_ASRC_2,
			RT5659_DA_STO_T_MASK | RT5659_AD_STO1_T_MASK,
			(1 << RT5659_DA_STO_T_SFT) | (1 << RT5659_AD_STO1_T_SFT));
	if (ret < 0)
		goto err;
	ret = snd_soc_component_update_bits(codec_dai->component, RT5659_ASRC_3,
			RT5659_AD_MONO_L_T_MASK | RT5659_AD_MONO_R_T_MASK,
			(1 << RT5659_AD_MONO_L_T_SFT) | (1 << RT5659_AD_MONO_R_T_SFT));
	if (ret < 0)
		goto err;

	return 0;
err:
	dev_err(dev, "hw_params %u Hz failed: %d\n", rate, ret);
	return ret;
}

static int exynos7870_rt5659_startup(struct snd_pcm_substream *substream)
{
	return snd_pcm_hw_constraint_mask64(substream->runtime,
					    SNDRV_PCM_HW_PARAM_FORMAT,
					    SNDRV_PCM_FMTBIT_S16_LE);
}

static const struct snd_soc_ops exynos7870_rt5659_ops = {
	.startup = exynos7870_rt5659_startup,
	.hw_params = exynos7870_rt5659_hw_params,
};

static const struct snd_soc_dapm_widget exynos7870_rt5659_widgets[] = {
	SND_SOC_DAPM_HP("HP", NULL),
	SND_SOC_DAPM_SPK("SPK", NULL),
	SND_SOC_DAPM_SPK("RCV", NULL),
	SND_SOC_DAPM_MIC("Headset Mic", NULL),
	SND_SOC_DAPM_MIC("Main Mic", NULL),
};

static const struct snd_kcontrol_new exynos7870_rt5659_controls[] = {
	SOC_DAPM_PIN_SWITCH("HP"),
	SOC_DAPM_PIN_SWITCH("SPK"),
	SOC_DAPM_PIN_SWITCH("RCV"),
	SOC_DAPM_PIN_SWITCH("Headset Mic"),
	SOC_DAPM_PIN_SWITCH("Main Mic"),
};

static const struct snd_soc_dapm_route exynos7870_rt5659_routes[] = {
	{ "HP", NULL, "HPOL" },
	{ "HP", NULL, "HPOR" },
	{ "RCV", NULL, "MONOOUT" },
	{ "SPK", NULL, "SPOL" },
	{ "SPK", NULL, "SPOR" },
	{ "IN1P", NULL, "Headset Mic" },
	{ "IN1N", NULL, "Headset Mic" },
	{ "IN3P", NULL, "MICBIAS2" },
	{ "IN3P", NULL, "Main Mic" },
	{ "IN3N", NULL, "Main Mic" },
};

static int exynos7870_rt5659_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node, *cpu, *codec;
	struct snd_soc_dai_link_component *platform;
	struct snd_soc_dai_link *link;
	struct snd_soc_card *card;
	int ret;

	card = devm_kzalloc(dev, sizeof(*card), GFP_KERNEL);
	link = devm_kzalloc(dev, sizeof(*link), GFP_KERNEL);
	platform = devm_kzalloc(dev, sizeof(*platform), GFP_KERNEL);
	if (!card || !link || !platform)
		return -ENOMEM;

	card->dev = dev;
	card->owner = THIS_MODULE;
	card->dapm_widgets = exynos7870_rt5659_widgets;
	card->num_dapm_widgets = ARRAY_SIZE(exynos7870_rt5659_widgets);
	card->controls = exynos7870_rt5659_controls;
	card->num_controls = ARRAY_SIZE(exynos7870_rt5659_controls);
	card->dai_link = link;
	card->num_links = 1;

	ret = snd_soc_of_parse_card_name(card, "model");
	if (ret)
		return ret;
	if (!card->name)
		card->name = "Exynos7870-RT5659";

	if (of_property_present(np, "audio-routing")) {
		ret = snd_soc_of_parse_audio_routing(card, "audio-routing");
		if (ret)
			return ret;
	} else {
		card->dapm_routes = exynos7870_rt5659_routes;
		card->num_dapm_routes = ARRAY_SIZE(exynos7870_rt5659_routes);
	}

	cpu = of_get_child_by_name(np, "cpu");
	codec = of_get_child_by_name(np, "codec");
	if (!cpu || !codec) {
		ret = dev_err_probe(dev, -EINVAL, "missing cpu/codec subnode\n");
		goto out_put;
	}

	link->name = "AP0";
	link->stream_name = "Primary";
	link->ops = &exynos7870_rt5659_ops;
	link->dai_fmt = SND_SOC_DAIFMT_I2S | SND_SOC_DAIFMT_NB_NF |
			SND_SOC_DAIFMT_CBC_CFC;
	link->ignore_pmdown_time = 1;

	ret = snd_soc_of_get_dai_link_cpus(dev, cpu, link);
	if (ret) {
		dev_err_probe(dev, ret, "failed to parse cpu dai\n");
		goto out_put;
	}

	ret = snd_soc_of_get_dai_link_codecs(dev, codec, link);
	if (ret) {
		dev_err_probe(dev, ret, "failed to parse codec dais\n");
		goto out_put_cpus;
	}
	if (link->num_codecs != 2) {
		ret = dev_err_probe(dev, -EINVAL,
				    "codec needs <&mixer 0>, <&rt5659 0>\n");
		goto out_put_codecs;
	}

	platform->of_node = link->cpus[0].of_node;
	link->platforms = platform;
	link->num_platforms = 1;

	ret = devm_snd_soc_register_card(dev, card);
	if (ret) {
		dev_err_probe(dev, ret, "failed to register card\n");
		goto out_put_codecs;
	}

	of_node_put(cpu);
	of_node_put(codec);
	return 0;

out_put_codecs:
	snd_soc_of_put_dai_link_codecs(link);
out_put_cpus:
	snd_soc_of_put_dai_link_cpus(link);
out_put:
	of_node_put(cpu);
	of_node_put(codec);
	return ret;
}

static const struct of_device_id exynos7870_rt5659_of_match[] = {
	{ .compatible = "samsung,exynos7870-rt5659" },
	{ }
};
MODULE_DEVICE_TABLE(of, exynos7870_rt5659_of_match);

static struct platform_driver exynos7870_rt5659_driver = {
	.driver = {
		.name = "exynos7870-rt5659",
		.of_match_table = exynos7870_rt5659_of_match,
		.pm = &snd_soc_pm_ops,
	},
	.probe = exynos7870_rt5659_probe,
};
module_platform_driver(exynos7870_rt5659_driver);

MODULE_DESCRIPTION("Exynos7870 RT5659 sound card (SM-T580/T585)");
MODULE_LICENSE("GPL");
