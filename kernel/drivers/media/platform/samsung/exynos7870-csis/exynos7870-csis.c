// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2026 The LineageOS Project
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */

#include <linux/bitfield.h>
#include <linux/clk.h>
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/phy/phy.h>
#include <linux/platform_device.h>
#include <linux/prefetch.h>
#include <linux/pm_runtime.h>
#include <linux/workqueue.h>
#include <media/media-device.h>
#include <media/v4l2-async.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-dev.h>
#include <media/v4l2-device.h>
#include <media/v4l2-event.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-ioctl.h>
#include <media/v4l2-mc.h>
#include <media/videobuf2-dma-contig.h>

#define CSIS_NAME		"exynos7870-csis"
#define CSIS_PORTS		2

#define CSIS_CTRL		0x0004
#define  CTRL_UPDATE_SHADOW	GENMASK(19, 16)
#define  CTRL_DESKEW		BIT(12)
#define  CTRL_INTERLEAVE	GENMASK(11, 10)
#define  CTRL_LANES		GENMASK(9, 8)
#define  CTRL_RESET		BIT(1)
#define  CTRL_ENABLE		BIT(0)
#define CSIS_IRQ_MASK0		0x0010
#define CSIS_IRQ_SRC0		0x0014
#define  IRQ0_FRAME_START	BIT(24)
#define  IRQ0_ERRORS		GENMASK(19, 0)
#define  IRQ0_WANTED		0x011fffff
#define CSIS_IRQ_MASK1		0x0018
#define CSIS_IRQ_SRC1		0x001c
#define  IRQ1_DMA_ERROR		BIT(12)
#define  IRQ1_DMA_END		BIT(8)
#define  IRQ1_DMA_START		BIT(4)
#define  IRQ1_WANTED		0x00003ff0
#define CSIS_PHY_CTRL		0x0024
#define  PHY_SETTLE		GENMASK(31, 24)
#define  PHY_DATA_LANES		GENMASK(4, 1)
#define  PHY_CLK_LANE		BIT(0)
#define CSIS_FORMAT		0x0040
#define  FORMAT_DOUBLE		BIT(12)
#define  FORMAT_PARALLEL	BIT(11)
#define  FORMAT_TYPE		GENMASK(7, 2)
#define  FORMAT_CHANNEL		GENMASK(1, 0)
#define CSIS_SIZE		0x0044
#define CSIS_DMA_CTRL		0x1000
#define  DMA_FRAME_PTR		GENMASK(4, 2)
#define  DMA_SET_PTR		BIT(1)
#define  DMA_OFF		BIT(0)
#define CSIS_DMA_FMT		0x1004
#define  DMA_FMT_1D		BIT(15)
#define  DMA_FMT_PACK12		BIT(14)
#define  DMA_FMT_SWAP		BIT(12)
#define CSIS_DMA_ADDR(n)	(0x1010 + 4 * (n))
#define CSIS_DMA_ADDRS		8
#define CSIS_DMA_ERR		0x1404

#define CSI2_TYPE_RAW10		0x2b
#define PHY_SETTLE_COUNT	15

#define CSIS_MIN		16
#define CSIS_MAX		8192

struct csis_fmt {
	u32 pixfmt;
	u32 bus;
	u8 red, green1, green2, blue;
};

static const struct csis_fmt csis_fmts[] = {
	{ V4L2_PIX_FMT_SGRBG10, MEDIA_BUS_FMT_SGRBG10_1X10, 1, 0, 3, 2 },
	{ V4L2_PIX_FMT_SBGGR10, MEDIA_BUS_FMT_SBGGR10_1X10, 3, 1, 2, 0 },
	{ V4L2_PIX_FMT_SGBRG10, MEDIA_BUS_FMT_SGBRG10_1X10, 2, 0, 3, 1 },
	{ V4L2_PIX_FMT_SRGGB10, MEDIA_BUS_FMT_SRGGB10_1X10, 0, 1, 2, 3 },
};

struct csis_size {
	u32 width, height;
};

#define CSIS_MAX_SIZES		4
#define CSIS_RAW_BUFS		4
#define CSIS_PARTS		8
#define CSIS_AHEAD		8
#define RAW_MAX			1023
#define RAW_BLACK		64
#define AUTO_TARGET		130
#define AUTO_FRAMES		4
#define WB_ONE			256

#define FOCUS_FIRST		200
#define FOCUS_STEP		70
#define FOCUS_ROUGH		9
#define FOCUS_STEPS		(FOCUS_ROUGH + 2)
#define FOCUS_DEFAULT		380
#define FOCUS_WAIT		3

struct csis_slot {
	struct list_head list;
	dma_addr_t addr;
	u64 time;
	u32 frame;
};

struct csis_buf {
	struct vb2_v4l2_buffer vb;
	struct csis_slot slot;
};

struct csis_raw {
	struct csis_slot slot;
	struct sg_table *sgt;
	void *mem;
};

struct csis_part {
	struct csis_port *port;
	struct work_struct work;
	u32 first, end;
};

struct csis_focus {
	struct v4l2_subdev *lens;
	struct v4l2_ctrl *pos;
	bool searching;
	u32 step, wait;
	u32 best, best_pos, worst;
	u32 kept;
	u32 changed;
};

struct csis_port {
	struct csis *csis;
	unsigned int id;
	bool used;
	void __iomem *regs;
	int irq;
	struct phy *phy;
	unsigned int lanes;

	struct v4l2_subdev *sensor;
	u32 sensor_pad;
	const struct csis_fmt *fmt;
	struct csis_size sizes[CSIS_MAX_SIZES];
	int num_sizes;

	struct video_device vdev;
	struct media_pad pad;
	struct media_pipeline pipe;
	struct mutex lock;
	struct vb2_queue queue;
	struct v4l2_pix_format pix;
	u32 raw_width, raw_height;
	u32 mounted;
	u32 turned;

	bool convert;
	struct csis_raw raw[CSIS_RAW_BUFS];
	size_t raw_size;
	struct work_struct work;
	struct csis_part parts[CSIS_PARTS];
	const u16 *from;
	u8 *to;
	dma_addr_t to_addr;
	struct csis_focus focus;
	u8 curve[3][RAW_MAX + 1];
	u32 wb_red, wb_blue;
	u32 auto_wait;

	spinlock_t irq_lock;
	struct list_head waiting;
	struct csis_slot *armed;
	struct csis_slot *filling;
	struct csis_slot *ready;
	struct list_head out;
	bool running;
	u32 frames;
	u32 errors;
};

struct csis {
	struct device *dev;
	struct clk_bulk_data clks[2];
	struct media_device mdev;
	struct v4l2_device v4l2_dev;
	struct v4l2_async_notifier notifier;
	struct workqueue_struct *wq;
	struct csis_port ports[CSIS_PORTS];
};

struct csis_link {
	struct v4l2_async_connection asc;
	struct csis_port *port;
};

static void csis_rmw(struct csis_port *port, u32 reg, u32 mask, u32 val)
{
	writel((readl(port->regs + reg) & ~mask) | val, port->regs + reg);
}

