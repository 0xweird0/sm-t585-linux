/* SPDX-License-Identifier: GPL-2.0-only */
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef UI_LOGO
#include "logo-glyphs.h"
#endif

#define UI_WALLPAPER	"/etc/wallpaper"
#define UI_OWN		"/mnt/data/linux/wallpaper"
#define UI_LINK		"github.com/0xweird0/"

/* The first one is the picture as it is, the others color it */
static const struct theme {
	const char *name;
	uint32_t line, tint, ink;
} themes[] = {
	{ "forest", 0x0093ad6c, 0x001a221b, 0x00141716 },
	{ "ocean",  0x006fa8dc, 0x00182230, 0x0012161c },
	{ "violet", 0x00b294e0, 0x00211b2e, 0x0017141c },
	{ "amber",  0x00e0a850, 0x002a2116, 0x001a1612 },
	{ "rose",   0x00e08a9c, 0x002c1b20, 0x001b1416 },
	{ "grey",   0x00b4bab8, 0x001f2121, 0x00151616 },
};
#define THEMES	((int)(sizeof(themes) / sizeof(themes[0])))
static int theme;
#define C_LINE	(themes[theme].line)
#define C_TINT	(themes[theme].tint)
#define C_INK	(themes[theme].ink)
#define C_TEXT	0x00e4e8e1
#define C_DIM	0x00a9b1a6
#define C_DARK	0x0010140d
#define C_WARN	0x00a83232

#define BORDER	4
#define RADIUS	18
#define SHADOW	36
#define PAD	48
#define BAR_H	76

struct rect {
	int x, y, w, h;
};

