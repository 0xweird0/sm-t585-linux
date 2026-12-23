// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2026 The LineageOS Project
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <media/v4l2-cci.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>

#define REAR_CHIP_ID		CCI_REG16(0x0000)
#define REAR_GAIN_MIN		CCI_REG16(0x0084)
#define REAR_GAIN_MAX		CCI_REG16(0x0086)
#define REAR_STREAM		CCI_REG8(0x0100)
#define REAR_HOLD		CCI_REG8(0x0104)
#define REAR_EXPOSURE		CCI_REG16(0x0202)
#define REAR_GAIN		CCI_REG16(0x0204)
#define REAR_FRAME_LINES	CCI_REG16(0x0340)

#define REAR_ID			0x485b
#define REAR_MCLK_HZ		26000000
#define REAR_LANES		4
#define REAR_LINK_HZ		344500000ULL
#define REAR_PIXEL_RATE		279500000
#define REAR_BUS_FMT		MEDIA_BUS_FMT_SGRBG10_1X10
#define REAR_WIDTH		3280
#define REAR_HEIGHT		2458
#define REAR_LINES_MAX		0xffff
#define REAR_EXPOSURE_GAP	4
#define REAR_EXPOSURE_DEF	1250

static const struct reg_sequence rear_full_regs[] = {
	{ 0x3000, 0x07 }, { 0x3001, 0x05 }, { 0x3002, 0x03 }, { 0x3069, 0x00 },
	{ 0x306a, 0x04 }, { 0x0200, 0x06 }, { 0x0201, 0x44 }, { 0x3005, 0x03 },
	{ 0x3006, 0x03 }, { 0x3009, 0x0d }, { 0x300a, 0x03 }, { 0x300c, 0x65 },
	{ 0x300d, 0x54 }, { 0x3010, 0x00 }, { 0x3012, 0x14 }, { 0x3014, 0x19 },
	{ 0x3017, 0x0f }, { 0x3018, 0x1a }, { 0x3019, 0x6a }, { 0x301a, 0x72 },
	{ 0x306f, 0x00 }, { 0x3070, 0x00 }, { 0x3071, 0x00 }, { 0x3072, 0x00 },
	{ 0x3073, 0x00 }, { 0x3074, 0x00 }, { 0x3075, 0x00 }, { 0x3076, 0x0a },
	{ 0x3077, 0x03 }, { 0x3078, 0x84 }, { 0x3079, 0x00 }, { 0x307a, 0x00 },
	{ 0x307b, 0x00 }, { 0x307c, 0x00 }, { 0x3085, 0x00 }, { 0x3086, 0x72 },
	{ 0x30a6, 0x01 }, { 0x30a7, 0x06 }, { 0x3032, 0x01 }, { 0x3037, 0x02 },
	{ 0x304a, 0x01 }, { 0x3054, 0xf0 }, { 0x3044, 0x10 }, { 0x3045, 0x20 },
	{ 0x3047, 0x04 }, { 0x3048, 0x14 }, { 0x303d, 0x08 }, { 0x304b, 0x44 },
	{ 0x3063, 0x00 }, { 0x302d, 0x7f }, { 0x3039, 0x45 }, { 0x3038, 0x10 },
	{ 0x3097, 0x11 }, { 0x3096, 0x03 }, { 0x3042, 0x01 }, { 0x3053, 0x01 },
	{ 0x303a, 0x0b }, { 0x320b, 0x40 }, { 0x320c, 0x06 }, { 0x320d, 0xc0 },
	{ 0x3202, 0x00 }, { 0x3203, 0x3d }, { 0x3204, 0x00 }, { 0x3205, 0x3d },
	{ 0x3206, 0x00 }, { 0x3207, 0x3d }, { 0x3208, 0x00 }, { 0x3209, 0x3d },
	{ 0x3211, 0x02 }, { 0x3212, 0x21 }, { 0x3213, 0x02 }, { 0x3214, 0x21 },
	{ 0x3215, 0x02 }, { 0x3216, 0x21 }, { 0x3217, 0x02 }, { 0x3218, 0x21 },
	{ 0x3048, 0x14 }, { 0x3244, 0x00 }, { 0x3245, 0x00 }, { 0x3246, 0x00 },
	{ 0x3247, 0x00 }, { 0x323f, 0x01 }, { 0x3240, 0x01 }, { 0x3241, 0x01 },
	{ 0x3242, 0x01 }, { 0x3264, 0x90 }, { 0x3265, 0x90 }, { 0x3266, 0x90 },
	{ 0x3267, 0x90 }, { 0x3269, 0x03 }, { 0x3b29, 0x01 }, { 0x0301, 0x02 },
	{ 0x0303, 0x01 }, { 0x0305, 0x06 }, { 0x0306, 0x00 }, { 0x0307, 0x81 },
	{ 0x0309, 0x02 }, { 0x030b, 0x01 }, { 0x3c59, 0x00 }, { 0x030d, 0x06 },
	{ 0x030e, 0x00 }, { 0x030f, 0x9f }, { 0x3c5a, 0x00 }, { 0x3c50, 0x53 },
	{ 0x3c62, 0x02 }, { 0x3c63, 0xb1 }, { 0x3c64, 0x00 }, { 0x3c65, 0x00 },
	{ 0x3c1e, 0x00 }, { 0x3500, 0x0c }, { 0x0310, 0x01 }, { 0x3c1a, 0xa8 },
	{ 0x0340, 0x09 }, { 0x0341, 0xb2 }, { 0x0342, 0x0e }, { 0x0343, 0xaa },
	{ 0x0344, 0x00 }, { 0x0345, 0x00 }, { 0x0346, 0x00 }, { 0x0347, 0x02 },
	{ 0x0348, 0x0c }, { 0x0349, 0xcf }, { 0x034a, 0x09 }, { 0x034b, 0x9b },
	{ 0x034c, 0x0c }, { 0x034d, 0xd0 }, { 0x034e, 0x09 }, { 0x034f, 0x9a },
	{ 0x0390, 0x00 }, { 0x0391, 0x00 }, { 0x0940, 0x00 }, { 0x0381, 0x01 },
	{ 0x0383, 0x01 }, { 0x0385, 0x01 }, { 0x0387, 0x01 }, { 0x0204, 0x00 },
	{ 0x0205, 0x20 }, { 0x3030, 0x1b }, { 0x0202, 0x04 }, { 0x0203, 0xe2 },
	{ 0x0101, 0x00 },
};