static void csis_arm_next(struct csis_port *port)
{
	struct csis_slot *slot;
	int i;

	lockdep_assert_held(&port->irq_lock);

	slot = list_first_entry_or_null(&port->waiting, struct csis_slot, list);
	port->armed = slot;
	if (!slot) {
		csis_rmw(port, CSIS_DMA_CTRL, DMA_SET_PTR | DMA_OFF, DMA_OFF);
		return;
	}
	list_del(&slot->list);

	for (i = 0; i < CSIS_DMA_ADDRS; i++)
		writel(slot->addr, port->regs + CSIS_DMA_ADDR(i));
	csis_rmw(port, CSIS_DMA_CTRL,
		 DMA_OFF | FIELD_PREP(DMA_FRAME_PTR, 1) | DMA_SET_PTR,
		 DMA_SET_PTR);
}

static void csis_add_slot(struct csis_port *port, struct csis_slot *slot)
{
	lockdep_assert_held(&port->irq_lock);

	list_add_tail(&slot->list, &port->waiting);
	if (port->running && !port->armed)
		csis_arm_next(port);
}

static void csis_buf_done(struct csis_buf *buf, u64 time, u32 frame,
			  enum vb2_buffer_state state)
{
	buf->vb.vb2_buf.timestamp = time;
	buf->vb.sequence = frame;
	buf->vb.field = V4L2_FIELD_NONE;
	vb2_buffer_done(&buf->vb.vb2_buf, state);
}

static void csis_finish(struct csis_port *port, enum vb2_buffer_state state)
{
	struct csis_slot *slot = port->filling;

	if (!slot)
		return;

	port->filling = NULL;
	slot->time = ktime_get_ns();
	slot->frame = port->frames - 1;

	if (!port->convert) {
		csis_buf_done(container_of(slot, struct csis_buf, slot),
			      slot->time, slot->frame, state);
		return;
	}

	if (state != VB2_BUF_STATE_DONE) {
		csis_add_slot(port, slot);
		return;
	}

	if (port->ready)
		csis_add_slot(port, port->ready);
	port->ready = slot;
	queue_work(port->csis->wq, &port->work);
}

static irqreturn_t csis_irq(int irq, void *data)
{
	struct csis_port *port = data;
	u32 src0 = readl(port->regs + CSIS_IRQ_SRC0);
	u32 src1 = readl(port->regs + CSIS_IRQ_SRC1);

	if (!src0 && !src1)
		return IRQ_NONE;

	writel(src0, port->regs + CSIS_IRQ_SRC0);
	writel(src1, port->regs + CSIS_IRQ_SRC1);

	spin_lock(&port->irq_lock);

	if ((src0 & IRQ0_ERRORS) || (src1 & IRQ1_DMA_ERROR)) {
		port->errors++;
		dev_err_ratelimited(port->csis->dev,
				    "port %u error: %#x %#x, dma %#x\n",
				    port->id, src0, src1,
				    readl(port->regs + CSIS_DMA_ERR));
	}

	if (src0 & IRQ0_FRAME_START) {
		struct v4l2_event ev = { .type = V4L2_EVENT_FRAME_SYNC };

		ev.u.frame_sync.frame_sequence = port->frames++;
		v4l2_event_queue(&port->vdev, &ev);
	}

	if (src1 & IRQ1_DMA_END)
		csis_finish(port, VB2_BUF_STATE_DONE);

	if ((src1 & IRQ1_DMA_START) && port->running) {
		csis_finish(port, VB2_BUF_STATE_ERROR);
		port->filling = port->armed;
		csis_arm_next(port);
	}

	spin_unlock(&port->irq_lock);

	return IRQ_HANDLED;
}

static int turn[CSIS_PORTS] = { -1, -1 };
module_param_array(turn, int, NULL, 0644);
MODULE_PARM_DESC(turn, "Turn the picture clockwise by 0, 90, 180 or 270 (-1: as built in)");

static u32 csis_turn(struct csis_port *port)
{
	int want = READ_ONCE(turn[port->id]);

	return want < 0 ? port->mounted : want / 90 % 4 * 90;
}

static const u8 csis_gamma[] = {
	0, 53, 72, 87, 99, 110, 119, 128, 136, 143, 150, 157, 163, 169, 175, 181,
	186, 191, 196, 201, 206, 211, 215, 219, 224, 228, 232, 236, 240, 244, 248, 251, 255,
};

static void csis_make_curve(u8 *curve, u32 gain)
{
	u32 i, v, k;

	for (i = 0; i <= RAW_MAX; i++) {
		v = i > RAW_BLACK ? i - RAW_BLACK : 0;
		v = min_t(u32, v * gain / WB_ONE * 1024 / (RAW_MAX - RAW_BLACK),
			  1023);
		k = v / 32;
		curve[i] = csis_gamma[k] +
			   (csis_gamma[k + 1] - csis_gamma[k]) * (v % 32) / 32;
	}
}

static void csis_make_curves(struct csis_port *port)
{
	csis_make_curve(port->curve[0], port->wb_red);
	csis_make_curve(port->curve[1], WB_ONE);
	csis_make_curve(port->curve[2], port->wb_blue);
}

/*
 * The pictures are in cached memory, so that programs read them fast. The GPU
 * and the video chip read past the cache: write the finished rows back.
 */
static void csis_write_back(struct csis_port *port, u32 first, u32 end)
{
	dma_addr_t at = port->to_addr + first * port->pix.bytesperline;
	dma_addr_t stop = port->to_addr + end * port->pix.bytesperline;

	for (at = ALIGN_DOWN(at, PAGE_SIZE); at < stop; at += PAGE_SIZE)
		dma_sync_single_for_device(port->csis->dev, at, PAGE_SIZE,
					   DMA_TO_DEVICE);
}

#define CSIS_STRIP		32

