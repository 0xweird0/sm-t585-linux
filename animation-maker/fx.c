// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#ifdef FX_THREADS
#define FX_THREAD	_Thread_local
#else
#define FX_THREAD
#endif

enum {
	FX_NONE, FX_FILL, FX_FIREFLIES, FX_DAWN, FX_KINTSUGI, FX_FROZEN, FX_INK,
	FX_STARS, FX_MEMORY, FX_LIQUID, FX_WAKE, FX_PUZZLE, FX_STORY, FX_COUNT
};
#define FX_BREATHE	1
#define FX_TOUCH	2

#define FULL	1000
#define PORT_X	(fx.W * .5f)
#define MAXSTAR	160
#define RIPPLES	5

static struct {
	int effect, opts, w, h, k, W, H;
	float u;
	const u8 *pix;
	u32 pal[256];
	u8 lum[256];
	u8 *warp;
	u16 *ord;
	u8 *id, *edge, *noise;
	u32 *mip, *out;
	int n, rank[256];
	int nstar, sx[MAXSTAR], sy[MAXSTAR], near[MAXSTAR][2];
	float p, t, power;
	float tx, ty, press, full_at;
	int down, rip;
	struct { float x, y, t; } ripple[RIPPLES];
} fx;

static float f_floor(float x) { int i = (int)x; return i > x ? i - 1 : i; }
static float f_abs(float x) { return x < 0 ? -x : x; }
static float f_min(float a, float b) { return a < b ? a : b; }
static float f_max(float a, float b) { return a > b ? a : b; }
static float sat(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static float step_(float a, float b, float x) { x = sat((x - a) / (b - a)); return x * x * (3 - 2 * x); }
static float lerp(float a, float b, float k) { return a + (b - a) * k; }
static float root_(float x) { return __builtin_sqrtf(x); }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static float wave(float x)
{
	x -= f_floor(x);
	x = x < .5f ? 16 * x * (.5f - x) : -16 * (x - .5f) * (1 - x);
	return x * (.775f + .225f * f_abs(x));
}

static u32 hash(u32 a, u32 b)
{
	a = a * 374761393u + b * 668265263u;
	a = (a ^ a >> 13) * 1274126177u;
	return a ^ a >> 16;
}
static float rnd(u32 a, u32 b) { return (hash(a, b) & 0xffff) / 65536.f; }

static float vnoise(float x, float y, u32 s)
{
	int ix = (int)f_floor(x), iy = (int)f_floor(y);
	float a = x - ix, b = y - iy;

	a = a * a * (3 - 2 * a);
	b = b * b * (3 - 2 * b);
	return lerp(lerp(rnd(ix, iy * 57 + s), rnd(ix + 1, iy * 57 + s), a),
		    lerp(rnd(ix, iy * 57 + 57 + s), rnd(ix + 1, iy * 57 + 57 + s), a), b);
}
static float fbm(float x, float y, u32 s)
{
	return .5f * vnoise(x, y, s) + .27f * vnoise(x * 2.1f, y * 2.1f, s + 7) +
	       .15f * vnoise(x * 4.3f, y * 4.3f, s + 13) + .08f * vnoise(x * 8.7f, y * 8.7f, s + 29);
}

static u32 rgb_(int r, int g, int b)
{
	return clampi(r, 0, 255) << 16 | clampi(g, 0, 255) << 8 | clampi(b, 0, 255);
}
static u32 dim(u32 c, u32 k)
{
	return ((c & 0xff00ff) * k >> 8 & 0xff00ff) | ((c & 0xff00) * k >> 8 & 0xff00);
}
static u32 blend(u32 a, u32 b, u32 k) { return dim(a, 256 - k) + dim(b, k); }
static u32 plus(u32 a, u32 b)
{
	u32 rb = (a & 0xff00ff) + (b & 0xff00ff), g = (a & 0xff00) + (b & 0xff00);

	rb |= 0x1000100 - (rb >> 8 & 0x10001);
	g |= 0x10000 - (g >> 8 & 0x100);
	return (rb & 0xff00ff) | (g & 0xff00);
}
static int luma(u32 c) { return (54 * (c >> 16 & 255) + 183 * (c >> 8 & 255) + 19 * (c & 255)) >> 8; }

static u32 at(int x, int y)
{
	x = clampi(x, 0, fx.W - 1) / fx.k;
	y = clampi(y, 0, fx.H - 1) / fx.k;
	return fx.pal[fx.pix[y * fx.w + x]];
}

static void glow(float cx, float cy, float r, u32 c, float a)
{
	int x0 = clampi((int)(cx - r), 0, fx.W), x1 = clampi((int)(cx + r) + 1, 0, fx.W);
	int y0 = clampi((int)(cy - r), 0, fx.H), y1 = clampi((int)(cy + r) + 1, 0, fx.H), x, y;
	float q = 1 / (r * r);

	if (a <= 0)
		return;
	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++) {
			float v = 1 - ((x - cx) * (x - cx) + (y - cy) * (y - cy)) * q;

			if (v > 0) {
				u32 *o = &fx.out[y * fx.W + x];

				*o = plus(*o, dim(c, (u32)(v * v * v * a * 256)));
			}
		}
}

static void equalise(void)
{
	static u32 count[4096];
	int i, n = fx.W * fx.H;
	u32 sum = 0;

	for (i = 0; i < 4096; i++)
		count[i] = 0;
	for (i = 0; i < n; i++)
		count[fx.ord[i]]++;
	for (i = 0; i < 4096; i++) {
		u32 c = count[i];

		count[i] = (u32)((float)sum / n * (FULL - 1));
		sum += c;
	}
	for (i = 0; i < n; i++)
		fx.ord[i] = count[fx.ord[i]];
}