static int W, H;
static uint32_t *fb, *back;
static uint32_t *wall, *glass, *panel;
static size_t fb_len, stride;
static struct rect clip;

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static inline int inside(struct rect r, int x, int y)
{
	return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static struct rect cross(struct rect a, struct rect b)
{
	struct rect r = { imax(a.x, b.x), imax(a.y, b.y), 0, 0 };

	r.w = imax(0, imin(a.x + a.w, b.x + b.w) - r.x);
	r.h = imax(0, imin(a.y + a.h, b.y + b.h) - r.y);
	return r;
}

static struct rect join(struct rect a, struct rect b)
{
	struct rect r = { imin(a.x, b.x), imin(a.y, b.y), 0, 0 };

	if (!a.w || !a.h)
		return b;
	if (!b.w || !b.h)
		return a;
	r.w = imax(a.x + a.w, b.x + b.w) - r.x;
	r.h = imax(a.y + a.h, b.y + b.h) - r.y;
	return r;
}

static struct rect grow(struct rect r, int n)
{
	return (struct rect){ r.x - n, r.y - n, r.w + 2 * n, r.h + 2 * n };
}

static long long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static inline uint32_t mix(uint32_t a, uint32_t b, unsigned k)
{
	uint32_t rb = ((a & 0xff00ff) * (256 - k) + (b & 0xff00ff) * k) >> 8;
	uint32_t g = ((a & 0x00ff00) * (256 - k) + (b & 0x00ff00) * k) >> 8;

	return (rb & 0xff00ff) | (g & 0x00ff00);
}

static uint8_t *unplane(const uint8_t *s, int w, int h, int step)
{
	uint8_t *q = malloc((size_t)w * h);
	int x, y;

	for (y = 0; q && y < h; y++)
		for (x = 0; x < w; x++) {
			int up, left;

			left = x ? q[y * w + x - 1] : y ? q[(y - 1) * w] : 0;
			up = y ? q[(y - 1) * w + x] : left;
			q[y * w + x] = *s++ + (left + up) / 2;
		}
	for (x = 0; q && x < w * h; x++)
		q[x] = imin(255, q[x] * step);
	return q;
}

static inline int sample(const uint8_t *p, int w, int h, int x, int y)
{
	int x0 = clamp(x >> 8, 0, w - 1), y0 = clamp(y >> 8, 0, h - 1);
	int x1 = imin(x0 + 1, w - 1), y1 = imin(y0 + 1, h - 1);
	int fx = x < 0 ? 0 : x & 255, fy = y < 0 ? 0 : y & 255;
	int a = p[y0 * w + x0] * (256 - fx) + p[y0 * w + x1] * fx;
	int b = p[y1 * w + x0] * (256 - fx) + p[y1 * w + x1] * fx;

	return (a * (256 - fy) + b * fy) >> 16;
}

static int load_wallpaper(const char *path)
{
	const uint8_t *m;
	uint8_t *l = NULL, *cb = NULL, *cr = NULL;
	struct stat st;
	int fd = open(path, O_RDONLY | O_CLOEXEC), w, h, step, x, y, ret = -1;

	if (fd < 0)
		return -1;
	if (fstat(fd, &st) || st.st_size < 16) {
		close(fd);
		return -1;
	}
	m = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (m == MAP_FAILED)
		return -1;
	w = m[8] | m[9] << 8;
	h = m[10] | m[11] << 8;
	step = m[12] | m[13] << 8;
	if (memcmp(m, "T585WP1", 8) || w < 8 || h < 8 || w > 4096 || h > 4096 ||
	    st.st_size != 16 + (off_t)w * h + 2 * (off_t)(w / 8) * (h / 8))
		goto out;
	l = unplane(m + 16, w, h, step);
	cb = unplane(m + 16 + w * h, w / 8, h / 8, 1);
	cr = unplane(m + 16 + w * h + (w / 8) * (h / 8), w / 8, h / 8, 1);
	if (!l || !cb || !cr)
		goto out;
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++) {
			int px = (int)((long long)x * w * 256 / W), py = (int)((long long)y * h * 256 / H);
			int v = w == W && h == H ? l[y * w + x] : sample(l, w, h, px, py);
			int b = sample(cb, w / 8, h / 8, px / 8 - 112, py / 8 - 112) - 128;
			int r = sample(cr, w / 8, h / 8, px / 8 - 112, py / 8 - 112) - 128;

			wall[y * W + x] = (uint32_t)clamp(v + (r * 359 >> 8), 0, 255) << 16 |
				(uint32_t)clamp(v - ((b * 88 + r * 183) >> 8), 0, 255) << 8 |
				(uint32_t)clamp(v + (b * 454 >> 8), 0, 255);
		}
	ret = 0;
out:
	free(l);
	free(cb);
	free(cr);
	munmap((void *)m, st.st_size);
	return ret;
}

static void box_line(const uint8_t *s, uint8_t *d, int n, int step, int r)
{
	int i, sum = 0;

	for (i = -r; i <= r; i++)
		sum += s[clamp(i, 0, n - 1) * step];
	for (i = 0; i < n; i++) {
		d[i * step] = sum / (2 * r + 1);
		sum += s[imin(i + r + 1, n - 1) * step] - s[imax(i - r, 0) * step];
	}
}

static int make_glass(void)
{
	static const uint8_t bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
	int w = W / 4, h = H / 4, n = w * h, x, y, c, i;
	uint8_t *p = malloc(n * 4);

	if (!p)
		return -1;
	for (c = 0; c < 3; c++) {
		uint8_t *q = p + n * c, *t = p + n * 3;

		for (y = 0; y < h; y++)
			for (x = 0; x < w; x++) {
				int s = 0;

				for (i = 0; i < 16; i++)
					s += wall[(y * 4 + i / 4) * W + x * 4 + i % 4] >> (16 - 8 * c) & 255;
				q[y * w + x] = s >> 4;
			}
		for (i = 0; i < 3; i++) {
			for (y = 0; y < h; y++)
				box_line(q + y * w, t + y * w, w, 1, 5);
			for (x = 0; x < w; x++)
				box_line(t + x, q + x, h, w, 5);
		}
	}
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++) {
			int v[3], grey, d = bayer[(y & 3) * 4 + (x & 3)];
			uint32_t g = 0;

			for (c = 0; c < 3; c++)
				v[c] = sample(p + n * c, w, h, x * 64 - 96, y * 64 - 96);
			grey = (v[0] * 54 + v[1] * 183 + v[2] * 19) >> 8;
			for (c = 0; c < 3; c++) {
				int full = clamp(grey + (v[c] - grey) * 5 / 4, 0, 255);
				int tint = C_TINT >> (16 - 8 * c) & 255;

				g = g << 8 | (uint32_t)((full * 97 + tint * 159 + d * 16) >> 8);
			}
			glass[y * W + x] = g;
			panel[y * W + x] = mix(g, C_INK, 210);
		}
	free(p);
	return 0;
}