static void csis_convert_part(struct work_struct *work)
{
	struct csis_part *part = container_of(work, struct csis_part, work);
	struct csis_port *port = part->port;
	const u8 *red = port->curve[0], *green = port->curve[1];
	const u8 *blue = port->curve[2];
	const struct csis_fmt *fmt = port->fmt;
	bool nv12 = port->pix.pixelformat == V4L2_PIX_FMT_NV12;
	int line = port->raw_width, right = port->pix.width - 1;
	int down = port->pix.height - 1, begin, dx, dy, x, y, strip, end;

	switch (port->turned) {
	case 90:
		begin = 2 * right * line;
		dx = -2 * line;
		dy = 2;
		break;
	case 180:
		begin = 2 * down * line + 2 * right;
		dx = -2;
		dy = -2 * line;
		break;
	case 270:
		begin = 2 * down;
		dx = 2 * line;
		dy = -2;
		break;
	default:
		begin = 0;
		dx = 2;
		dy = 2 * line;
	}

	for (strip = 0; strip <= right; strip = end) {
		end = port->turned % 180 ? min(strip + CSIS_STRIP, right + 1) :
		      right + 1;

		for (y = part->first; y < part->end; y++) {
			const u16 *in = port->from + begin + y * dy + strip * dx;
			const u16 *r = in + fmt->red / 2 * line + fmt->red % 2;
			const u16 *g = in + fmt->green1 / 2 * line + fmt->green1 % 2;
			const u16 *h = in + fmt->green2 / 2 * line + fmt->green2 % 2;
			const u16 *b = in + fmt->blue / 2 * line + fmt->blue % 2;
			u8 *o = port->to + y * port->pix.bytesperline +
				(nv12 ? strip : strip * 2);
			u8 *c = y % 2 ? NULL : port->to + (port->pix.height + y / 2) *
				port->pix.bytesperline + strip;
			int i = 0;

			/* Turned pictures jump from line to line: load early */
			if (port->turned % 180 && y % CSIS_AHEAD == 0) {
				for (x = strip; x < end; x++) {
					const u16 *next = in + (x - strip) * dx +
							  CSIS_AHEAD * dy;

					prefetch(next);
					prefetch(next + line);
				}
			}
			for (x = strip; x < end; x += 2, i += 2 * dx) {
				int j = i + dx;
				int r0 = red[r[i] & RAW_MAX], r1 = red[r[j] & RAW_MAX];
				int b0 = blue[b[i] & RAW_MAX], b1 = blue[b[j] & RAW_MAX];
				int g0 = green[((g[i] + h[i]) / 2) & RAW_MAX];
				int g1 = green[((g[j] + h[j]) / 2) & RAW_MAX];
				int y0 = (47 * r0 + 157 * g0 + 16 * b0 + 4224) >> 8;
				int y1 = (47 * r1 + 157 * g1 + 16 * b1 + 4224) >> 8;
				int rs, gs, bs, u, v;

				if (nv12) {
					*o++ = y0;
					*o++ = y1;
					if (!c)
						continue;
				}
				rs = r0 + r1;
				gs = g0 + g1;
				bs = b0 + b1;
				u = ((-36 * rs - 121 * gs + 157 * bs) >> 9) + 128;
				v = ((157 * rs - 143 * gs - 14 * bs) >> 9) + 128;

				u = clamp(u, 16, 240);
				v = clamp(v, 16, 240);
				if (nv12) {
					*c++ = u;
					*c++ = v;
				} else {
					*(u32 *)o = y0 | u << 8 | y1 << 16 |
						    (u32)v << 24;
					o += 4;
				}
			}
		}
	}

	csis_write_back(port, part->first, part->end);
	if (nv12)
		csis_write_back(port, port->pix.height + part->first / 2,
				port->pix.height + part->end / 2);
}

static void csis_convert(struct csis_port *port, const u16 *raw, u8 *out,
			 dma_addr_t addr)
{
	int i;

	port->from = raw;
	port->to = out;
	port->to_addr = addr;
	for (i = 0; i < CSIS_PARTS; i++) {
		port->parts[i].first = port->pix.height * i / CSIS_PARTS & ~1;
		port->parts[i].end = port->pix.height * (i + 1) / CSIS_PARTS & ~1;
	}

	for (i = 1; i < CSIS_PARTS; i++)
		queue_work(port->csis->wq, &port->parts[i].work);
	csis_convert_part(&port->parts[0].work);
	for (i = 1; i < CSIS_PARTS; i++)
		flush_work(&port->parts[i].work);
}

static void csis_auto_light(struct csis_port *port, u32 have)
{
	struct v4l2_ctrl_handler *hdl = port->sensor->ctrl_handler;
	struct v4l2_ctrl *exp = v4l2_ctrl_find(hdl, V4L2_CID_EXPOSURE);
	struct v4l2_ctrl *gain = v4l2_ctrl_find(hdl, V4L2_CID_ANALOGUE_GAIN);
	struct v4l2_ctrl *rate = v4l2_ctrl_find(hdl, V4L2_CID_PIXEL_RATE);
	struct v4l2_ctrl *hblank = v4l2_ctrl_find(hdl, V4L2_CID_HBLANK);
	u32 lines, lamp = 0;
	s32 new_gain;
	u64 light;

	if (!exp || !gain || abs((int)have - AUTO_TARGET) < AUTO_TARGET / 8)
		return;

	have = clamp(have, AUTO_TARGET / 4, AUTO_TARGET * 4);
	light = (u64)v4l2_ctrl_g_ctrl(exp) * v4l2_ctrl_g_ctrl(gain) *
		AUTO_TARGET;
	light = div_u64(light, have);

	if (rate && hblank)
		lamp = div_u64(v4l2_ctrl_g_ctrl_int64(rate),
			       100 * (port->raw_width + v4l2_ctrl_g_ctrl(hblank)));

	lines = clamp_t(u64, div_u64(light, gain->minimum), exp->minimum,
			exp->maximum);
	if (lamp && lines > lamp)
		lines -= lines % lamp;
	new_gain = clamp_t(u64, div_u64(light, lines), gain->minimum,
			   gain->maximum);

	v4l2_ctrl_s_ctrl(exp, lines);
	v4l2_ctrl_s_ctrl(gain, new_gain);
}

static void csis_auto(struct csis_port *port, const u16 *raw)
{
	const struct csis_fmt *fmt = port->fmt;
	u32 red = 0, green = 0, blue = 0, wb_red, wb_blue;
	u32 x, y, n = 0;

	if (port->auto_wait) {
		port->auto_wait--;
		return;
	}
	port->auto_wait = AUTO_FRAMES;

	for (y = 0; y + 1 < port->raw_height; y += 16) {
		const u16 *a[2] = { raw + y * port->raw_width,
				    raw + (y + 1) * port->raw_width };

		for (x = 0; x + 1 < port->raw_width; x += 16, n++) {
			red += a[fmt->red / 2][x + fmt->red % 2] & RAW_MAX;
			green += a[fmt->green1 / 2][x + fmt->green1 % 2] & RAW_MAX;
			blue += a[fmt->blue / 2][x + fmt->blue % 2] & RAW_MAX;
		}
	}
	red = max_t(int, red / n - RAW_BLACK, 1);
	green = max_t(int, green / n - RAW_BLACK, 1);
	blue = max_t(int, blue / n - RAW_BLACK, 1);

	if (!port->focus.searching)
		csis_auto_light(port, green);

	if (green < 8)
		return;
	wb_red = clamp(green * WB_ONE / red, WB_ONE, 4 * WB_ONE);
	wb_blue = clamp(green * WB_ONE / blue, WB_ONE, 4 * WB_ONE);
	port->wb_red = (3 * port->wb_red + wb_red) / 4;
	port->wb_blue = (3 * port->wb_blue + wb_blue) / 4;
	csis_make_curves(port);
}

static u32 csis_sharpness(struct csis_port *port, const u16 *raw)
{
	u32 near = port->raw_width > 2000 ? 4 : 2;
	u32 x, y, n = 0, sum = 0;
	u64 diff = 0;

	for (y = port->raw_height / 3 & ~1; y < port->raw_height * 2 / 3; y += 8) {
		const u16 *a = raw + y * port->raw_width + port->fmt->green1 % 2 +
			       port->fmt->green1 / 2 * port->raw_width;

		for (x = port->raw_width / 3 & ~1; x < port->raw_width * 2 / 3;
		     x += 4, n++) {
			int v = a[x] & RAW_MAX, d = v - (a[x + near] & RAW_MAX);

			sum += v;
			diff += d * d;
		}
	}
	sum = max_t(int, sum / n - RAW_BLACK, 4);

	return min_t(u64, div_u64(div_u64(diff * 65536, n), sum * sum), U32_MAX);
}