static void ranks(const float *key)
{
	int i, j;

	for (i = 0; i < fx.n; i++) {
		fx.rank[i] = 0;
		for (j = 0; j < fx.n; j++)
			fx.rank[i] += key[j] < key[i] || (key[j] == key[i] && j < i);
	}
}

static void make_shards(void)
{
	enum { GX = 7, GY = 11 };
	float px[GX * GY], py[GX * GY], key[GX * GY];
	float cw = (float)fx.W / GX, ch = (float)fx.H / GY;
	int i, x, y, a, b;

	fx.n = GX * GY;
	for (i = 0; i < fx.n; i++) {
		px[i] = (i % GX + .08f + .84f * rnd(i, 1)) * cw;
		py[i] = (i / GX + .08f + .84f * rnd(i, 2)) * ch;
		key[i] = root_((px[i] - PORT_X) * (px[i] - PORT_X) + (py[i] - fx.H) * (py[i] - fx.H)) +
			 rnd(i, 3) * fx.H * .16f;
	}
	ranks(key);
	for (y = 0; y < fx.H; y++)
		for (x = 0; x < fx.W; x++) {
			float X = x + (vnoise(x * .035f / fx.u, y * .035f / fx.u, 5) - .5f) * 22 * fx.u;
			float Y = y + (vnoise(x * .035f / fx.u, y * .035f / fx.u, 9) - .5f) * 22 * fx.u;
			float d1 = 1e9f, d2 = 1e9f;
			int gx = (int)(X / cw), gy = (int)(Y / ch), best = 0;

			for (b = gy - 2; b <= gy + 2; b++)
				for (a = gx - 2; a <= gx + 2; a++) {
					float d;

					if (a < 0 || b < 0 || a >= GX || b >= GY)
						continue;
					i = b * GX + a;
					d = (px[i] - X) * (px[i] - X) + (py[i] - Y) * (py[i] - Y);
					if (d < d1) {
						d2 = d1;
						d1 = d;
						best = i;
					} else if (d < d2) {
						d2 = d;
					}
				}
			i = y * fx.W + x;
			fx.id[i] = best;
			fx.edge[i] = f_min(255, (root_(d2) - root_(d1)) * 8 / fx.u);
		}
}

static int piece_at(int x, int y, int gx, int gy)
{
	float cw = (float)fx.W / gx, ch = (float)fx.H / gy, r = cw * .19f, d;
	int a = clampi((int)(x / cw), 0, gx - 1), b = clampi((int)(y / ch), 0, gy - 1);
	float fx_ = x - a * cw, fy = y - b * ch;

	if (fx_ > cw / 2 ? a < gx - 1 : a > 0) {
		int right = fx_ > cw / 2, line = right ? a + 1 : a, in = hash(line, b * 31 + 7) & 1;
		float cx = in ? -r * .75f : r * .75f, ox = fx_ - (right ? cw : 0);

		d = (ox - cx) * (ox - cx) + (fy - ch / 2) * (fy - ch / 2);
		if (d < r * r)
			return b * gx + (in ? line : line - 1);
	}
	if (fy > ch / 2 ? b < gy - 1 : b > 0) {
		int low = fy > ch / 2, line = low ? b + 1 : b, in = hash(line * 17 + 3, a) & 1;
		float cy = in ? -r * .75f : r * .75f, oy = fy - (low ? ch : 0);

		d = (oy - cy) * (oy - cy) + (fx_ - cw / 2) * (fx_ - cw / 2);
		if (d < r * r)
			return (in ? line : line - 1) * gx + a;
	}
	return b * gx + a;
}

static void make_pieces(void)
{
	enum { GX = 8, GY = 13 };
	float key[GX * GY];
	int i, x, y, s = (int)f_max(1, 2 * fx.u);

	fx.n = GX * GY;
	for (i = 0; i < fx.n; i++)
		key[i] = rnd(i, 77) + (1 - (float)(i / GX) / GY) * .5f;
	ranks(key);
	for (y = 0; y < fx.H; y++)
		for (x = 0; x < fx.W; x++)
			fx.id[y * fx.W + x] = piece_at(x, y, GX, GY);
	for (y = 0; y < fx.H; y++)
		for (x = 0; x < fx.W; x++) {
			int me = fx.id[y * fx.W + x], v = 128;

			if (x >= s && y >= s && (fx.id[y * fx.W + x - s] != me || fx.id[(y - s) * fx.W + x] != me))
				v = 200;
			if (x + s < fx.W && y + s < fx.H && (fx.id[y * fx.W + x + s] != me || fx.id[(y + s) * fx.W + x] != me))
				v = 60;
			fx.edge[y * fx.W + x] = v;
		}
}

static void make_field(void)
{
	float dx[30], dy[30], ds[30], far = root_(fx.W * fx.W * .25f + (float)fx.H * fx.H);
	int x, y, i, c = clampi((int)(fx.u * 9 + .5f), 4, 64);

	for (i = 0; i < 30; i++) {
		dx[i] = rnd(i, 41) * fx.W;
		dy[i] = (i % 10 + rnd(i, 42)) / 10 * fx.H;
		ds[i] = i ? .06f + rnd(i, 43) * .8f : 0;
	}
	for (y = 0; y < fx.H; y++)
		for (x = 0; x < fx.W; x++) {
			float v, X = x / fx.u, Y = y / fx.u, d;

			i = y * fx.W + x;
			if (fx.effect == FX_FIREFLIES) {
				int cx = x / c, cy = y / c;

				d = root_((cx * c - PORT_X) * (cx * c - PORT_X) + (float)(cy * c - fx.H) * (cy * c - fx.H)) / far;
				v = .20f * rnd(cx, cy) + .5f * d + .30f * fbm(cx * c * .012f / fx.u, cy * c * .012f / fx.u, 3);
			} else if (fx.effect == FX_INK) {
				int k;

				v = 9;
				for (k = 0; k < 30; k++) {
					d = root_((x - dx[k]) * (x - dx[k]) + (y - dy[k]) * (y - dy[k])) / fx.H;
					v = f_min(v, ds[k] + d * 1.5f);
				}
				v = (v + .34f * fbm(X * .016f, Y * .016f, 3) + .05f * vnoise(X * .16f, Y * .16f, 5)) / 1.6f;
			} else {
				d = root_((x - PORT_X) * (x - PORT_X) + (float)(y - fx.H) * (y - fx.H)) / far;
				v = .72f * d + .28f * fbm(X * .013f, Y * .013f, 3);
			}
			fx.ord[i] = (u16)(sat(v) * 4095);
		}
	equalise();
}