static int ui_open(void)
{
	struct fb_var_screeninfo v;
	struct fb_fix_screeninfo f;
	int fd;
	size_t n;

#ifdef TESTING
	W = 1200;
	H = 1920;
	stride = W;
	fb_len = (size_t)W * H * 4;
	fd = open(getenv("TEST_FB"), O_RDWR | O_CREAT, 0644);
	if (fd < 0 || ftruncate(fd, fb_len))
		return -1;
	(void)v;
	(void)f;
#else
	fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return -1;
	if (ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f) ||
	    v.bits_per_pixel != 32) {
		close(fd);
		return -1;
	}
	W = v.xres;
	H = v.yres;
	stride = f.line_length / 4;
	fb_len = (size_t)f.line_length * H;
#endif
	fb = mmap(NULL, fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	close(fd);
	if (fb == MAP_FAILED)
		return -1;
	n = (size_t)W * H;
	back = malloc(n * 4 * 4);
	if (!back)
		return -1;
	wall = back + n;
	glass = wall + n;
	panel = glass + n;
	clip = (struct rect){ 0, 0, W, H };
	return 0;
}

static void ui_theme(const char *name)
{
	int i;

	for (i = 0; i < THEMES; i++)
		if (!strcmp(themes[i].name, name))
			theme = i;
}

static int ui_backdrop(void)
{
	const char *path = UI_WALLPAPER, *own = UI_OWN;
	int x, y;

#ifdef TESTING
	if (getenv("TEST_WALL"))
		path = getenv("TEST_WALL");
	if (getenv("TEST_OWN"))
		own = getenv("TEST_OWN");
#endif
	if (load_wallpaper(own) && load_wallpaper(path))
		for (y = 0; y < H; y++)
			for (x = 0; x < W; x++)
				wall[y * W + x] = mix(0x00203024, 0x00080d09, y * 256 / H);
	for (x = 0; theme && x < W * H; x++) {
		uint32_t c = wall[x];

		wall[x] = mix(0, C_LINE, ((c >> 16 & 255) * 54 + (c >> 8 & 255) * 183 + (c & 255) * 19) >> 8);
	}
	return make_glass();
}

static void ui_flush(struct rect r)
{
	int y;

	r = cross(r, (struct rect){ 0, 0, W, H });
	for (y = r.y; y < r.y + r.h; y++)
		memcpy(fb + y * stride + r.x, back + (size_t)y * W + r.x, r.w * 4);
}

static void lay(const uint32_t *layer, struct rect r)
{
	int y;

	r = cross(r, clip);
	for (y = r.y; r.w && y < r.y + r.h; y++)
		memcpy(back + (size_t)y * W + r.x, layer + (size_t)y * W + r.x, r.w * 4);
}

static void fill(struct rect r, uint32_t c)
{
	int x, y;

	r = cross(r, clip);
	for (y = r.y; y < r.y + r.h; y++) {
		uint32_t *d = back + (size_t)y * W + r.x;

		for (x = 0; x < r.w; x++)
			d[x] = c;
	}
}

static void outline(struct rect r, int t, uint32_t c)
{
	fill((struct rect){ r.x, r.y, r.w, t }, c);
	fill((struct rect){ r.x, r.y + r.h - t, r.w, t }, c);
	fill((struct rect){ r.x, r.y, t, r.h }, c);
	fill((struct rect){ r.x + r.w - t, r.y, t, r.h }, c);
}