static void csis_lens_to(struct csis_port *port, u32 pos)
{
	port->focus.wait = FOCUS_WAIT;
	v4l2_ctrl_s_ctrl(port->focus.pos, pos);
}

static void csis_focus_search(struct csis_port *port)
{
	struct csis_focus *f = &port->focus;

	f->searching = true;
	f->step = 0;
	f->best = 0;
	f->worst = U32_MAX;
	csis_lens_to(port, FOCUS_FIRST);
}

static void csis_focus(struct csis_port *port, const u16 *raw)
{
	struct csis_focus *f = &port->focus;
	u32 now, pos;

	if (!f->lens)
		return;
	if (f->wait) {
		f->wait--;
		return;
	}
	now = csis_sharpness(port, raw);

	if (f->searching) {
		if (now > f->best) {
			f->best = now;
			f->best_pos = v4l2_ctrl_g_ctrl(f->pos);
		}
		f->worst = min(f->worst, now);
		f->step++;

		if (f->step < FOCUS_ROUGH) {
			pos = FOCUS_FIRST + f->step * FOCUS_STEP;
		} else if (f->step == FOCUS_ROUGH) {
			f->kept = f->best_pos;
			pos = f->kept - FOCUS_STEP / 2;
		} else if (f->step < FOCUS_STEPS) {
			pos = f->kept + FOCUS_STEP / 2;
		} else {
			pos = f->best > f->worst + f->worst / 8 ?
			      f->best_pos : FOCUS_DEFAULT;
			dev_dbg(port->csis->dev, "focus %u, sharpness %u..%u\n",
				pos, f->worst, f->best);
			f->searching = false;
			f->kept = 0;
		}
		csis_lens_to(port, pos);
		return;
	}

	if (!f->kept) {
		f->kept = max(now, 1U);
		f->changed = 0;
	}

	f->wait = 5;
	if (now < f->kept / 2 || now / 3 > f->kept)
		f->changed++;
	else
		f->changed = 0;
	if (f->changed >= 5)
		csis_focus_search(port);
}

static void csis_focus_start(struct csis_port *port)
{
	struct csis_focus *f = &port->focus;
	struct v4l2_subdev *sd;

	memset(f, 0, sizeof(*f));
	if (!device_property_present(port->sensor->dev, "lens-focus"))
		return;

	v4l2_device_for_each_subdev(sd, &port->csis->v4l2_dev) {
		if (sd->entity.function != MEDIA_ENT_F_LENS || !sd->ctrl_handler)
			continue;
		f->pos = v4l2_ctrl_find(sd->ctrl_handler, V4L2_CID_FOCUS_ABSOLUTE);
		if (!f->pos || pm_runtime_resume_and_get(sd->dev))
			return;
		f->lens = sd;
		break;
	}
	if (!f->lens)
		return;

	v4l2_ctrl_s_ctrl(f->pos, FOCUS_DEFAULT);
	f->wait = 20;
	f->kept = U32_MAX;
	f->changed = 4;
}

static void csis_focus_stop(struct csis_port *port)
{
	if (port->focus.lens)
		pm_runtime_put_sync(port->focus.lens->dev);
	port->focus.lens = NULL;
	port->focus.searching = false;
}

static void csis_work(struct work_struct *work)
{
	struct csis_port *port = container_of(work, struct csis_port, work);
	struct device *dev = port->csis->dev;
	struct csis_slot *slot;
	struct csis_buf *buf;
	struct csis_raw *raw;
	void *out;

	scoped_guard(spinlock_irq, &port->irq_lock) {
		slot = port->ready;
		port->ready = NULL;
		if (!slot)
			return;
		buf = list_first_entry_or_null(&port->out, struct csis_buf,
					       slot.list);
		if (buf)
			list_del(&buf->slot.list);
	}

	raw = container_of(slot, struct csis_raw, slot);
	dma_sync_sgtable_for_cpu(dev, raw->sgt, DMA_FROM_DEVICE);
	if (buf) {
		out = vb2_plane_vaddr(&buf->vb.vb2_buf, 0);
		if (out)
			csis_convert(port, raw->mem, out,
				     vb2_dma_contig_plane_dma_addr(&buf->vb.vb2_buf, 0));
		csis_buf_done(buf, slot->time, slot->frame,
			      out ? VB2_BUF_STATE_DONE : VB2_BUF_STATE_ERROR);
	}
	csis_auto(port, raw->mem);
	csis_focus(port, raw->mem);
	dma_sync_sgtable_for_device(dev, raw->sgt, DMA_FROM_DEVICE);

	scoped_guard(spinlock_irq, &port->irq_lock)
		csis_add_slot(port, slot);
}

static void csis_free_raw(struct csis_port *port)
{
	struct device *dev = port->csis->dev;
	int i;

	for (i = 0; i < CSIS_RAW_BUFS; i++) {
		struct csis_raw *raw = &port->raw[i];

		if (raw->mem)
			dma_vunmap_noncontiguous(dev, raw->mem);
		if (raw->sgt)
			dma_free_noncontiguous(dev, port->raw_size, raw->sgt,
					       DMA_FROM_DEVICE);
		raw->mem = NULL;
		raw->sgt = NULL;
	}
}

static int csis_alloc_raw(struct csis_port *port)
{
	struct device *dev = port->csis->dev;
	int i;

	port->raw_size = PAGE_ALIGN(port->raw_width * port->raw_height * 2);
	for (i = 0; i < CSIS_RAW_BUFS; i++) {
		struct csis_raw *raw = &port->raw[i];

		raw->sgt = dma_alloc_noncontiguous(dev, port->raw_size,
						   DMA_FROM_DEVICE, GFP_KERNEL, 0);
		if (raw->sgt)
			raw->mem = dma_vmap_noncontiguous(dev, port->raw_size,
							  raw->sgt);
		if (!raw->mem) {
			csis_free_raw(port);
			return -ENOMEM;
		}
		raw->slot.addr = sg_dma_address(raw->sgt->sgl);
	}

	return 0;
}

static int csis_reset(struct csis_port *port)
{
	u32 val;

	csis_rmw(port, CSIS_CTRL, CTRL_RESET, CTRL_RESET);
	return readl_poll_timeout(port->regs + CSIS_CTRL, val,
				  !(val & CTRL_RESET), 10, 1000);
}