static const struct reg_sequence rear_binned_regs[] = {
	{ 0x3000, 0x07 }, { 0x3001, 0x05 }, { 0x3002, 0x03 }, { 0x3069, 0x00 },
	{ 0x306a, 0x04 }, { 0x0200, 0x06 }, { 0x0201, 0x44 }, { 0x3005, 0x03 },
	{ 0x3006, 0x03 }, { 0x3009, 0x0d }, { 0x300a, 0x03 }, { 0x300c, 0x65 },
	{ 0x300d, 0x54 }, { 0x3010, 0x00 }, { 0x3012, 0x14 }, { 0x3014, 0x19 },
	{ 0x3017, 0x0f }, { 0x3018, 0x1a }, { 0x3019, 0x6a }, { 0x301a, 0x72 },
	{ 0x306f, 0x00 }, { 0x3070, 0x00 }, { 0x3071, 0x00 }, { 0x3072, 0x00 },
	{ 0x3073, 0x00 }, { 0x3074, 0x00 }, { 0x3075, 0x00 }, { 0x3076, 0x0a },
	{ 0x3077, 0x03 }, { 0x3078, 0x84 }, { 0x3079, 0x00 }, { 0x307a, 0x00 },
	{ 0x307b, 0x00 }, { 0x307c, 0x00 }, { 0x3085, 0x00 }, { 0x3086, 0x72 },
	{ 0x30a6, 0x01 }, { 0x30a7, 0x06 }, { 0x3032, 0x01 }, { 0x3037, 0x02 },
	{ 0x304a, 0x01 }, { 0x3054, 0xf0 }, { 0x3044, 0x10 }, { 0x3045, 0x20 },
	{ 0x3047, 0x04 }, { 0x3048, 0x14 }, { 0x303d, 0x08 }, { 0x304b, 0x44 },
	{ 0x3063, 0x00 }, { 0x302d, 0x7f }, { 0x3039, 0x45 }, { 0x3038, 0x10 },
	{ 0x3097, 0x11 }, { 0x3096, 0x03 }, { 0x3042, 0x01 }, { 0x3053, 0x01 },
	{ 0x303a, 0x0b }, { 0x320b, 0x40 }, { 0x320c, 0x06 }, { 0x320d, 0xc0 },
	{ 0x3202, 0x00 }, { 0x3203, 0x3d }, { 0x3204, 0x00 }, { 0x3205, 0x3d },
	{ 0x3206, 0x00 }, { 0x3207, 0x3d }, { 0x3208, 0x00 }, { 0x3209, 0x3d },
	{ 0x3211, 0x02 }, { 0x3212, 0x21 }, { 0x3213, 0x02 }, { 0x3214, 0x21 },
	{ 0x3215, 0x02 }, { 0x3216, 0x21 }, { 0x3217, 0x02 }, { 0x3218, 0x21 },
	{ 0x3048, 0x14 }, { 0x3244, 0x00 }, { 0x3245, 0x00 }, { 0x3246, 0x00 },
	{ 0x3247, 0x00 }, { 0x323f, 0x01 }, { 0x3240, 0x01 }, { 0x3241, 0x01 },
	{ 0x3242, 0x01 }, { 0x3264, 0x90 }, { 0x3265, 0x90 }, { 0x3266, 0x90 },
	{ 0x3267, 0x90 }, { 0x3269, 0x03 }, { 0x3b29, 0x01 }, { 0x0301, 0x02 },
	{ 0x0303, 0x01 }, { 0x0305, 0x06 }, { 0x0306, 0x00 }, { 0x0307, 0x81 },
	{ 0x0309, 0x02 }, { 0x030b, 0x01 }, { 0x3c59, 0x00 }, { 0x030d, 0x06 },
	{ 0x030e, 0x00 }, { 0x030f, 0x9f }, { 0x3c5a, 0x00 }, { 0x3c50, 0x53 },
	{ 0x3c62, 0x02 }, { 0x3c63, 0xb1 }, { 0x3c64, 0x00 }, { 0x3c65, 0x00 },
	{ 0x3c1e, 0x00 }, { 0x3500, 0x0c }, { 0x0310, 0x01 }, { 0x3c1a, 0xa8 },
	{ 0x0340, 0x09 }, { 0x0341, 0xde }, { 0x0342, 0x0e }, { 0x0343, 0x68 },
	{ 0x0344, 0x00 }, { 0x0345, 0x00 }, { 0x0346, 0x00 }, { 0x0347, 0x04 },
	{ 0x0348, 0x0c }, { 0x0349, 0xcd }, { 0x034a, 0x09 }, { 0x034b, 0x9b },
	{ 0x034c, 0x06 }, { 0x034d, 0x68 }, { 0x034e, 0x04 }, { 0x034f, 0xcc },
	{ 0x0390, 0x01 }, { 0x0391, 0x22 }, { 0x0940, 0x00 }, { 0x0381, 0x01 },
	{ 0x0383, 0x03 }, { 0x0385, 0x01 }, { 0x0387, 0x03 }, { 0x0204, 0x00 },
	{ 0x0205, 0x20 }, { 0x3030, 0x1b }, { 0x0202, 0x04 }, { 0x0203, 0xe2 },
	{ 0x0101, 0x00 },
};