static void draw_box(struct rect r, uint32_t line)
{
	lay(panel, r);
	outline(r, 2, line);
}

enum font { F_SMALL, F_TERM, F_ROW, F_BOLD, F_KEY };

#define FIRST_CHAR 27
#define CHARS	100
#define S_UP	"\x1b"
#define S_DOWN	"\x1c"
#define S_LEFT	"\x1d"
#define S_RIGHT	"\x1e"
#define S_CROSS	"\x1f"

__asm__(".section .rodata\n"
	"ui_fonts: .incbin \"" UI_DIR "/fonts.bin\"\n"
	".previous\n");
extern const uint8_t ui_fonts[] __asm__("ui_fonts");

static const uint8_t font_w[] = { 15, 16, 18, 18, 20 };

static void glyph(enum font f, int x, int y, unsigned char ch, uint32_t color)
{
	int w = font_w[f], h = w * 2, line = (w + 1) / 2, i, j;
	const uint8_t *g = ui_fonts;
	struct rect r = cross((struct rect){ x, y, w, h }, clip);

	if (ch < FIRST_CHAR || ch > 126)
		ch = '?';
	for (i = 0; i < (int)f; i++)
		g += CHARS * ((font_w[i] + 1) / 2) * font_w[i] * 2;
	g += (ch - FIRST_CHAR) * line * h;
	for (j = r.y; j < r.y + r.h; j++) {
		const uint8_t *s = g + (j - y) * line;
		uint32_t *d = back + (size_t)j * W;

		for (i = r.x; i < r.x + r.w; i++) {
			int k = i - x, a = k & 1 ? s[k / 2] & 15 : s[k / 2] >> 4;

			if (a)
				d[i] = a == 15 ? color : mix(d[i], color, a * 17);
		}
	}
}

static void text(enum font f, int x, int y, const char *s, uint32_t color)
{
	for (; *s; s++, x += font_w[f])
		glyph(f, x, y, (unsigned char)*s, color);
}

static int text_w(enum font f, const char *s)
{
	return (int)strlen(s) * font_w[f];
}

static void text_in(enum font f, struct rect r, const char *s, uint32_t color)
{
	text(f, r.x + (r.w - text_w(f, s)) / 2, r.y + (r.h - font_w[f] * 2) / 2, s, color);
}

static int isqrt(int v)
{
	int r = 0, b = 1 << 14;

	for (; b; b >>= 1)
		if ((r + b) * (r + b) <= v)
			r += b;
	return r;
}

static int outside(struct rect r, int rad, int x, int y)
{
	int dx = imax(imax(r.x + rad - x, x - (r.x + r.w - 1 - rad)), 0);
	int dy = imax(imax(r.y + rad - y, y - (r.y + r.h - 1 - rad)), 0);

	return isqrt((dx * dx + dy * dy) * 256) - rad * 16;
}

static void draw_window(struct rect r)
{
	struct rect in = { r.x + RADIUS, r.y + BORDER, r.w - 2 * RADIUS, r.h - 2 * BORDER };
	struct rect mid = { r.x + BORDER, r.y + RADIUS, r.w - 2 * BORDER, r.h - 2 * RADIUS };
	struct rect all = cross(grow(r, SHADOW), clip);
	int x, y;

	for (y = all.y; y < all.y + all.h; y++) {
		uint32_t *d = back + (size_t)y * W;

		for (x = all.x; x < all.x + all.w; x++) {
			int o, k;

			if (inside(mid, x, y)) {
				x = mid.x + mid.w - 1;
				continue;
			}
			if (inside(in, x, y)) {
				x = in.x + in.w - 1;
				continue;
			}
			o = outside(r, RADIUS, x, y);
			if (o >= 16) {
				k = SHADOW * 16 - o;
				if (k > 0)
					d[x] = mix(d[x], 0, k * k / (SHADOW * SHADOW * 2));
				continue;
			}
			if (o > 0)
				d[x] = mix(C_LINE, d[x], o * 16);
			else if (o > -(BORDER - 1) * 16)
				d[x] = C_LINE;
			else
				d[x] = mix(C_LINE, glass[(size_t)y * W + x],
					   clamp((-o - (BORDER - 1) * 16) * 16, 0, 256));
		}
	}
	lay(glass, in);
	lay(glass, mid);
}