static int csis_hw_start(struct csis_port *port)
{
	int ret;

	ret = csis_reset(port);
	if (ret) {
		dev_err(port->csis->dev, "port %u does not reset\n", port->id);
		return ret;
	}

	csis_rmw(port, CSIS_DMA_CTRL, DMA_SET_PTR | DMA_OFF, DMA_OFF);
	csis_rmw(port, CSIS_PHY_CTRL, PHY_SETTLE | PHY_DATA_LANES,
		 FIELD_PREP(PHY_SETTLE, PHY_SETTLE_COUNT) |
		 FIELD_PREP(PHY_DATA_LANES, BIT(port->lanes) - 1));
	csis_rmw(port, CSIS_CTRL, CTRL_LANES | CTRL_DESKEW | CTRL_INTERLEAVE,
		 FIELD_PREP(CTRL_LANES, port->lanes - 1));
	csis_rmw(port, CSIS_FORMAT,
		 FORMAT_CHANNEL | FORMAT_TYPE | FORMAT_PARALLEL | FORMAT_DOUBLE,
		 FIELD_PREP(FORMAT_TYPE, CSI2_TYPE_RAW10));
	writel(port->raw_height << 16 | port->raw_width, port->regs + CSIS_SIZE);
	csis_rmw(port, CSIS_DMA_FMT, DMA_FMT_1D | DMA_FMT_PACK12 | DMA_FMT_SWAP, 0);

	writel(~0, port->regs + CSIS_IRQ_SRC0);
	writel(~0, port->regs + CSIS_IRQ_SRC1);
	writel(IRQ0_WANTED, port->regs + CSIS_IRQ_MASK0);
	writel(IRQ1_WANTED, port->regs + CSIS_IRQ_MASK1);

	scoped_guard(spinlock_irq, &port->irq_lock) {
		port->frames = 0;
		port->errors = 0;
		csis_arm_next(port);
		port->running = true;
	}

	csis_rmw(port, CSIS_CTRL, 0, CTRL_UPDATE_SHADOW);
	csis_rmw(port, CSIS_PHY_CTRL, 0, PHY_CLK_LANE);
	csis_rmw(port, CSIS_CTRL, 0, CTRL_ENABLE);

	return 0;
}

static void csis_hw_stop(struct csis_port *port)
{
	scoped_guard(spinlock_irq, &port->irq_lock)
		port->running = false;

	writel(0, port->regs + CSIS_IRQ_MASK0);
	writel(0, port->regs + CSIS_IRQ_MASK1);
	csis_rmw(port, CSIS_DMA_CTRL, DMA_SET_PTR | DMA_OFF, DMA_OFF);
	csis_rmw(port, CSIS_PHY_CTRL, PHY_CLK_LANE | PHY_DATA_LANES, 0);
	csis_rmw(port, CSIS_CTRL, CTRL_ENABLE, 0);
	synchronize_irq(port->irq);
}

static int csis_queue_setup(struct vb2_queue *q, unsigned int *num_bufs,
			    unsigned int *num_planes, unsigned int sizes[],
			    struct device *alloc_devs[])
{
	struct csis_port *port = vb2_get_drv_priv(q);

	if (*num_planes)
		return sizes[0] < port->pix.sizeimage ? -EINVAL : 0;

	/* The processor writes these, see csis_write_back() */
	if (port->convert && q->memory == VB2_MEMORY_MMAP)
		q->non_coherent_mem = 1;

	*num_planes = 1;
	sizes[0] = port->pix.sizeimage;
	return 0;
}

static int csis_buf_prepare(struct vb2_buffer *vb)
{
	struct csis_port *port = vb2_get_drv_priv(vb->vb2_queue);

	if (vb2_plane_size(vb, 0) < port->pix.sizeimage)
		return -EINVAL;

	if (port->convert) {
		vb->skip_cache_sync_on_prepare = 1;
		vb->skip_cache_sync_on_finish = 1;
	}

	vb2_set_plane_payload(vb, 0, port->pix.sizeimage);
	return 0;
}

static void csis_buf_queue(struct vb2_buffer *vb)
{
	struct csis_port *port = vb2_get_drv_priv(vb->vb2_queue);
	struct csis_buf *buf = container_of(to_vb2_v4l2_buffer(vb),
					    struct csis_buf, vb);

	guard(spinlock_irqsave)(&port->irq_lock);

	if (port->convert) {
		list_add_tail(&buf->slot.list, &port->out);
		return;
	}
	buf->slot.addr = vb2_dma_contig_plane_dma_addr(vb, 0);
	csis_add_slot(port, &buf->slot);
}

static void csis_return_bufs(struct csis_port *port, enum vb2_buffer_state state)
{
	struct csis_buf *buf, *tmp;

	guard(spinlock_irqsave)(&port->irq_lock);

	if (!port->convert) {
		if (port->filling)
			list_add_tail(&port->filling->list, &port->waiting);
		if (port->armed)
			list_add_tail(&port->armed->list, &port->waiting);
		list_splice_init(&port->waiting, &port->out);
	}
	port->filling = NULL;
	port->armed = NULL;
	port->ready = NULL;
	INIT_LIST_HEAD(&port->waiting);

	list_for_each_entry_safe(buf, tmp, &port->out, slot.list) {
		list_del(&buf->slot.list);
		vb2_buffer_done(&buf->vb.vb2_buf, state);
	}
}

static int csis_set_sensor(struct csis_port *port)
{
	struct v4l2_subdev_format fmt = {
		.which = V4L2_SUBDEV_FORMAT_ACTIVE,
		.pad = port->sensor_pad,
		.format = {
			.width = port->raw_width,
			.height = port->raw_height,
			.code = port->fmt->bus,
		},
	};
	struct v4l2_subdev_state *state;
	int ret;

	state = v4l2_subdev_lock_and_get_active_state(port->sensor);
	ret = v4l2_subdev_call(port->sensor, pad, set_fmt, state, &fmt);
	if (state)
		v4l2_subdev_unlock_state(state);
	if (ret)
		return ret;

	if (fmt.format.width != port->raw_width ||
	    fmt.format.height != port->raw_height || fmt.format.code != port->fmt->bus) {
		dev_dbg(port->csis->dev, "port %u: the sensor sends %ux%u %#x\n",
			port->id, fmt.format.width, fmt.format.height,
			fmt.format.code);
		return -EPIPE;
	}

	return 0;
}

static int csis_start_convert(struct csis_port *port)
{
	int i, ret;

	ret = csis_alloc_raw(port);
	if (ret)
		return ret;

	port->auto_wait = AUTO_FRAMES;
	csis_make_curves(port);
	scoped_guard(spinlock_irq, &port->irq_lock)
		for (i = 0; i < CSIS_RAW_BUFS; i++)
			list_add_tail(&port->raw[i].slot.list, &port->waiting);

	return 0;
}

static int csis_start(struct vb2_queue *q, unsigned int count)
{
	struct csis_port *port = vb2_get_drv_priv(q);
	struct device *dev = port->csis->dev;
	int ret = -ENODEV;

	if (!port->sensor)
		goto err_bufs;

	ret = csis_set_sensor(port);
	if (ret)
		goto err_bufs;

	ret = video_device_pipeline_start(&port->vdev, &port->pipe);
	if (ret)
		goto err_bufs;

	if (port->convert) {
		ret = csis_start_convert(port);
		if (ret)
			goto err_pipe;
	}

	ret = pm_runtime_resume_and_get(dev);
	if (ret)
		goto err_raw;

	ret = phy_power_on(port->phy);
	if (ret)
		goto err_pm;

	ret = csis_hw_start(port);
	if (ret)
		goto err_phy;

	if (port->convert)
		csis_focus_start(port);

	ret = v4l2_subdev_enable_streams(port->sensor, port->sensor_pad, BIT(0));
	if (ret)
		goto err_hw;

	return 0;

err_hw:
	csis_hw_stop(port);
	cancel_work_sync(&port->work);
	csis_focus_stop(port);
err_phy:
	phy_power_off(port->phy);
err_pm:
	pm_runtime_put(dev);
err_raw:
	csis_free_raw(port);
err_pipe:
	video_device_pipeline_stop(&port->vdev);
err_bufs:
	csis_return_bufs(port, VB2_BUF_STATE_QUEUED);
	return ret;
}