struct rear_mode {
	u32 width;
	u32 height;
	u32 line_len;
	u32 lines;
	const struct reg_sequence *regs;
	unsigned int num_regs;
};

static const struct rear_mode rear_modes[] = {
	{ 1640, 1228, 3688, 2526, rear_binned_regs, ARRAY_SIZE(rear_binned_regs) },
	{ 3280, 2458, 3754, 2482, rear_full_regs, ARRAY_SIZE(rear_full_regs) },
};

static const s64 rear_link_freqs[] = { REAR_LINK_HZ };

static const char * const rear_supplies[] = { "avdd", "dvdd", "vddio" };

struct rear_cam {
	struct device *dev;
	struct regmap *regs;
	struct clk *mclk;
	struct gpio_desc *reset;
	struct regulator_bulk_data supplies[ARRAY_SIZE(rear_supplies)];

	struct v4l2_subdev sd;
	struct media_pad pad;
	const struct rear_mode *mode;

	struct v4l2_ctrl_handler ctrls;
	struct v4l2_ctrl *hblank;
	struct v4l2_ctrl *vblank;
	struct v4l2_ctrl *exposure;
};

static struct rear_cam *sd_to_rear(struct v4l2_subdev *sd)
{
	return container_of(sd, struct rear_cam, sd);
}