static void make_noise(void)
{
	int x, y;

	for (y = 0; y < fx.H; y++)
		for (x = 0; x < fx.W; x++) {
			float X = x / fx.u, Y = y / fx.u, v;

			if (fx.effect == FX_FROZEN) {
				float a = fbm(X * .02f, Y * .02f, 11);
				float r = 1 - f_abs(2 * vnoise(X * .045f + a * 5, Y * .02f - a * 4, 21) - 1);
				float s = 1 - f_abs(2 * vnoise(X * .03f - a * 6, Y * .09f + a * 3, 31) - 1);

				v = .5f * r * r * r + .32f * s * s * s + .3f * a;
			} else {
				v = fbm(X * .022f, Y * .022f, 17) * 1.25f - .12f;
			}
			fx.noise[y * fx.W + x] = (u8)(sat(v) * 255);
		}
}

static void make_stars(void)
{
	enum { GX = 9, GY = 15 };
	int i, j, k, n = 0;

	for (i = 0; i < GX * GY; i++) {
		int x0 = (i % GX) * fx.w / GX, y0 = (i / GX) * fx.h / GY, best = -1, b = 0;
		int cw = fx.w / GX, ch = fx.h / GY;

		for (k = 0; k < 160 && cw && ch; k++) {
			int x = x0 + hash(i, k * 2) % cw, y = y0 + hash(i, k * 2 + 1) % ch;
			int l = fx.lum[fx.pix[y * fx.w + x]];

			if (l > best) {
				best = l;
				b = y * fx.w + x;
			}
		}
		if (best < 10 && rnd(i, 8) > .35f)
			continue;
		fx.sx[n] = b % fx.w * fx.k;
		fx.sy[n++] = b / fx.w * fx.k;
	}
	fx.nstar = n;
	for (i = 0; i < n; i++) {
		float d1 = 1e12f, d2 = 1e12f;

		fx.near[i][0] = fx.near[i][1] = i;
		for (j = 0; j < n; j++) {
			float X = fx.sx[i] - fx.sx[j], Y = fx.sy[i] - fx.sy[j], d = X * X + Y * Y;

			if (i == j)
				continue;
			if (d < d1) {
				d2 = d1;
				fx.near[i][1] = fx.near[i][0];
				d1 = d;
				fx.near[i][0] = j;
			} else if (d < d2) {
				d2 = d;
				fx.near[i][1] = j;
			}
		}
	}
}

#define GROW 330
static int lamp_size(void) { return clampi((int)(fx.u * 9 + .5f), 4, 64); }

static void row_fireflies(int y, u32 *o)
{
	const u16 *ord = fx.ord + y * fx.W;
	int P = (int)(fx.p * (FULL + GROW)), x, s = lamp_size();
	float cy = y % s + .5f - s * .5f;

	for (x = 0; x < fx.W; x++) {
		int d = P - ord[x];
		float cx, r;
		u32 c = at(x, y);

		o[x] = dim(c, 20);
		if (d <= 0)
			continue;
		if (d >= GROW) {
			o[x] = c;
			continue;
		}
		cx = x % s + .5f - s * .5f;
		r = s * (.24f + .52f * d / GROW);
		r = sat((r - root_(cx * cx + cy * cy)) * 1.2f / fx.u + .5f);
		if (d < 60)
			c = plus(c, dim(0xffb040, (60 - d) * 2));
		o[x] = blend(o[x], c, (u32)(r * 256));
	}
}

static void row_dawn(int y, u32 *o)
{
	static const float key[5][7] = {
		{ .09f, .13f, .34f, 3, 6, 20, .25f },
		{ .34f, .22f, .56f, 16, 8, 34, .55f },
		{ .95f, .50f, .46f, 26, 10, 18, .85f },
		{ 1.10f, .88f, .62f, 14, 8, 0, 1.05f },
		{ 1, 1, 1, 0, 0, 0, 1 },
	};
	static FX_THREAD u32 lut[256];
	int x, i;

	if (!(y & 3)) {
		float v = sat(fx.p * 1.45f - .45f * (1 - (float)y / fx.H) * (1 - fx.p * .2f));
		float f, m[7];
		int a;

		if (fx.p >= 1)
			v = 1;
		a = clampi((int)(v * 4), 0, 3);
		f = v * 4 - a;
		for (i = 0; i < 7; i++)
			m[i] = lerp(key[a][i], key[a + 1][i], f);
		for (i = 0; i < 256; i++) {
			u32 c = fx.pal[i];
			float L = fx.lum[i], r = L + ((c >> 16 & 255) - L) * m[6], g = L + ((c >> 8 & 255) - L) * m[6], b = L + ((c & 255) - L) * m[6];
			float lamp = step_(185, 250, L) * (1 - v) * (1 - v);

			lut[i] = rgb_(r * m[0] + m[3] + lamp * 170, g * m[1] + m[4] + lamp * 120, b * m[2] + m[5] + lamp * 30);
		}
	}
	for (x = 0; x < fx.W; x++)
		o[x] = lut[fx.pix[y / fx.k * fx.w + x / fx.k]];
}