static void csis_stop(struct vb2_queue *q)
{
	struct csis_port *port = vb2_get_drv_priv(q);
	struct device *dev = port->csis->dev;

	csis_hw_stop(port);
	cancel_work_sync(&port->work);
	csis_focus_stop(port);
	v4l2_subdev_disable_streams(port->sensor, port->sensor_pad, BIT(0));
	phy_power_off(port->phy);
	pm_runtime_put(dev);
	video_device_pipeline_stop(&port->vdev);
	csis_return_bufs(port, VB2_BUF_STATE_ERROR);
	csis_free_raw(port);

	dev_dbg(dev, "port %u: %u frames, %u errors\n", port->id, port->frames,
		port->errors);
}

static const struct vb2_ops csis_queue_ops = {
	.queue_setup = csis_queue_setup,
	.buf_prepare = csis_buf_prepare,
	.buf_queue = csis_buf_queue,
	.start_streaming = csis_start,
	.stop_streaming = csis_stop,
};

static struct csis_size csis_out_size(struct csis_port *port, int i, bool convert)
{
	struct csis_size size = port->sizes[i];

	if (convert) {
		size.width = size.width / 2 & ~1;
		size.height = size.height / 2 & ~1;
		if (csis_turn(port) % 180)
			swap(size.width, size.height);
	}
	return size;
}

static int csis_fix_pix(struct csis_port *port, struct v4l2_pix_format *pix)
{
	bool convert = pix->pixelformat != port->fmt->pixfmt;
	u32 pixfmt = !convert ? port->fmt->pixfmt :
		     pix->pixelformat == V4L2_PIX_FMT_YUYV ? V4L2_PIX_FMT_YUYV :
		     V4L2_PIX_FMT_NV12;
	struct csis_size size;
	u32 diff, line, least = U32_MAX;
	int i, best = 0;

	for (i = 0; i < port->num_sizes; i++) {
		size = csis_out_size(port, i, convert);
		diff = abs_diff(size.width, pix->width) +
		       abs_diff(size.height, pix->height);
		if (diff < least) {
			least = diff;
			best = i;
		}
	}
	size = csis_out_size(port, best, convert);
	line = pixfmt == V4L2_PIX_FMT_NV12 ? ALIGN(size.width, 4) : size.width * 2;

	*pix = (struct v4l2_pix_format) {
		.width = size.width,
		.height = size.height,
		.pixelformat = pixfmt,
		.field = V4L2_FIELD_NONE,
		.bytesperline = line,
		.sizeimage = pixfmt == V4L2_PIX_FMT_NV12 ?
			     line * size.height * 3 / 2 : line * size.height,
		/* The video chip takes these colours without a conversion */
		.colorspace = convert ? V4L2_COLORSPACE_REC709 :
				V4L2_COLORSPACE_RAW,
		.ycbcr_enc = V4L2_YCBCR_ENC_709,
		.quantization = convert ? V4L2_QUANTIZATION_LIM_RANGE :
				V4L2_QUANTIZATION_FULL_RANGE,
		.xfer_func = convert ? V4L2_XFER_FUNC_709 : V4L2_XFER_FUNC_NONE,
	};
	return best;
}

static void csis_use_pix(struct csis_port *port, struct v4l2_pix_format *pix)
{
	int i = csis_fix_pix(port, pix);

	port->pix = *pix;
	port->convert = pix->pixelformat != port->fmt->pixfmt;
	port->turned = csis_turn(port);
	port->raw_width = port->sizes[i].width;
	port->raw_height = port->sizes[i].height;
}

static int csis_querycap(struct file *file, void *fh, struct v4l2_capability *cap)
{
	struct csis_port *port = video_drvdata(file);

	strscpy(cap->driver, CSIS_NAME, sizeof(cap->driver));
	strscpy(cap->card, port->vdev.name, sizeof(cap->card));
	return 0;
}

static int csis_enum_fmt(struct file *file, void *fh, struct v4l2_fmtdesc *f)
{
	struct csis_port *port = video_drvdata(file);

	if (f->index > 2 || (f->mbus_code && f->mbus_code != port->fmt->bus))
		return -EINVAL;

	f->pixelformat = f->index == 0 ? V4L2_PIX_FMT_NV12 :
			 f->index == 1 ? V4L2_PIX_FMT_YUYV : port->fmt->pixfmt;
	return 0;
}

static bool csis_fmt_ok(struct csis_port *port, u32 pixfmt)
{
	return pixfmt == V4L2_PIX_FMT_NV12 || pixfmt == V4L2_PIX_FMT_YUYV ||
	       pixfmt == port->fmt->pixfmt;
}

static int csis_enum_sizes(struct file *file, void *fh,
			   struct v4l2_frmsizeenum *fsize)
{
	struct csis_port *port = video_drvdata(file);
	struct csis_size size;

	if (fsize->index >= port->num_sizes ||
	    !csis_fmt_ok(port, fsize->pixel_format))
		return -EINVAL;

	size = csis_out_size(port, fsize->index,
			     fsize->pixel_format != port->fmt->pixfmt);
	fsize->type = V4L2_FRMSIZE_TYPE_DISCRETE;
	fsize->discrete.width = size.width;
	fsize->discrete.height = size.height;
	return 0;
}

static int csis_enum_rates(struct file *file, void *fh,
			   struct v4l2_frmivalenum *rate)
{
	struct csis_port *port = video_drvdata(file);
	struct csis_size size;
	int i;

	if (rate->index || !csis_fmt_ok(port, rate->pixel_format))
		return -EINVAL;

	for (i = 0; i < port->num_sizes; i++) {
		size = csis_out_size(port, i,
				     rate->pixel_format != port->fmt->pixfmt);
		if (size.width != rate->width || size.height != rate->height)
			continue;
		rate->type = V4L2_FRMIVAL_TYPE_DISCRETE;
		rate->discrete = (struct v4l2_fract) { 1, 30 };
		return 0;
	}

	return -EINVAL;
}

static int csis_parm(struct file *file, void *fh, struct v4l2_streamparm *parm)
{
	if (parm->type != V4L2_BUF_TYPE_VIDEO_CAPTURE)
		return -EINVAL;

	parm->parm.capture = (struct v4l2_captureparm) {
		.capability = V4L2_CAP_TIMEPERFRAME,
		.timeperframe = { 1, 30 },
		.readbuffers = 1,
	};
	return 0;
}

static int csis_enum_input(struct file *file, void *fh, struct v4l2_input *inp)
{
	if (inp->index)
		return -EINVAL;

	inp->type = V4L2_INPUT_TYPE_CAMERA;
	strscpy(inp->name, "Camera", sizeof(inp->name));
	return 0;
}

static int csis_g_input(struct file *file, void *fh, unsigned int *i)
{
	*i = 0;
	return 0;
}