static int rear_power_on(struct device *dev)
{
	struct rear_cam *cam = sd_to_rear(dev_get_drvdata(dev));
	int ret;

	ret = regulator_bulk_enable(ARRAY_SIZE(cam->supplies), cam->supplies);
	if (ret)
		return ret;
	usleep_range(2000, 2500);

	ret = clk_prepare_enable(cam->mclk);
	if (ret) {
		regulator_bulk_disable(ARRAY_SIZE(cam->supplies), cam->supplies);
		return ret;
	}
	usleep_range(100, 200);

	gpiod_set_value_cansleep(cam->reset, 0);
	usleep_range(1400, 1600);

	return 0;
}

static int rear_power_off(struct device *dev)
{
	struct rear_cam *cam = sd_to_rear(dev_get_drvdata(dev));

	clk_disable_unprepare(cam->mclk);
	gpiod_set_value_cansleep(cam->reset, 1);
	regulator_bulk_disable(ARRAY_SIZE(cam->supplies), cam->supplies);

	return 0;
}

static int rear_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct rear_cam *cam = container_of(ctrl->handler, struct rear_cam, ctrls);
	u32 reg, val = ctrl->val;
	int ret = 0;

	switch (ctrl->id) {
	case V4L2_CID_EXPOSURE:
		reg = REAR_EXPOSURE;
		break;
	case V4L2_CID_ANALOGUE_GAIN:
		reg = REAR_GAIN;
		break;
	case V4L2_CID_VBLANK:
		reg = REAR_FRAME_LINES;
		val += cam->mode->height;
		ret = __v4l2_ctrl_modify_range(cam->exposure, 1,
					       val - REAR_EXPOSURE_GAP, 1,
					       min(REAR_EXPOSURE_DEF,
						   val - REAR_EXPOSURE_GAP));
		if (ret)
			return ret;
		break;
	default:
		return -EINVAL;
	}

	if (!pm_runtime_get_if_in_use(cam->dev))
		return 0;

	cci_write(cam->regs, REAR_HOLD, 1, &ret);
	cci_write(cam->regs, reg, val, &ret);
	cci_write(cam->regs, REAR_HOLD, 0, &ret);
	pm_runtime_put(cam->dev);

	return ret;
}

static const struct v4l2_ctrl_ops rear_ctrl_ops = {
	.s_ctrl = rear_set_ctrl,
};

static int rear_init_ctrls(struct rear_cam *cam, u32 gain_min, u32 gain_max)
{
	struct v4l2_ctrl_handler *hdl = &cam->ctrls;
	const struct rear_mode *mode = cam->mode;
	u32 hblank = mode->line_len - mode->width;
	u32 vblank = mode->lines - mode->height;
	struct v4l2_fwnode_device_properties props;
	struct v4l2_ctrl *link;
	int ret;

	ret = v4l2_fwnode_device_parse(cam->dev, &props);
	if (ret)
		return ret;

	link = v4l2_ctrl_new_int_menu(hdl, NULL, V4L2_CID_LINK_FREQ, 0, 0,
				      rear_link_freqs);
	v4l2_ctrl_new_std(hdl, NULL, V4L2_CID_PIXEL_RATE, REAR_PIXEL_RATE,
			  REAR_PIXEL_RATE, 1, REAR_PIXEL_RATE);
	cam->hblank = v4l2_ctrl_new_std(hdl, NULL, V4L2_CID_HBLANK,
					hblank, hblank, 1, hblank);
	cam->exposure = v4l2_ctrl_new_std(hdl, &rear_ctrl_ops,
					  V4L2_CID_EXPOSURE, 1,
					  mode->lines - REAR_EXPOSURE_GAP, 1,
					  REAR_EXPOSURE_DEF);
	cam->vblank = v4l2_ctrl_new_std(hdl, &rear_ctrl_ops, V4L2_CID_VBLANK,
					vblank, REAR_LINES_MAX - mode->height,
					1, vblank);
	v4l2_ctrl_new_std(hdl, &rear_ctrl_ops, V4L2_CID_ANALOGUE_GAIN,
			  gain_min, gain_max, 1, gain_min);
	v4l2_ctrl_new_fwnode_properties(hdl, NULL, &props);
	if (hdl->error)
		return hdl->error;

	link->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	cam->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	cam->sd.ctrl_handler = hdl;

	return 0;
}