static void row_kintsugi(int y, u32 *o)
{
	const u8 *id = fx.id + y * fx.W, *edge = fx.edge + y * fx.W;
	float sweep = fx.t * .22f;
	int x;

	for (x = 0; x < fx.W; x++) {
		int i = id[x];
		float j = sat((fx.p * (fx.n + 5) - fx.rank[i]) / 5), gap;
		u32 c;

		if (j < 1) {
			float away = 1 - j, dx = (rnd(i, 21) - .5f) * 34 * fx.u * away, dy = (rnd(i, 22) - .3f) * 34 * fx.u * away;

			gap = 22 + away * 60;
			if (edge[x] < gap) {
				o[x] = 0x050505;
				continue;
			}
			c = at(x + (int)dx, y + (int)dy);
			c = blend(luma(c) * 0x10101, c, 60 + (u32)(j * 190));
			c = dim(c, 105 + (u32)(j * 150));
			o[x] = edge[x] < gap + 14 ? plus(c, 0x202020) : c;
			continue;
		}
		c = at(x, y);
		if (edge[x] < 30) {
			float s = wave((x * .0011f + y * .0007f) / fx.u - sweep), f = 1 - edge[x] / 30.f;
			float lit = .62f + .2f * rnd(x >> 2, y >> 2) + .5f * f_max(0, s) * s * s;

			f = f_min(1, f * 2.2f);
			c = blend(c, rgb_(255 * lit, 196 * lit, 82 * lit * lit), (u32)(f * 256));
		} else if (edge[x] < 70) {
			c = plus(c, dim(0xffb040, (70 - edge[x])));
		}
		o[x] = c;
	}
}

static void row_frozen(int y, u32 *o)
{
	const u16 *ord = fx.ord + y * fx.W;
	const u8 *n = fx.noise + y * fx.W;
	int P = (int)(fx.p * (FULL + 60)), x;

	for (x = 0; x < fx.W; x++) {
		int d = P - ord[x];

		if (fx.press > 0) {
			float X = (x - fx.tx) / fx.u, Y = (y - fx.ty) / fx.u, r = X * X + Y * Y;

			if (r < 14400)
				d += (int)((1 - r / 14400) * fx.press * 420);
		}
		if (d >= 60) {
			o[x] = at(x, y);
			continue;
		}
		int k = n[x], bend = (int)((k - 100) * .16f * fx.u);
		u32 c = at(x + bend, y + bend), ice = rgb_(70 + k * 3 / 4, 105 + k * 3 / 4, 140 + k * 3 / 4);

		c = blend(c, luma(c) * 0x10101, 130);
		c = blend(c, ice, clampi(96 + k / 2, 0, 230));
		if (d > 0) {
			c = blend(c, at(x + bend * (60 - d) / 60, y), d * 256 / 60);
			if (d > 20 && d < 34)
				c = plus(c, 0x283038);
		}
		o[x] = c;
	}
}

static void row_ink(int y, u32 *o)
{
	const u16 *ord = fx.ord + y * fx.W;
	const u8 *n = fx.noise + y * fx.W;
	int P = (int)(fx.p * (FULL + 70)), x;

	for (x = 0; x < fx.W; x++) {
		int d = P - ord[x], g = (hash(x, y) & 7) + n[x] / 16;
		u32 paper = rgb_(246 - g, 240 - g, 226 - g), c;

		if (d <= 0) {
			o[x] = paper;
			continue;
		}
		c = at(x, y);
		if (d < 70) {
			int k = 70 + d * 186 / 70;

			if (d < 7)
				k = 150;
			c = blend(paper, c, k);
		}
		o[x] = c;
	}
}

static void row_stars(int y, u32 *o)
{
	const u8 *n = fx.noise + y * fx.W;
	float a = step_(.30f, 1, fx.p), line = 1 - step_(.55f, .95f, fx.p);
	int x, s = fx.k > 2 ? fx.k : 2;

	for (x = 0; x < fx.W; x++) {
		u32 c = at(x, y);
		int L = luma(c), e = L - luma(at(x - s, y)), f = L - luma(at(x, y - s));
		float k = sat(a * 2.2f - n[x] / 255.f * 1.2f);

		e = (e < 0 ? -e : e) + (f < 0 ? -f : f);
		if (fx.p >= 1) {
			o[x] = c;
			continue;
		}
		o[x] = plus(dim(rgb_(4 + n[x] / 30, 6 + n[x] / 26, 18 + n[x] / 9), (u32)((1 - k) * 256)), dim(c, (u32)(k * 256)));
		if (e > 12)
			o[x] = plus(o[x], dim(0x6f9cff, (u32)(f_min(150, e * 1.5f) * line * sat(.25f + fx.p * 2.2f))));
	}
}

static u8 mem_group[256];
static u32 mem_old[256];
static float mem_on[6];

static void row_memory(int y, u32 *o)
{
	const u8 *n = fx.noise + y * fx.W, *s = fx.pix + y / fx.k * fx.w;
	int x;

	for (x = 0; x < fx.W; x++) {
		int i = s[x / fx.k];
		float k = sat((mem_on[mem_group[i]] * 1.35f - n[x] / 255.f) * 3.2f);

		o[x] = k >= 1 ? fx.pal[i] : blend(mem_old[i], fx.pal[i], (u32)(k * 256));
	}
}

static void memory_start(void)
{
	int i;

	for (i = 0; i < 5; i++)
		mem_on[i] = sat(fx.p * 5.4f - i * 1.05f);
	mem_on[5] = sat(fx.p * 2);
	if (fx.p >= 1)
		for (i = 0; i < 6; i++)
			mem_on[i] = 2;
	for (i = 0; i < 256; i++) {
		int r = fx.pal[i] >> 16 & 255, g = fx.pal[i] >> 8 & 255, b = fx.pal[i] & 255, L = fx.lum[i];
		int hi = r > g ? (r > b ? r : b) : (g > b ? g : b), lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
		float h = 0;

		if (hi > lo) {
			h = hi == r ? (float)(g - b) / (hi - lo) : hi == g ? 2 + (float)(b - r) / (hi - lo) : 4 + (float)(r - g) / (hi - lo);
			if (h < 0)
				h += 6;
		}
		mem_group[i] = hi - lo < 14 ? 5 : h < .45f || h >= 5.4f ? 0 : h < 1.25f ? 1 : h < 2.9f ? 2 : h < 4.25f ? 3 : 4;
		L = 30 + L * 190 / 255;
		mem_old[i] = rgb_(L * 1.06f + 8, L * .93f + 4, L * .74f);
	}
}