static int csis_s_input(struct file *file, void *fh, unsigned int i)
{
	return i ? -EINVAL : 0;
}

static int csis_g_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct csis_port *port = video_drvdata(file);

	f->fmt.pix = port->pix;
	return 0;
}

static int csis_try_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	csis_fix_pix(video_drvdata(file), &f->fmt.pix);
	return 0;
}

static int csis_s_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct csis_port *port = video_drvdata(file);

	if (vb2_is_busy(&port->queue))
		return -EBUSY;

	csis_use_pix(port, &f->fmt.pix);
	return 0;
}

static int csis_subscribe(struct v4l2_fh *fh,
			  const struct v4l2_event_subscription *sub)
{
	if (sub->type != V4L2_EVENT_FRAME_SYNC || sub->id)
		return -EINVAL;

	return v4l2_event_subscribe(fh, sub, 2, NULL);
}

static const struct v4l2_ioctl_ops csis_ioctl_ops = {
	.vidioc_querycap = csis_querycap,
	.vidioc_enum_fmt_vid_cap = csis_enum_fmt,
	.vidioc_enum_framesizes = csis_enum_sizes,
	.vidioc_enum_frameintervals = csis_enum_rates,
	.vidioc_g_parm = csis_parm,
	.vidioc_s_parm = csis_parm,
	.vidioc_enum_input = csis_enum_input,
	.vidioc_g_input = csis_g_input,
	.vidioc_s_input = csis_s_input,
	.vidioc_g_fmt_vid_cap = csis_g_fmt,
	.vidioc_s_fmt_vid_cap = csis_s_fmt,
	.vidioc_try_fmt_vid_cap = csis_try_fmt,
	.vidioc_reqbufs = vb2_ioctl_reqbufs,
	.vidioc_create_bufs = vb2_ioctl_create_bufs,
	.vidioc_prepare_buf = vb2_ioctl_prepare_buf,
	.vidioc_querybuf = vb2_ioctl_querybuf,
	.vidioc_qbuf = vb2_ioctl_qbuf,
	.vidioc_dqbuf = vb2_ioctl_dqbuf,
	.vidioc_expbuf = vb2_ioctl_expbuf,
	.vidioc_streamon = vb2_ioctl_streamon,
	.vidioc_streamoff = vb2_ioctl_streamoff,
	.vidioc_subscribe_event = csis_subscribe,
	.vidioc_unsubscribe_event = v4l2_event_unsubscribe,
};

static const struct v4l2_file_operations csis_fops = {
	.owner = THIS_MODULE,
	.open = v4l2_fh_open,
	.release = vb2_fop_release,
	.unlocked_ioctl = video_ioctl2,
	.mmap = vb2_fop_mmap,
	.poll = vb2_fop_poll,
};

static int csis_add_video(struct csis_port *port)
{
	struct video_device *vdev = &port->vdev;
	struct vb2_queue *q = &port->queue;
	u32 side = 2;
	int ret;

	q->type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	q->io_modes = VB2_MMAP | VB2_DMABUF;
	q->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
	q->buf_struct_size = sizeof(struct csis_buf);
	q->ops = &csis_queue_ops;
	q->mem_ops = &vb2_dma_contig_memops;
	q->drv_priv = port;
	q->dev = port->csis->dev;
	q->lock = &port->lock;
	q->min_queued_buffers = 1;
	q->allow_cache_hints = 1;
	ret = vb2_queue_init(q);
	if (ret)
		return ret;

	device_property_read_u32(port->sensor->dev, "orientation", &side);
	strscpy(vdev->name, side == 0 ? "Front camera" :
		side == 1 ? "Rear camera" : "Camera", sizeof(vdev->name));
	vdev->fops = &csis_fops;
	vdev->ioctl_ops = &csis_ioctl_ops;
	vdev->release = video_device_release_empty;
	vdev->v4l2_dev = &port->csis->v4l2_dev;
	vdev->queue = q;
	vdev->lock = &port->lock;
	vdev->device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING;
	video_set_drvdata(vdev, port);

	port->pad.flags = MEDIA_PAD_FL_SINK | MEDIA_PAD_FL_MUST_CONNECT;
	ret = media_entity_pads_init(&vdev->entity, 1, &port->pad);
	if (ret)
		return ret;

	ret = video_register_device(vdev, VFL_TYPE_VIDEO, -1);
	if (ret)
		media_entity_cleanup(&vdev->entity);

	return ret;
}

static void csis_remove_video(struct csis_port *port)
{
	if (!video_is_registered(&port->vdev))
		return;
	vb2_video_unregister_device(&port->vdev);
	media_entity_cleanup(&port->vdev.entity);
}

static int csis_ask_sensor(struct csis_port *port)
{
	struct v4l2_subdev_mbus_code_enum code = {
		.which = V4L2_SUBDEV_FORMAT_ACTIVE,
		.pad = port->sensor_pad,
	};
	struct v4l2_subdev_state *state;
	int i, j, ret;

	state = v4l2_subdev_lock_and_get_active_state(port->sensor);

	ret = v4l2_subdev_call(port->sensor, pad, enum_mbus_code, state, &code);
	for (i = 0; !ret && i < ARRAY_SIZE(csis_fmts); i++)
		if (csis_fmts[i].bus == code.code)
			port->fmt = &csis_fmts[i];

	port->num_sizes = 0;
	for (i = 0; !ret && i < CSIS_MAX_SIZES; i++) {
		struct v4l2_subdev_frame_size_enum size = {
			.which = V4L2_SUBDEV_FORMAT_ACTIVE,
			.pad = port->sensor_pad,
			.code = code.code,
			.index = i,
		};

		if (v4l2_subdev_call(port->sensor, pad, enum_frame_size, state,
				     &size))
			break;
		for (j = i; j && port->sizes[j - 1].width < size.max_width; j--)
			port->sizes[j] = port->sizes[j - 1];
		port->sizes[j] = (struct csis_size) { size.max_width,
						      size.max_height };
		port->num_sizes++;
	}

	if (state)
		v4l2_subdev_unlock_state(state);

	return port->fmt && port->num_sizes ? 0 : -EINVAL;
}

static int csis_sensor_found(struct v4l2_async_notifier *nf,
			     struct v4l2_subdev *sd,
			     struct v4l2_async_connection *asc)
{
	struct csis_port *port = container_of(asc, struct csis_link, asc)->port;
	u32 turned;
	int pad, ret;

	pad = media_entity_get_fwnode_pad(&sd->entity, asc->match.fwnode,
					  MEDIA_PAD_FL_SOURCE);
	if (pad < 0)
		return pad;

	port->sensor = sd;
	port->sensor_pad = pad;
	ret = csis_ask_sensor(port);
	if (ret)
		return ret;
	if (!device_property_read_u32(sd->dev, "rotation", &turned))
		port->mounted = (360 - turned % 360) % 360 / 90 * 90;
	csis_use_pix(port, &(struct v4l2_pix_format) {
		.pixelformat = V4L2_PIX_FMT_NV12,
		.width = port->sizes[0].width,
		.height = port->sizes[0].height,
	});

	ret = csis_add_video(port);
	if (ret)
		return ret;