static void rear_fill_fmt(const struct rear_mode *mode,
			  struct v4l2_mbus_framefmt *fmt)
{
	*fmt = (struct v4l2_mbus_framefmt) {
		.width = mode->width,
		.height = mode->height,
		.code = REAR_BUS_FMT,
		.field = V4L2_FIELD_NONE,
		.colorspace = V4L2_COLORSPACE_RAW,
		.ycbcr_enc = V4L2_YCBCR_ENC_601,
		.quantization = V4L2_QUANTIZATION_FULL_RANGE,
		.xfer_func = V4L2_XFER_FUNC_NONE,
	};
}

static int rear_init_state(struct v4l2_subdev *sd,
			   struct v4l2_subdev_state *state)
{
	rear_fill_fmt(&rear_modes[0], v4l2_subdev_state_get_format(state, 0));
	return 0;
}

static int rear_enum_code(struct v4l2_subdev *sd,
			  struct v4l2_subdev_state *state,
			  struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index)
		return -EINVAL;

	code->code = REAR_BUS_FMT;
	return 0;
}

static int rear_enum_size(struct v4l2_subdev *sd,
			  struct v4l2_subdev_state *state,
			  struct v4l2_subdev_frame_size_enum *fse)
{
	if (fse->index >= ARRAY_SIZE(rear_modes) || fse->code != REAR_BUS_FMT)
		return -EINVAL;

	fse->min_width = rear_modes[fse->index].width;
	fse->max_width = fse->min_width;
	fse->min_height = rear_modes[fse->index].height;
	fse->max_height = fse->min_height;
	return 0;
}

static int rear_set_fmt(struct v4l2_subdev *sd,
			struct v4l2_subdev_state *state,
			struct v4l2_subdev_format *fmt)
{
	struct rear_cam *cam = sd_to_rear(sd);
	const struct rear_mode *mode;
	u32 hblank, vblank;
	int ret;

	if (fmt->which == V4L2_SUBDEV_FORMAT_ACTIVE &&
	    v4l2_subdev_is_streaming(sd))
		return -EBUSY;

	mode = v4l2_find_nearest_size(rear_modes, ARRAY_SIZE(rear_modes),
				      width, height,
				      fmt->format.width, fmt->format.height);
	rear_fill_fmt(mode, &fmt->format);
	*v4l2_subdev_state_get_format(state, fmt->pad) = fmt->format;
	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY)
		return 0;

	cam->mode = mode;
	hblank = mode->line_len - mode->width;
	vblank = mode->lines - mode->height;

	ret = __v4l2_ctrl_modify_range(cam->hblank, hblank, hblank, 1, hblank);
	if (ret)
		return ret;
	ret = __v4l2_ctrl_modify_range(cam->vblank, vblank,
				       REAR_LINES_MAX - mode->height, 1, vblank);
	if (ret)
		return ret;

	return __v4l2_ctrl_s_ctrl(cam->vblank, vblank);
}