static struct rect bar_button(struct rect win, int i)
{
	return (struct rect){ win.x + win.w - 28 - 56 * (i + 1), win.y + BORDER, 56, BAR_H - BORDER };
}

static void draw_min(struct rect r)
{
	fill((struct rect){ r.x + r.w / 2 - 10, r.y + r.h / 2 + 4, 20, 3 }, C_TEXT);
}

static void draw_max(struct rect r)
{
	outline((struct rect){ r.x + r.w / 2 - 10, r.y + r.h / 2 - 10, 20, 20 }, 3, C_TEXT);
}

#ifdef UI_LOGO

#define LOGO_MAX	16
#define FLAKES		95

static struct {
	char word[LOGO_MAX + 1];
	int zoom, w, h;
	int y;
	int8_t *shade;
	int16_t *top;
	float *lie;
	struct flake {
		float x, y, v, sway;
		uint8_t near, green, alpha;
	} f[FLAKES];
	int flakes;
	float t;
	uint32_t seed;
} logo;

static float rnd(void)
{
	logo.seed = logo.seed * 1664525u + 1013904223u;
	return (logo.seed >> 8) / 16777216.f;
}

static struct flake new_flake(float y)
{
	struct flake f = { .x = rnd() * logo.w, .y = y, .sway = rnd() * 6 };

	f.near = rnd() < .45f;
	f.v = f.near ? 5 + rnd() * 4 : 2 + rnd() * 2.5f;
	f.alpha = f.near ? 166 + rnd() * 89 : 51 + rnd() * 77;
	f.green = rnd() < .25f;
	return f;
}

static int glyph_w(char c)
{
	int i, w = 0;

	for (i = 0; i < 7; i++)
		w = imax(w, logo_glyph[(int)c][i][0] + logo_glyph[(int)c][i][2]);
	return w ? w + 2 : 5;
}

static void logo_cut(int x, int y)
{
	if (x >= 0 && x < logo.w && y >= 0 && y < logo.h)
		logo.shade[y * logo.w + x] = 0;
}

static int logo_init(const char *word, int bw, int bh)
{
	int n = 0, all = -2, x, i, j, k;
	const char *p;

	for (p = word; *p && n < LOGO_MAX; p++)
		if (*p == ' ' || (*p > 0 && logo_glyph[(int)*p][0][2]))
			logo.word[n++] = *p;
	while (n && logo.word[n - 1] == ' ')
		n--;
	logo.word[n] = 0;
	if (!n)
		strcpy(logo.word, "0xWeird0");
	for (p = logo.word; *p; p++)
		all += glyph_w(*p);
	logo.zoom = imax(3, imin(bw * 4 / 5 / all, bh * 46 / 100 / 12));
	logo.w = bw / logo.zoom;
	logo.h = bh / logo.zoom;
	logo.y = logo.h * 2 / 5 - 6;
	logo.shade = calloc(logo.w, logo.h);
	logo.top = malloc(logo.w * sizeof(*logo.top));
	logo.lie = calloc(logo.w, sizeof(*logo.lie));
	if (!logo.shade || !logo.top || !logo.lie)
		return -1;
	x = (logo.w - all) / 2;
	for (p = logo.word; *p; x += glyph_w(*p), p++) {
		int w = glyph_w(*p) - 3;

		for (i = 0; i < 7; i++) {
			const signed char *b = logo_glyph[(int)*p][i];

			for (j = b[1]; j < b[1] + b[3]; j++)
				for (k = x + b[0]; k < x + b[0] + b[2]; k++)
					if (k >= 0 && k < logo.w && logo.y + j >= 0 && logo.y + j < logo.h)
						logo.shade[(logo.y + j) * logo.w + k] = 1 + imin(6, j * 7 / 12);
		}
		if (strchr("ACGOQS02345689aceos", *p)) {
			i = logo.y + (*p >= 'a' ? 4 : 0);
			logo_cut(x, i);
			logo_cut(x + w, i);
			logo_cut(x, logo.y + 11);
			logo_cut(x + w, logo.y + 11);
		}
	}
	for (x = 0; x < logo.w; x++) {
		for (j = 0; j < logo.h && !logo.shade[j * logo.w + x]; j++)
			;
		logo.top[x] = j < logo.h ? j : -1;
	}
	logo.seed = (uint32_t)now_ms() | 1;
	logo.flakes = imin(FLAKES, logo.w * logo.h / 26);
	for (i = 0; i < logo.flakes; i++)
		logo.f[i] = new_flake(rnd() * logo.h);
	return 0;
}