static float surface(int x)
{
	float X = x / fx.u, a = f_min(1, f_min(fx.p, 1 - fx.p) * 16);

	return fx.H * (1 - fx.p) + a * fx.u * (9 * wave(X * .0021f + fx.t * .33f) + 5 * wave(X * .0047f - fx.t * .47f) + 2.5f * wave(X * .011f + fx.t * .8f));
}

static float top[1200];

static void row_liquid(int y, u32 *o)
{
	int x;

	for (x = 0; x < fx.W; x++) {
		float d = (y - top[x]) / fx.u;

		if (d < 0) {
			int L = luma(at(x, y));

			o[x] = rgb_(L * .20f + 5, L * .23f + 7, L * .30f + 11);
			if (d > -3)
				o[x] = plus(o[x], 0x405060);
		} else {
			float bend = fx.p >= 1 ? 0 : wave(y / fx.u * .008f + fx.t * .5f) * 5 * fx.u / (1 + d * .012f);

			o[x] = at(x + (int)bend, y);
			if (d < 4 && fx.p < 1)
				o[x] = plus(o[x], 0x90a8b8);
			else if (d < 60 && fx.p < 1)
				o[x] = plus(o[x], dim(0x80b0d0, (u32)(60 - d)));
		}
	}
}

static u32 *mip_at[8];
static int mip_w[8], mip_h[8];

static void wake_start(void)
{
	u32 *m = fx.mip;
	int l, x, y;

	mip_w[0] = fx.w;
	mip_h[0] = fx.h;
	for (l = 0; l < 7; l++) {
		mip_at[l] = m;
		if (!l) {
			for (x = 0; x < fx.w * fx.h; x++)
				m[x] = fx.pal[fx.pix[x]];
		} else {
			const u32 *s = mip_at[l - 1];
			int w = mip_w[l - 1], h = mip_h[l - 1];

			mip_w[l] = (w + 1) / 2;
			mip_h[l] = (h + 1) / 2;
			for (y = 0; y < mip_h[l]; y++)
				for (x = 0; x < mip_w[l]; x++) {
					int x1 = x * 2 + 1 < w ? x * 2 + 1 : x * 2, y1 = y * 2 + 1 < h ? y * 2 + 1 : y * 2;
					u32 a = s[y * 2 * w + x * 2], b = s[y * 2 * w + x1], c = s[y1 * w + x * 2], d = s[y1 * w + x1];

					m[y * mip_w[l] + x] = ((a >> 2 & 0x3f3f3f) + (b >> 2 & 0x3f3f3f) + (c >> 2 & 0x3f3f3f) + (d >> 2 & 0x3f3f3f)) + 0x010101;
				}
		}
		m += mip_w[l] * mip_h[l];
	}
}

static void row_wake(int y, u32 *o)
{
	float v = (1 - fx.p) * 6;
	int l = clampi((int)v, 0, 5), x;
	int f = (int)((v - l) * 65536), Y = y / fx.k;

	for (x = 0; x < fx.W; x++) {
		int X = x / fx.k, big = l + 1;
		int k = (int)(hash(X >> big, (Y >> big) + 977 * l) & 0xffff) < f ? big : l;
		u32 c = mip_at[k][(Y >> k) * mip_w[k] + (X >> k)];

		if (k > 1) {
			int s = (1 << k) * fx.k, a = x % s, b = y % s, e = s / 12 + 1;

			if (a < e || b < e)
				c = plus(c, 0x0c0c0c);
			else if (a >= s - e || b >= s - e)
				c = dim(c, 218);
		}
		o[x] = c;
	}
}

static void row_puzzle(int y, u32 *o)
{
	const u8 *id = fx.id + y * fx.W, *edge = fx.edge + y * fx.W;
	int x;

	for (x = 0; x < fx.W; x++) {
		float j = sat(fx.p * (fx.n + 1) - fx.rank[id[x]]);
		u32 c;

		if (j <= 0) {
			c = 0x17150f + (hash(x, y >> 3) & 3) * 0x010101;
			o[x] = edge[x] == 128 ? c : edge[x] > 128 ? 0x0b0a07 : 0x24211a;
			continue;
		}
		c = at(x, y);
		if (fx.p < 1) {
			if (edge[x] > 128)
				c = plus(c, 0x303030);
			else if (edge[x] < 128)
				c = dim(c, 140);
		}
		o[x] = j < 1 ? plus(dim(c, 128 + (u32)(j * 128)), dim(0xffffff, (u32)((1 - j) * 60))) : c;
	}
}

static void row_plain(int y, u32 *o)
{
	const u8 *s = fx.pix + y / fx.k * fx.w;
	int x, level = (int)(fx.H * (1 - fx.p)), grey = fx.effect == FX_FILL && y < level;

	for (x = 0; x < fx.W; x++) {
		int i = s[x / fx.k];

		o[x] = grey ? (u32)(fx.lum[i] * 97 >> 8) * 0x10101 : fx.pal[i];
	}
	if (fx.effect == FX_FILL && fx.p < 1 && y >= level - 1 && y <= level + 1)
		for (x = 0; x < fx.W; x++)
			o[x] = 0xd9d9d9;
}