	ret = media_create_pad_link(&sd->entity, pad, &port->vdev.entity, 0,
				    MEDIA_LNK_FL_ENABLED |
				    MEDIA_LNK_FL_IMMUTABLE);
	if (ret)
		csis_remove_video(port);

	return ret;
}

static void csis_sensor_gone(struct v4l2_async_notifier *nf,
			     struct v4l2_subdev *sd,
			     struct v4l2_async_connection *asc)
{
	struct csis_port *port = container_of(asc, struct csis_link, asc)->port;

	csis_remove_video(port);
	port->sensor = NULL;
}

static int csis_all_found(struct v4l2_async_notifier *nf)
{
	struct csis *csis = container_of(nf, struct csis, notifier);

	return v4l2_device_register_subdev_nodes(&csis->v4l2_dev);
}

static const struct v4l2_async_notifier_operations csis_notifier_ops = {
	.bound = csis_sensor_found,
	.unbind = csis_sensor_gone,
	.complete = csis_all_found,
};

static int csis_init_port(struct platform_device *pdev, struct csis_port *port)
{
	struct v4l2_fwnode_endpoint vep = { .bus_type = V4L2_MBUS_CSI2_DPHY };
	struct device *dev = &pdev->dev;
	struct fwnode_handle *ep __free(fwnode_handle) = NULL;
	struct csis_link *link;
	char name[8];
	int ret;

	ep = fwnode_graph_get_endpoint_by_id(dev_fwnode(dev), port->id, 0, 0);
	if (!ep)
		return 0;

	ret = v4l2_fwnode_endpoint_parse(ep, &vep);
	if (ret)
		return ret;
	port->lanes = vep.bus.mipi_csi2.num_data_lanes;
	if (!port->lanes || port->lanes > 4)
		return dev_err_probe(dev, -EINVAL, "port %u: bad lane count\n",
				     port->id);

	port->regs = devm_platform_ioremap_resource(pdev, port->id);
	if (IS_ERR(port->regs))
		return PTR_ERR(port->regs);

	snprintf(name, sizeof(name), "csis%u", port->id);
	port->phy = devm_phy_get(dev, name);
	if (IS_ERR(port->phy))
		return dev_err_probe(dev, PTR_ERR(port->phy), "no phy %s\n", name);

	port->irq = platform_get_irq(pdev, port->id);
	if (port->irq < 0)
		return port->irq;
	ret = devm_request_irq(dev, port->irq, csis_irq, 0, dev_name(dev), port);
	if (ret)
		return ret;

	link = v4l2_async_nf_add_fwnode_remote(&port->csis->notifier, ep,
					       struct csis_link);
	if (IS_ERR(link))
		return PTR_ERR(link);
	link->port = port;
	port->used = true;

	return 0;
}

static int csis_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct csis *csis;
	bool any = false;
	int i, j, ret;

	csis = devm_kzalloc(dev, sizeof(*csis), GFP_KERNEL);
	if (!csis)
		return -ENOMEM;
	csis->dev = dev;
	platform_set_drvdata(pdev, csis);

	csis->clks[0].id = "aclk";
	csis->clks[1].id = "pclk";
	ret = devm_clk_bulk_get(dev, ARRAY_SIZE(csis->clks), csis->clks);
	if (ret)
		return dev_err_probe(dev, ret, "no clocks\n");

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	vb2_dma_contig_set_max_seg_size(dev, DMA_BIT_MASK(32));

	csis->wq = devm_alloc_workqueue(dev, CSIS_NAME, WQ_UNBOUND | WQ_HIGHPRI, 0);
	if (!csis->wq)
		return -ENOMEM;

	csis->mdev.dev = dev;
	strscpy(csis->mdev.model, "Exynos7870 camera", sizeof(csis->mdev.model));
	media_device_init(&csis->mdev);
	csis->v4l2_dev.mdev = &csis->mdev;
	ret = v4l2_device_register(dev, &csis->v4l2_dev);
	if (ret)
		goto err_media;

	v4l2_async_nf_init(&csis->notifier, &csis->v4l2_dev);
	csis->notifier.ops = &csis_notifier_ops;

	for (i = 0; i < CSIS_PORTS; i++) {
		struct csis_port *port = &csis->ports[i];

		port->csis = csis;
		port->id = i;
		mutex_init(&port->lock);
		spin_lock_init(&port->irq_lock);
		INIT_LIST_HEAD(&port->waiting);
		INIT_LIST_HEAD(&port->out);
		INIT_WORK(&port->work, csis_work);
		port->wb_red = WB_ONE * 7 / 4;
		port->wb_blue = WB_ONE * 3 / 2;
		for (j = 0; j < CSIS_PARTS; j++) {
			port->parts[j].port = port;
			INIT_WORK(&port->parts[j].work, csis_convert_part);
		}

		ret = csis_init_port(pdev, port);
		if (ret)
			goto err_notifier;
		any |= port->used;
	}
	if (!any) {
		ret = dev_err_probe(dev, -ENODEV, "no camera in the DT\n");
		goto err_notifier;
	}

	pm_runtime_enable(dev);

	ret = media_device_register(&csis->mdev);
	if (ret)
		goto err_pm;

	ret = v4l2_async_nf_register(&csis->notifier);
	if (ret)
		goto err_media_reg;

	return 0;

err_media_reg:
	media_device_unregister(&csis->mdev);
err_pm:
	pm_runtime_disable(dev);
err_notifier:
	v4l2_async_nf_cleanup(&csis->notifier);
	v4l2_device_unregister(&csis->v4l2_dev);
err_media:
	media_device_cleanup(&csis->mdev);
	return ret;
}

static void csis_remove(struct platform_device *pdev)
{
	struct csis *csis = platform_get_drvdata(pdev);

	v4l2_async_nf_unregister(&csis->notifier);
	v4l2_async_nf_cleanup(&csis->notifier);
	media_device_unregister(&csis->mdev);
	v4l2_device_unregister(&csis->v4l2_dev);
	media_device_cleanup(&csis->mdev);
	pm_runtime_disable(&pdev->dev);
}

static int csis_suspend(struct device *dev)
{
	struct csis *csis = dev_get_drvdata(dev);

	clk_bulk_disable_unprepare(ARRAY_SIZE(csis->clks), csis->clks);
	return 0;
}

static int csis_resume(struct device *dev)
{
	struct csis *csis = dev_get_drvdata(dev);

	return clk_bulk_prepare_enable(ARRAY_SIZE(csis->clks), csis->clks);
}

static DEFINE_RUNTIME_DEV_PM_OPS(csis_pm_ops, csis_suspend, csis_resume, NULL);

static const struct of_device_id csis_of_match[] = {
	{ .compatible = "samsung,exynos7870-csis" },
	{ }
};
MODULE_DEVICE_TABLE(of, csis_of_match);

static struct platform_driver csis_driver = {
	.probe = csis_probe,
	.remove = csis_remove,
	.driver = {
		.name = CSIS_NAME,
		.of_match_table = csis_of_match,
		.pm = pm_ptr(&csis_pm_ops),
	},
};
module_platform_driver(csis_driver);

MODULE_DESCRIPTION("Samsung Exynos7870 camera receiver");
MODULE_LICENSE("GPL");