static int rear_get_selection(struct v4l2_subdev *sd,
			      struct v4l2_subdev_state *state,
			      struct v4l2_subdev_selection *sel)
{
	switch (sel->target) {
	case V4L2_SEL_TGT_NATIVE_SIZE:
	case V4L2_SEL_TGT_CROP:
	case V4L2_SEL_TGT_CROP_DEFAULT:
	case V4L2_SEL_TGT_CROP_BOUNDS:
		sel->r = (struct v4l2_rect) { 0, 0, REAR_WIDTH, REAR_HEIGHT };
		return 0;
	default:
		return -EINVAL;
	}
}

static int rear_enable_streams(struct v4l2_subdev *sd,
			       struct v4l2_subdev_state *state, u32 pad,
			       u64 streams)
{
	struct rear_cam *cam = sd_to_rear(sd);
	int ret;

	ret = pm_runtime_resume_and_get(cam->dev);
	if (ret)
		return ret;

	ret = regmap_multi_reg_write(cam->regs, cam->mode->regs,
				     cam->mode->num_regs);
	if (!ret)
		ret = __v4l2_ctrl_handler_setup(&cam->ctrls);
	cci_write(cam->regs, REAR_STREAM, 1, &ret);
	if (ret) {
		dev_err(cam->dev, "stream did not start: %d\n", ret);
		pm_runtime_put(cam->dev);
	}

	return ret;
}

static int rear_disable_streams(struct v4l2_subdev *sd,
				struct v4l2_subdev_state *state, u32 pad,
				u64 streams)
{
	struct rear_cam *cam = sd_to_rear(sd);
	int ret;

	ret = cci_write(cam->regs, REAR_STREAM, 0, NULL);
	pm_runtime_put(cam->dev);

	return ret;
}

static const struct v4l2_subdev_video_ops rear_video_ops = {
	.s_stream = v4l2_subdev_s_stream_helper,
};

static const struct v4l2_subdev_pad_ops rear_pad_ops = {
	.enum_mbus_code = rear_enum_code,
	.enum_frame_size = rear_enum_size,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = rear_set_fmt,
	.get_selection = rear_get_selection,
	.enable_streams = rear_enable_streams,
	.disable_streams = rear_disable_streams,
};

static const struct v4l2_subdev_ops rear_subdev_ops = {
	.video = &rear_video_ops,
	.pad = &rear_pad_ops,
};

static const struct v4l2_subdev_internal_ops rear_internal_ops = {
	.init_state = rear_init_state,
};

static int rear_check_wiring(struct device *dev)
{
	struct v4l2_fwnode_endpoint ep = { .bus_type = V4L2_MBUS_CSI2_DPHY };
	struct fwnode_handle *node;
	unsigned long found;
	int ret;

	node = fwnode_graph_get_next_endpoint(dev_fwnode(dev), NULL);
	if (!node)
		return dev_err_probe(dev, -EINVAL, "no endpoint in the DT\n");

	ret = v4l2_fwnode_endpoint_alloc_parse(node, &ep);
	fwnode_handle_put(node);
	if (ret)
		return ret;

	if (ep.bus.mipi_csi2.num_data_lanes != REAR_LANES)
		ret = dev_err_probe(dev, -EINVAL, "needs %d lanes\n", REAR_LANES);
	else
		ret = v4l2_link_freq_to_bitmap(dev, ep.link_frequencies,
					       ep.nr_of_link_frequencies,
					       rear_link_freqs,
					       ARRAY_SIZE(rear_link_freqs),
					       &found);
	v4l2_fwnode_endpoint_free(&ep);

	return ret;
}

static int rear_get_resources(struct rear_cam *cam, struct i2c_client *client)
{
	struct device *dev = cam->dev;
	unsigned int i;
	int ret;

	cam->regs = devm_cci_regmap_init_i2c(client, 16);
	if (IS_ERR(cam->regs))
		return PTR_ERR(cam->regs);

	cam->mclk = devm_v4l2_sensor_clk_get(dev, NULL);
	if (IS_ERR(cam->mclk))
		return dev_err_probe(dev, PTR_ERR(cam->mclk), "no clock\n");
	if (clk_get_rate(cam->mclk) != REAR_MCLK_HZ)
		return dev_err_probe(dev, -EINVAL, "clock runs at %lu Hz\n",
				     clk_get_rate(cam->mclk));

	for (i = 0; i < ARRAY_SIZE(rear_supplies); i++)
		cam->supplies[i].supply = rear_supplies[i];
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(cam->supplies),
				      cam->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "no supplies\n");

	cam->reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(cam->reset))
		return dev_err_probe(dev, PTR_ERR(cam->reset), "no reset pin\n");

	return 0;
}