static void over_fireflies(void)
{
	int i, n = 26 + (int)(fx.power * 22), P = (int)(fx.p * (FULL + GROW));

	if (fx.p >= 1)
		return;
	for (i = 0; i < n; i++) {
		float life = 3.6f + rnd(i, 1) * 3.2f, a = fx.t / life + rnd(i, 2), turn = f_floor(a), k, e, X, Y, gx = 0, gy = 0, s;
		int j, go = 0;

		a -= turn;
		for (j = 0; j < 90; j++) {
			int x = hash(i * 91 + j, (u32)turn * 3 + 1) % fx.W, y = hash(i * 91 + j, (u32)turn * 3 + 2) % fx.H, d = fx.ord[y * fx.W + x] - P;

			gx = x;
			gy = y;
			if (d >= 0 && d < 90) {
				go = 1;
				break;
			}
		}
		if (!go)
			continue;
		k = f_min(1, a / .82f);
		e = k * k * (3 - 2 * k);
		s = (rnd(i, (u32)turn + 9) - .5f) * fx.W * .9f * k * (1 - k) * 4 * .5f;
		X = lerp(PORT_X, gx, e) + s + wave(fx.t * .5f + i * .37f) * 9 * fx.u * (1 - k);
		Y = lerp(fx.H + 8 * fx.u, gy, e) + wave(fx.t * .41f + i * .61f) * 9 * fx.u * (1 - k);
		if (fx.press > 0) {
			float q = fx.press * .55f * (.4f + .6f * rnd(i, 5));

			X = lerp(X, fx.tx + wave(fx.t * .6f + i * .21f) * 46 * fx.u, q);
			Y = lerp(Y, fx.ty + wave(fx.t * .53f + i * .43f) * 46 * fx.u, q);
		}
		e = a > .82f ? (1 - a) / .18f : f_min(1, a * 9);
		e *= .72f + .28f * wave(fx.t * (1.1f + rnd(i, 6)) + i);
		glow(X, Y, (a > .82f ? 34 - 16 * e : 17) * fx.u, 0xff9a30, e * .55f);
		glow(X, Y, 5.5f * fx.u, 0xfff0b8, e);
	}
	glow(PORT_X, fx.H, 90 * fx.u, 0xff9a30, .34f + .12f * wave(fx.t * .4f));
}

static void over_dawn(void)
{
	int i;
	float dark = 1 - step_(.15f, .5f, fx.p), sun = step_(.12f, .5f, fx.p) * (1 - step_(.72f, 1, fx.p));

	for (i = 0; i < 90 && dark > 0; i++) {
		float y = rnd(i, 2) * rnd(i, 3) * .62f * fx.H;

		glow(rnd(i, 1) * fx.W, y, (1.6f + 2.2f * rnd(i, 4) * rnd(i, 5)) * fx.u, 0xdfe8ff,
		     dark * (.55f + .4f * wave(fx.t * (.2f + rnd(i, 6) * .3f) + rnd(i, 7))));
	}
	if (sun > 0) {
		float y = fx.H * (1.02f - .62f * step_(.1f, 1, fx.p));

		glow(fx.W * .5f, y, 430 * fx.u, 0xff7a3c, sun * .42f);
		glow(fx.W * .5f, y, 170 * fx.u, 0xffd890, sun * .42f);
	}
}

static void line_(float x0, float y0, float x1, float y1, u32 c, float a)
{
	float dx = x1 - x0, dy = y1 - y0, len = f_max(f_abs(dx), f_abs(dy));
	int i, w = clampi((int)(1.4f * fx.u + .5f), 1, 3), j;

	for (i = 0; i < len; i++) {
		int x = (int)(x0 + dx * i / len), y = (int)(y0 + dy * i / len);

		for (j = 0; j < w; j++) {
			int X = f_abs(dx) > f_abs(dy) ? x : x + j, Y = f_abs(dx) > f_abs(dy) ? y + j : y;

			if (X >= 0 && X < fx.W && Y >= 0 && Y < fx.H)
				fx.out[Y * fx.W + X] = plus(fx.out[Y * fx.W + X], dim(c, (u32)(a * 256)));
		}
	}
}

static void over_stars(void)
{
	float end = 1 - .75f * step_(.60f, .9f, fx.p) - .25f * step_(.9f, 1, fx.p);
	int i, j;

	if (end <= 0)
		return;
	for (i = 0; i < fx.nstar; i++) {
		float on = sat((fx.p * 1.7f + .10f - rnd(i, 50)) * 9), s = 1 + 1.4f * rnd(i, 51) * rnd(i, 52);

		if (on <= 0)
			continue;
		for (j = 0; j < 2; j++) {
			int b = fx.near[i][j];
			float k = sat((fx.p * 1.7f - .06f - f_max(rnd(i, 50), rnd(b, 50))) * 7);

			if (k > 0 && b != i)
				line_(fx.sx[i], fx.sy[i], lerp(fx.sx[i], fx.sx[b], k), lerp(fx.sy[i], fx.sy[b], k), 0x86a8ff, .34f * end);
		}
		on *= end * (.75f + .25f * wave(fx.t * (.16f + .3f * rnd(i, 53)) + rnd(i, 54)));
		glow(fx.sx[i], fx.sy[i], 13 * s * fx.u, 0x4a78ff, on * .5f);
		glow(fx.sx[i], fx.sy[i], 3.6f * s * fx.u, 0xffffff, on);
	}
}