static float swing(float x)
{
	x -= (int)x;
	return x < .5f ? 16 * x * (.5f - x) : -16 * (x - .5f) * (1 - x);
}

static void logo_step(float dt)
{
	int i;

	logo.t += dt;
	for (i = 0; i < logo.flakes; i++) {
		struct flake *f = &logo.f[i];
		int x, y, t;

		f->y += f->v * dt;
		f->x += swing(logo.t * .21f + f->sway) * dt * 1.6f;
		if (f->x < 0)
			f->x += logo.w;
		if (f->x >= logo.w)
			f->x -= logo.w;
		x = clamp((int)f->x, 0, logo.w - 1);
		y = (int)f->y;
		t = logo.top[x];
		if (f->near && t >= 0 && y >= t - 1 - (int)logo.lie[x] && y <= t + 1) {
			if (logo.lie[x] < 2.4f)
				logo.lie[x] += 1;
			*f = new_flake(-1);
		} else if (y >= logo.h) {
			*f = new_flake(-1);
		}
	}
	for (i = 0; i < logo.w; i++)
		logo.lie[i] = logo.lie[i] > dt * .045f ? logo.lie[i] - dt * .045f : 0;
}

static void draw_logo(struct rect box)
{
	static const uint32_t shades[] = { 0xf1f3ef, 0xe2e6e1, 0xccd2cd, 0xa6b0ab, 0x7b8782, 0x56625c, 0x3b4540 };
	struct rect at = { 0, 0, logo.zoom, logo.zoom }, link = box, old = clip;
	int i, x, y, x0 = box.x + (box.w - logo.w * logo.zoom) / 2;

	draw_box(box, mix(C_INK, C_LINE, 218));
	link.y += box.h - 74;
	link.h = 48;
	clip = cross(old, grow(box, -2));
	for (i = 0; i < logo.flakes; i++) {
		const struct flake *f = &logo.f[i];

		x = (int)f->x;
		y = (int)f->y;
		at.x = x0 + x * logo.zoom;
		at.y = box.y + y * logo.zoom;
		if (y < 0 || y >= logo.h || x >= logo.w || logo.shade[y * logo.w + x] ||
		    (at.y + logo.zoom > link.y && abs(2 * x - logo.w) < logo.w * 54 / 100))
			continue;
		fill(at, mix(C_INK, f->green ? C_LINE : 0xe6ece8, f->alpha));
	}
	for (y = 0; y < logo.h; y++)
		for (x = 0; x < logo.w; x++) {
			at.x = x0 + x * logo.zoom;
			at.y = box.y + y * logo.zoom;
			if (logo.shade[y * logo.w + x])
				fill(at, shades[logo.shade[y * logo.w + x] - 1]);
			else if (logo.top[x] > y && y >= logo.top[x] - (int)logo.lie[x])
				fill(at, 0xffffff);
		}
	text_in(F_TERM, link, UI_LINK, C_TEXT);
	clip = old;
}
#endif