static int rear_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	u64 id = 0, gain_min = 0, gain_max = 0;
	struct rear_cam *cam;
	int ret;

	cam = devm_kzalloc(dev, sizeof(*cam), GFP_KERNEL);
	if (!cam)
		return -ENOMEM;
	cam->dev = dev;
	cam->mode = &rear_modes[0];

	ret = rear_check_wiring(dev);
	if (ret)
		return ret;
	ret = rear_get_resources(cam, client);
	if (ret)
		return ret;

	v4l2_i2c_subdev_init(&cam->sd, client, &rear_subdev_ops);
	cam->sd.internal_ops = &rear_internal_ops;

	ret = rear_power_on(dev);
	if (ret)
		return dev_err_probe(dev, ret, "no power\n");

	cci_read(cam->regs, REAR_CHIP_ID, &id, &ret);
	cci_read(cam->regs, REAR_GAIN_MIN, &gain_min, &ret);
	cci_read(cam->regs, REAR_GAIN_MAX, &gain_max, &ret);
	if (ret) {
		dev_err_probe(dev, ret, "sensor does not answer\n");
		goto err_power;
	}
	if (id != REAR_ID) {
		ret = dev_err_probe(dev, -ENODEV, "wrong chip id %#llx\n", id);
		goto err_power;
	}
	if (!gain_min || gain_max <= gain_min) {
		gain_min = 32;
		gain_max = 512;
	}

	v4l2_ctrl_handler_init(&cam->ctrls, 8);
	ret = rear_init_ctrls(cam, gain_min, gain_max);
	if (ret)
		goto err_ctrls;

	cam->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	cam->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;
	cam->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&cam->sd.entity, 1, &cam->pad);
	if (ret)
		goto err_ctrls;

	cam->sd.state_lock = cam->ctrls.lock;
	ret = v4l2_subdev_init_finalize(&cam->sd);
	if (ret)
		goto err_entity;

	pm_runtime_set_active(dev);
	pm_runtime_enable(dev);

	ret = v4l2_async_register_subdev_sensor(&cam->sd);
	if (ret)
		goto err_pm;

	pm_runtime_idle(dev);
	dev_info(dev, "S5K4H5YC rear camera found\n");

	return 0;

err_pm:
	pm_runtime_disable(dev);
	pm_runtime_set_suspended(dev);
	v4l2_subdev_cleanup(&cam->sd);
err_entity:
	media_entity_cleanup(&cam->sd.entity);
err_ctrls:
	v4l2_ctrl_handler_free(&cam->ctrls);
err_power:
	rear_power_off(dev);
	return ret;
}

static void rear_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct rear_cam *cam = sd_to_rear(sd);

	v4l2_async_unregister_subdev(sd);
	v4l2_subdev_cleanup(sd);
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(&cam->ctrls);

	pm_runtime_disable(cam->dev);
	if (!pm_runtime_status_suspended(cam->dev)) {
		rear_power_off(cam->dev);
		pm_runtime_set_suspended(cam->dev);
	}
}

static DEFINE_RUNTIME_DEV_PM_OPS(rear_pm_ops, rear_power_off, rear_power_on, NULL);

static const struct of_device_id rear_of_match[] = {
	{ .compatible = "samsung,s5k4h5yc" },
	{ }
};
MODULE_DEVICE_TABLE(of, rear_of_match);

static struct i2c_driver rear_driver = {
	.driver = {
		.name = "s5k4h5yc",
		.of_match_table = rear_of_match,
		.pm = pm_ptr(&rear_pm_ops),
	},
	.probe = rear_probe,
	.remove = rear_remove,
};
module_i2c_driver(rear_driver);

MODULE_DESCRIPTION("Samsung S5K4H5YC rear camera");
MODULE_LICENSE("GPL");