static void over_frozen(void)
{
	int i, x, y;

	if (fx.p <= .02f || fx.p >= 1)
		return;
	for (i = 0; i < 15; i++) {
		float life = 5 + rnd(i, 1) * 6, a = fx.t / life + rnd(i, 2), turn = f_floor(a), r, cx, cy, start;
		int X, Y, R;

		a -= turn;
		X = hash(i, (u32)turn * 7 + 1) % fx.W;
		for (Y = 0; Y < fx.H - 1 && fx.ord[Y * fx.W + X] > fx.p * FULL; Y += 4)
			if (Y + 4 >= fx.H)
				break;
		start = Y;
		cx = X + wave(a * 2 + i) * 4 * fx.u;
		cy = start + (a * .3f + a * a * .7f) * (fx.H - start + 40 * fx.u);
		r = (5 + 5 * rnd(i, 3)) * fx.u * f_min(1, a * 8);
		R = (int)r + 1;
		for (y = -R * 2; y <= R; y++)
			for (x = -R; x <= R; x++) {
				float w = y < 0 ? 1 + y / (2.4f * r) : 1, d;
				int px = (int)cx + x, py = (int)cy + y;
				u32 *o;

				if (w <= .05f || px < 0 || py < 0 || px >= fx.W || py >= fx.H)
					continue;
				d = (x * x) / (r * r * w * w) + (y > 0 ? y * y / (r * r) : 0);
				if (d > 1)
					continue;
				o = &fx.out[py * fx.W + px];
				*o = dim(at(px - x * 3, py - y * 4), 215 + (u32)(40 * (1 - d)));
				if (d > .72f)
					*o = dim(*o, 190);
				if (x < -r * .15f && x > -r * .55f && y < 0 && y > -r * .9f)
					*o = plus(*o, 0x90a0a8);
			}
	}
}

static void over_liquid(void)
{
	int i;

	for (i = 0; i < 26 && fx.p < 1; i++) {
		float life = 4 + rnd(i, 1) * 5, a = fx.t / life + rnd(i, 2), turn = f_floor(a), x, y, top;

		a -= turn;
		x = rnd(i, (u32)turn + 3) * fx.W + wave(a * 3 + i) * 6 * fx.u;
		top = surface(clampi((int)x, 0, fx.W - 1));
		y = lerp(fx.H + 10, top + 6 * fx.u, a);
		glow(x, y, (2.5f + 4 * rnd(i, 4)) * fx.u, 0xd8f0ff, .5f * f_min(1, (1 - a) * 12));
	}
}

static void over_puzzle(void)
{
	int i, x, y;
	float a = .5f + .5f * wave(fx.t * .4f);

	for (i = 0; i < fx.n && fx.rank[i] != (int)f_floor(fx.p * (fx.n + 1)) + 1; i++)
		;
	if (i == fx.n || fx.p >= 1)
		return;
	for (y = 0; y < fx.H; y++)
		for (x = 0; x < fx.W; x++) {
			int k = y * fx.W + x;

			if (fx.id[k] == i)
				fx.out[k] = plus(fx.out[k], dim(fx.edge[k] == 128 ? 0x40351a : 0xffd21f, (u32)(a * 180)));
		}
}

static void finale(void)
{
	float a = (fx.t - fx.full_at) / 2.2f, c;
	int x, y;

	if (fx.p < 1 || a < 0 || a > 1)
		return;
	c = lerp(-.35f, 1.35f, a);
	for (y = 0; y < fx.H; y++) {
		float mid = (1 - (float)y / fx.H) * .8f, X = (c - mid) * fx.W * 1.8f + fx.W * .2f, w = 95 * fx.u;
		int x0 = clampi((int)(X - w), 0, fx.W), x1 = clampi((int)(X + w), 0, fx.W);

		for (x = x0; x < x1; x++) {
			float v = 1 - f_abs(x - X) / w;

			fx.out[y * fx.W + x] = plus(fx.out[y * fx.W + x], dim(0xfff2cc, (u32)(v * v * 190)));
		}
	}
}

static void touch_start(void)
{
	int i, x, y, any = 0;

	if (!(fx.opts & FX_TOUCH))
		return;
	for (i = 0; i < RIPPLES; i++)
		any |= fx.t - fx.ripple[i].t < 1.6f;
	if (!any)
		return;
	for (y = 0; y < fx.h; y++)
		for (x = 0; x < fx.w; x++) {
			float dx = 0, dy = 0;

			for (i = 0; i < RIPPLES; i++) {
				float age = fx.t - fx.ripple[i].t, X, Y, d, r, v;

				if (age >= 1.6f || age < 0)
					continue;
				X = x - fx.ripple[i].x / fx.k;
				Y = y - fx.ripple[i].y / fx.k;
				r = age * fx.w * .62f;
				d = X * X + Y * Y;
				v = fx.w * .11f;
				if (d > (r + v) * (r + v) || (r > v && d < (r - v) * (r - v)) || d < 1)
					continue;
				d = root_(d);
				v = wave((d - r) / v * .5f) * (1 - f_abs(d - r) / v) * (1 - age / 1.6f) * fx.w * .034f;
				dx += X / d * v;
				dy += Y / d * v;
			}
			fx.warp[y * fx.w + x] = fx.pix[clampi(y + (int)dy, 0, fx.h - 1) * fx.w + clampi(x + (int)dx, 0, fx.w - 1)];
		}
	fx.pix = fx.warp;
}

static void fx_rows(int y0, int y1)
{
	static void (*const row[FX_COUNT])(int, u32 *) = {
		row_plain, row_plain, row_fireflies, row_dawn, row_kintsugi, row_frozen,
		row_ink, row_stars, row_memory, row_liquid, row_wake, row_puzzle, row_plain,
	};

	for (; y0 < y1; y0++)
		row[fx.effect](y0, fx.out + (unsigned long)y0 * fx.W);
}

#ifdef FX_THREADS
static void fx_all_rows(void);
#else
static void fx_all_rows(void) { fx_rows(0, fx.H); }
#endif

unsigned long fx_need(int w, int h)
{
	int k = w >= 600 ? 1 : (600 + w - 1) / w;
	unsigned long n = (unsigned long)w * k * h * k, s = (unsigned long)w * h;

	if (w < 16 || h < 16 || w * k > 1200 || h * k > 2400)
		return 0;
	return n * 4 + n * 2 + n * 3 + s * 4 * 3 / 2 + 4096 + s + 64;
}

void fx_init(void *mem, int w, int h, int effect, int opts, const u8 *pix, const u32 *pal)
{
	unsigned long n;
	u8 *m = mem;
	int i;

	fx.effect = effect;
	fx.opts = opts;
	fx.w = w;
	fx.h = h;
	fx.k = w >= 600 ? 1 : (600 + w - 1) / w;
	fx.W = w * fx.k;
	fx.H = h * fx.k;
	fx.u = fx.W / 600.f;
	fx.pix = pix;
	for (i = 0; i < 256; i++) {
		fx.pal[i] = pal[i] & 0xffffff;
		fx.lum[i] = luma(pal[i]);
	}
	n = (unsigned long)fx.W * fx.H;
	fx.out = (u32 *)m; m += n * 4;
	fx.mip = (u32 *)m; m += (unsigned long)w * h * 4 * 3 / 2 + 4096;
	fx.ord = (u16 *)m; m += n * 2;
	fx.id = m; m += n;
	fx.edge = m; m += n;
	fx.noise = m; m += n;
	fx.warp = m;
	fx.p = 0;
	fx.press = 0;
	fx.down = 0;
	fx.full_at = -9;
	for (i = 0; i < RIPPLES; i++)
		fx.ripple[i].t = -9;

	if (effect == FX_FIREFLIES || effect == FX_FROZEN || effect == FX_INK)
		make_field();
	if (effect == FX_FROZEN || effect == FX_INK || effect == FX_STARS || effect == FX_MEMORY)
		make_noise();
	if (effect == FX_KINTSUGI)
		make_shards();
	if (effect == FX_PUZZLE)
		make_pieces();
	if (effect == FX_STARS)
		make_stars();
}

void fx_draw(const u8 *pix, const u32 *pal, float p, float t, float power, int down, float x, float y)
{
	float dt = f_min(.2f, f_max(0, t - fx.t)), b = 256;
	int i;

	if (p >= 1 && fx.p < 1)
		fx.full_at = t;
	fx.p = sat(p);
	fx.t = t;
	fx.power = sat(power);
	fx.pix = pix;
	if (fx.opts & FX_BREATHE) {
		float slow = wave(t * .22f), quick = wave(t * .44f);

		b = 236 + 20 * lerp(slow, quick, fx.power);
	}
	for (i = 0; i < 256; i++) {
		fx.pal[i] = dim(pal[i] & 0xffffff, (u32)b);
		fx.lum[i] = luma(fx.pal[i]);
	}
	if (fx.opts & FX_TOUCH) {
		float ox = fx.tx, oy = fx.ty;

		fx.tx = x * fx.W;
		fx.ty = y * fx.H;
		if (down && (!fx.down || (f_abs(fx.tx - ox) + f_abs(fx.ty - oy) > 6 * fx.u && t - fx.ripple[fx.rip].t > .22f))) {
			fx.rip = (fx.rip + 1) % RIPPLES;
			fx.ripple[fx.rip].x = fx.tx;
			fx.ripple[fx.rip].y = fx.ty;
			fx.ripple[fx.rip].t = t;
		}
		fx.down = down;
		fx.press = sat(fx.press + (down ? dt * 3 : -dt * .7f));
	}
	touch_start();

	if (fx.effect == FX_MEMORY)
		memory_start();
	if (fx.effect == FX_WAKE)
		wake_start();
	if (fx.effect == FX_LIQUID)
		for (i = 0; i < fx.W; i++)
			top[i] = surface(i);
	fx_all_rows();

	switch (fx.effect) {
	case FX_FIREFLIES: over_fireflies(); break;
	case FX_DAWN: over_dawn(); break;
	case FX_STARS: over_stars(); break;
	case FX_FROZEN: over_frozen(); break;
	case FX_LIQUID: over_liquid(); break;
	case FX_PUZZLE: over_puzzle(); break;
	}
	if (fx.effect > FX_FILL)
		finale();
}

int fx_story(float p, float t, int loop)
{
	int end = (int)(sat(p) * (loop - 1) + .5f), back = clampi(loop / 16, 2, 10);

	return clampi(end - (int)(back * (.5f - .5f * wave(t * .16f + .25f)) + .5f), 0, loop - 1);
}

#ifdef __wasm__
extern u8 __heap_base;

u8 *web_start(int w, int h)
{
	unsigned long need = fx_need(w, h) + (unsigned long)w * h + 1040, have, i;
	u8 *m = (u8 *)(((unsigned long)&__heap_base + 15) & ~15ul);

	have = __builtin_wasm_memory_size(0) * 65536;
	if ((unsigned long)m + need > have && __builtin_wasm_memory_grow(0, ((unsigned long)m + need - have) / 65536 + 1) == (unsigned long)-1)
		return 0;
	for (i = 0; i < need; i++)
		m[i] = 0;
	return m;
}

void web_init(u8 *m, int w, int h, int effect, int opts)
{
	fx_init(m + 1024 + (((unsigned long)w * h + 15) & ~15ul), w, h, effect, opts, m + 1024, (u32 *)m);
}

u32 *web_draw(u8 *m, float p, float t, float power, int down, float x, float y)
{
	int i, n = fx.W * fx.H;

	fx_draw(m + 1024, (u32 *)m, p, t, power, down, x, y);
	for (i = 0; i < n; i++) {
		u32 c = fx.out[i];

		fx.out[i] = 0xff000000 | (c & 0xff) << 16 | (c & 0xff00) | c >> 16;
	}
	return fx.out;
}
int web_scale(void) { return fx.k; }

void *memset(void *d, int c, unsigned long n)
{
	volatile u8 *p = d;

	while (n--)
		*p++ = c;
	return d;
}
void *memcpy(void *d, const void *s, unsigned long n)
{
	volatile u8 *p = d;
	const u8 *q = s;

	while (n--)
		*p++ = *q++;
	return d;
}
#endif
