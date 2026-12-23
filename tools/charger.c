// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#include "font16x32.h"
#define FX_THREADS
#include "../animation-maker/fx.c"

#define MAX_THEMES	64
#define PER_PAGE	12
#define COLS		4
#define GLYPHS		11
#define SCREEN_ON_MS	30000
#define HOLD_MS		1200

#define C_BG		0x00090d12
#define C_CARD		0x00151c24
#define C_ON		0x003ddc97
#define C_TEXT		0x00ffffff
#define C_GO		0x001f8a5f
#define C_DIM		0x008b9aa8

struct header {
	char magic[8];
	char name[24];
	uint32_t w, h, zoom, fps, stages, loop, color, flags;
	uint32_t pal[256];
};
#define F_LEFT		1
#define F_PERCENT	2
#define F_FILL		4
#define F_EFFECT(f)	((f) >> 8 & 255)
#define F_BREATHE	(1 << 16)
#define F_TOUCH		(1 << 17)
#define F_SPEED		(1 << 18)

struct stage {
	int32_t pct, x, y;
};

struct theme {
	char file[64];
	const uint8_t *map;
	size_t len;
	const struct header *h;
	const struct stage *stage;
	uint32_t gh;
	const uint32_t *gw;
	const uint8_t *glyph[GLYPHS];
	const uint32_t *offs;
	uint8_t *pix;
	uint8_t *tmp;
	int cur_stage, cur_frame;
};

static char root[256] = "/mnt/data/linux/charging";
static struct theme themes[MAX_THEMES];
static int nthemes;

static uint32_t *fb, *back;
static size_t fb_len;
static int W, H, stride;

static struct pollfd in[16];
static int nin;

static int tx, ty, finger, dragged, sliding;

static long long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static int unlz4(const uint8_t *s, size_t slen, uint8_t *d, size_t dlen)
{
	const uint8_t *se = s + slen;
	uint8_t *d0 = d, *de = d + dlen;

	while (s < se) {
		unsigned tok = *s++, b;
		size_t n = tok >> 4, off;

		if (n == 15)
			do {
				if (s >= se)
					return -1;
				b = *s++;
				n += b;
			} while (b == 255);
		if (n > (size_t)(se - s) || n > (size_t)(de - d))
			return -1;
		memcpy(d, s, n);
		s += n;
		d += n;
		if (s == se)
			break;
		if (se - s < 2)
			return -1;
		off = s[0] | s[1] << 8;
		s += 2;
		if (!off || off > (size_t)(d - d0))
			return -1;
		n = tok & 15;
		if (n == 15)
			do {
				if (s >= se)
					return -1;
				b = *s++;
				n += b;
			} while (b == 255);
		n += 4;
		if (n > (size_t)(de - d))
			return -1;
		if (off >= n) {
			memcpy(d, d - off, n);
			d += n;
		} else if (off == 1) {
			memset(d, d[-1], n);
			d += n;
		} else {
			for (; n; n--, d++)
				*d = d[-(long)off];
		}
	}
	return d == de ? 0 : -1;
}

static int theme_open(struct theme *t)
{
	const struct header *h;
	char path[400];
	struct stat st;
	size_t pos, frames;
	int fd, i;

	snprintf(path, sizeof(path), "%s/%s", root, t->file);
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	if (fstat(fd, &st) || st.st_size < (off_t)sizeof(*h)) {
		close(fd);
		return -1;
	}
	t->len = st.st_size;
	t->map = mmap(NULL, t->len, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (t->map == MAP_FAILED)
		return -1;

	h = t->h = (const void *)t->map;
	if (memcmp(h->magic, "GTXCHG1", 8) || !h->w || !h->h || !h->zoom ||
	    h->w > 4096 || h->h > 4096 || h->zoom > 64 || !h->fps ||
	    h->fps > 60 || !h->stages || h->stages > 101 || !h->loop ||
	    h->loop > 1000 || h->name[23])
		goto bad;

	pos = sizeof(*h);
	t->stage = (const void *)(t->map + pos);
	pos += h->stages * sizeof(struct stage);
	if (pos + 4 + GLYPHS * 4 > t->len)
		goto bad;
	t->gh = *(const uint32_t *)(t->map + pos);
	t->gw = (const void *)(t->map + pos + 4);
	pos += 4 + GLYPHS * 4;
	if (t->gh > 1024)
		goto bad;
	for (i = 0; i < GLYPHS; i++) {
		if (t->gw[i] > 1024 || pos + t->gw[i] * t->gh > t->len)
			goto bad;
		t->glyph[i] = t->map + pos;
		pos += t->gw[i] * t->gh;
	}
	pos = (pos + 3) & ~3UL;
	frames = (size_t)h->stages * h->loop;
	if (pos + (frames + 1) * 4 > t->len)
		goto bad;
	t->offs = (const void *)(t->map + pos);
	for (i = 0; i < (int)frames; i++)
		if (t->offs[i] > t->offs[i + 1] || t->offs[i + 1] > t->len)
			goto bad;

	t->pix = calloc(1, h->w * h->h);
	t->tmp = malloc(h->w * h->h);
	t->cur_stage = -1;
	if (t->pix && t->tmp)
		return 0;
bad:
	munmap((void *)t->map, t->len);
	free(t->pix);
	free(t->tmp);
	return -1;
}

static int theme_next(struct theme *t, int stage)
{
	size_t i, n = t->h->w * t->h->h, k;
	int frame = 0;

	if (stage == t->cur_stage)
		frame = (t->cur_frame + 1) % t->h->loop;
	k = (size_t)stage * t->h->loop + frame;
	if (unlz4(t->map + t->offs[k], t->offs[k + 1] - t->offs[k],
		  frame ? t->tmp : t->pix, n)) {
		t->cur_stage = -1;
		return -1;
	}
	if (frame)
		for (i = 0; i < n; i++)
			t->pix[i] ^= t->tmp[i];
	t->cur_stage = stage;
	t->cur_frame = frame;
	return 0;
}

static int theme_towards(struct theme *t, int want)
{
	size_t i, n = t->h->w * t->h->h;
	int k;

	if (t->cur_stage != 0)
		return theme_next(t, 0);
	if (want == t->cur_frame)
		return 0;
	k = want > t->cur_frame ? t->cur_frame + 1 : t->cur_frame;
	if (unlz4(t->map + t->offs[k], t->offs[k + 1] - t->offs[k], t->tmp, n))
		return -1;
	for (i = 0; i < n; i++)
		t->pix[i] ^= t->tmp[i];
	t->cur_frame += want > t->cur_frame ? 1 : -1;
	return 0;
}

static int theme_stage(const struct theme *t, int pct)
{
	int i, s = 0;

	for (i = 0; i < (int)t->h->stages; i++)
		if (t->stage[i].pct <= pct)
			s = i;
	return s;
}

static int by_name(const void *a, const void *b)
{
	return strcmp(((const struct theme *)a)->h->name,
		      ((const struct theme *)b)->h->name);
}

static void find_themes(void)
{
	struct dirent *e;
	DIR *d = opendir(root);

	while (d && nthemes < MAX_THEMES && (e = readdir(d))) {
		struct theme *t = &themes[nthemes];
		size_t n = strlen(e->d_name);

		if (n < 6 || n >= sizeof(t->file) ||
		    strcmp(e->d_name + n - 5, ".anim"))
			continue;
		memset(t, 0, sizeof(*t));
		strcpy(t->file, e->d_name);
		if (!theme_open(t))
			nthemes++;
		else
			fprintf(stderr, "charger: bad theme %s\n", e->d_name);
	}
	if (d)
		closedir(d);
	qsort(themes, nthemes, sizeof(themes[0]), by_name);
}

static int chosen(void)
{
	char path[300], name[64] = "";
	FILE *f;
	int i;

	snprintf(path, sizeof(path), "%s/theme", root);
	f = fopen(path, "r");
	if (f) {
		if (!fgets(name, sizeof(name), f))
			name[0] = 0;
		name[strcspn(name, "\r\n")] = 0;
		fclose(f);
	}
	for (i = 0; i < nthemes; i++)
		if (!strcmp(themes[i].file, name))
			return i;
	return 0;
}

static int store(int i)
{
	char path[300], tmp[310];
	FILE *f;
	int bad;

	snprintf(path, sizeof(path), "%s/theme", root);
	snprintf(tmp, sizeof(tmp), "%s.new", path);
	f = fopen(tmp, "w");
	if (!f)
		return -1;
	bad = fprintf(f, "%s\n", themes[i].file) < 0;
	bad |= fflush(f) || fsync(fileno(f));
	bad |= fclose(f);
	return bad || rename(tmp, path) ? -1 : 0;
}

static int open_fb(void)
{
	struct fb_var_screeninfo v;
	struct fb_fix_screeninfo f;
	int fd;
#ifdef TESTING
	const char *file = getenv("FB_FILE");

	W = 1200;
	H = 1920;
	stride = W;
	fb_len = W * H * 4;
	fd = open(file, O_RDWR | O_CREAT, 0644);
	if (fd < 0 || ftruncate(fd, fb_len))
		return -1;
	(void)v;
	(void)f;
#else
	fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (fd < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &v) ||
	    ioctl(fd, FBIOGET_FSCREENINFO, &f) || v.bits_per_pixel != 32)
		return -1;
	W = v.xres;
	H = v.yres;
	stride = f.line_length / 4;
	fb_len = (size_t)f.line_length * H;
#endif
	fb = mmap(NULL, fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	close(fd);
	back = calloc(H, W * 4);
	return fb == MAP_FAILED || !back ? -1 : 0;
}

static void show(int y0, int y1)
{
	int y;

	for (y = y0 < 0 ? 0 : y0; y < y1 && y < H; y++)
		memcpy(fb + (size_t)y * stride, back + (size_t)y * W, W * 4);
}

static void box(int x, int y, int w, int h, uint32_t c)
{
	int i, j;

	for (j = y < 0 ? 0 : y; j < y + h && j < H; j++)
		for (i = x < 0 ? 0 : x; i < x + w && i < W; i++)
			back[(size_t)j * W + i] = c;
}

static void text(int x, int y, int z, const char *s, uint32_t c)
{
	for (; *s; s++, x += 8 * z) {
		const unsigned short *g = font16x32[*s & 127];
		int i, j;

		for (j = 0; j < 16 * z; j++)
			for (i = 0; i < 8 * z; i++)
				if (g[j * 2 / z] & (0x8000 >> (i * 2 / z)) &&
				    x + i >= 0 && x + i < W && y + j < H)
					back[(size_t)(y + j) * W + x + i] = c;
	}
}

static void text_mid(int x, int y, int z, const char *s, uint32_t c)
{
	text(x - (int)strlen(s) * 4 * z, y, z, s, c);
}

static void blit(const struct theme *t, int x0, int y0, int w, int h)
{
	const uint32_t *pal = t->h->pal;
	int sw = t->h->w, sh = t->h->h, x, y, last = -1;

	for (y = 0; y < h; y++) {
		int sy = y * sh / h;
		uint32_t *d = back + (size_t)(y0 + y) * W + x0;

		if (sy == last) {
			memcpy(d, d - W, w * 4);
			continue;
		}
		last = sy;
		const uint8_t *s = t->pix + (size_t)sy * sw;

		if (w % sw == 0) {
			int z = w / sw, k;

			for (x = 0; x < sw; x++)
				for (k = 0; k < z; k++)
					*d++ = pal[s[x]];
		} else {
			uint32_t step = ((uint32_t)sw << 16) / w, p = 0;

			for (x = 0; x < w; x++, p += step)
				d[x] = pal[s[p >> 16]];
		}
	}
}

static uint32_t mix(uint32_t a, uint32_t b, unsigned k)
{
	uint32_t rb = ((a & 0xff00ff) * (255 - k) + (b & 0xff00ff) * k) >> 8;
	uint32_t g = ((a & 0x00ff00) * (255 - k) + (b & 0x00ff00) * k) >> 8;

	return (rb & 0xff00ff) | (g & 0x00ff00);
}

#define BANDS	4

static void *band(void *p)
{
	int i = (int)(intptr_t)p;

	fx_rows((fx.H * i / BANDS) & ~3, i == BANDS - 1 ? fx.H : (fx.H * (i + 1) / BANDS) & ~3);
	return NULL;
}

static void fx_all_rows(void)
{
	pthread_t th[BANDS];
	int i, ok[BANDS];

	for (i = 1; i < BANDS; i++)
		ok[i] = !pthread_create(&th[i], NULL, band, (void *)(intptr_t)i);
	band(NULL);
	for (i = 1; i < BANDS; i++) {
		if (ok[i])
			pthread_join(th[i], NULL);
		else
			band((void *)(intptr_t)i);
	}
}

#define FX_FPS		20
#define LOAD_S		2.6f

static struct {
	const struct theme *t;
	void *mem;
	long long start, clip_at;
	float level;
	int story;
} play;

static void play_stop(void)
{
	free(play.mem);
	memset(&play, 0, sizeof(play));
}

static void play_start(const struct theme *t)
{
	uint32_t f = t->h->flags, effect = F_EFFECT(f);
	int opts = (f & F_BREATHE ? FX_BREATHE : 0) | (f & F_TOUCH ? FX_TOUCH : 0);
	unsigned long need = fx_need(t->h->w, t->h->h);

	play_stop();
	if (!effect && f & F_FILL)
		effect = FX_FILL;
	if (effect >= FX_COUNT)
		effect = FX_NONE;
	if ((!effect && !opts && !(f & F_SPEED)) || !need)
		return;
	play.mem = calloc(1, need);
	if (!play.mem)
		return;
	fx_init(play.mem, t->h->w, t->h->h, effect, opts, t->pix, t->h->pal);
	play.t = t;
	play.story = effect == FX_STORY && t->h->stages == 1;
	play.start = now_ms();
}

static int play_frame(struct theme *t, float level, float power, int y0, int h, int load)
{
	long long now = now_ms();
	float s, fps = t->h->fps;
	int x, y, last = -1, steps = 0;

	if (t->cur_stage < 0 || !play.t) {
		if (theme_next(t, theme_stage(t, (int)(level * 100 + .5f))))
			return -1;
		if (!play.t)
			play_start(t);
	}
	if (!play.t) {
		blit(t, 0, y0, W, h);
		return 0;
	}
	s = (now - play.start) / 1000.f;
	if (load && s < LOAD_S)
		play.level = level * step_(0, 1, s / LOAD_S);
	else
		play.level += (level - play.level) * (load ? .08f : 1);
	if (f_abs(level - play.level) < .002f)
		play.level = level;

	if (play.story) {
		int want = fx_story(play.level, s, t->h->loop);

		while (t->cur_frame != want && steps++ < 12)
			if (theme_towards(t, want))
				return -1;
	} else {
		if (t->h->flags & F_SPEED)
			fps *= .6f + power;
		if (now - play.clip_at > 1000)
			play.clip_at = now;
		while (play.clip_at <= now && steps++ < 4) {
			if (theme_next(t, theme_stage(t, (int)(level * 100 + .5f))))
				return -1;
			play.clip_at += (long long)(1000 / fps);
		}
	}
	fx_draw(t->pix, t->h->pal, play.level, s + 9, power, finger && !sliding,
		(float)tx / W, (float)(ty - y0) / h);

	for (y = 0; y < h; y++) {
		uint32_t *d = back + (size_t)(y0 + y) * W;
		int sy = y * fx.H / h;
		uint32_t p = 0, step = ((uint32_t)fx.W << 16) / W;

		if (sy == last) {
			memcpy(d, d - W, W * 4);
			continue;
		}
		last = sy;
		for (x = 0; x < W; x++, p += step)
			d[x] = fx.out[(size_t)sy * fx.W + (p >> 16)];
	}
	return 0;
}

static int play_fps(const struct theme *t)
{
	return play.t && play.t == t ? FX_FPS : (int)t->h->fps;
}

static void number(const struct theme *t, int x0, int y0, int w, int pct)
{
	const struct stage *st = &t->stage[t->cur_stage < 0 ? 0 : t->cur_stage];
	int total = 0, n, i, x, y, gx, gy, e, left;
	char s[8];

	n = snprintf(s, sizeof(s), "%d%s", pct,
		     t->h->flags & F_PERCENT ? "%" : "");
	for (i = 0; i < n; i++)
		total += t->gw[s[i] == '%' ? 10 : s[i] - '0'];
	left = st->x - (t->h->flags & F_LEFT ? 0 : total / 2);
	gy = st->y - (int)t->gh / 2;

	for (e = play.t == t && w == W ? 0 : 4; e < 5; e++)
	for (i = 0, gx = left; i < n; i++) {
		static const int ex[5] = { -3, 3, -3, 3, 0 }, ey[5] = { -3, -3, 3, 3, 0 };
		int g = s[i] == '%' ? 10 : s[i] - '0', gw = t->gw[g];
		int dw = gw * w / 1200, dh = (int)t->gh * w / 1200;

		for (y = 0; y < dh; y++)
			for (x = 0; x < dw; x++) {
				int px = x0 + gx * w / 1200 + x + ex[e];
				int py = y0 + gy * w / 1200 + y + ey[e];
				unsigned k = t->glyph[g][(size_t)(y * 1200 / w) * gw +
							 x * 1200 / w];

				if (!k || px < 0 || px >= W || py < 0 || py >= H)
					continue;
				uint32_t *d = &back[(size_t)py * W + px];

				*d = e < 4 ? mix(*d, 0, k / 4) : mix(*d, t->h->color, k);
			}
		gx += gw;
	}
}

enum { EV_NONE, EV_TAP, EV_UP_, EV_DOWN_, EV_OK, EV_BACK_, EV_HOLD };

static long long power_down;

static void open_inputs(void)
{
	unsigned char keys[KEY_MAX / 8 + 1];
	char path[32];
	int i;

	for (i = 0; i < 16; i++) {
		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		in[nin].fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		in[nin].events = POLLIN;
		if (in[nin].fd < 0)
			continue;
		memset(keys, 0, sizeof(keys));
		if (ioctl(in[nin].fd, EVIOCGKEY(sizeof(keys)), keys) >= 0 &&
		    keys[KEY_POWER / 8] >> (KEY_POWER % 8) & 1)
			power_down = now_ms();
		nin++;
	}
#ifdef TESTING
	if (getenv("INPUT_FIFO")) {
		in[nin].fd = open(getenv("INPUT_FIFO"), O_RDWR | O_NONBLOCK);
		in[nin].events = POLLIN;
		nin++;
	}
#endif
}

static int one_event(const struct input_event *e)
{
	if (e->type == EV_ABS) {
		if (e->code == ABS_MT_POSITION_X)
			tx = e->value;
		else if (e->code == ABS_MT_POSITION_Y)
			ty = e->value;
		return EV_NONE;
	}
	if (e->type != EV_KEY || e->value == 2)
		return EV_NONE;

	switch (e->code) {
	case BTN_TOUCH:
		if (e->value) {
			finger = 1;
			return EV_NONE;
		}
		if (!finger)
			return EV_NONE;
		finger = 0;
		if (dragged) {
			dragged = 0;
			return EV_NONE;
		}
		return EV_TAP;
	case KEY_POWER:
		if (e->value) {
			power_down = now_ms();
			return EV_NONE;
		}
		if (!power_down)
			return EV_NONE;
		power_down = 0;
		return EV_OK;
	case KEY_VOLUMEUP:
	case KEY_UP:
		return e->value ? EV_UP_ : EV_NONE;
	case KEY_VOLUMEDOWN:
	case KEY_DOWN:
		return e->value ? EV_DOWN_ : EV_NONE;
	case KEY_ENTER:
		return e->value ? EV_OK : EV_NONE;
	case KEY_BACK:
	case KEY_MENU:
	case KEY_ESC:
	case KEY_HOMEPAGE:
		return e->value ? EV_BACK_ : EV_NONE;
	}
	return EV_NONE;
}

static int wait_event(long long until)
{
	struct input_event e;
	int i;

	for (;;) {
		long long left = until - now_ms();

		for (i = 0; i < nin; i++)
			while (read(in[i].fd, &e, sizeof(e)) == sizeof(e)) {
				int r = one_event(&e);

				if (r != EV_NONE)
					return r;
			}
		if (power_down && now_ms() - power_down >= HOLD_MS) {
			power_down = 0;
			return EV_HOLD;
		}
		if (left <= 0)
			return EV_NONE;
		if (power_down && left > 50)
			left = 50;
		poll(in, nin, left);
	}
}

static int read_text(const char *path, char *buf, size_t len)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0)
		return -1;
	n = read(fd, buf, len - 1);
	close(fd);
	if (n <= 0)
		return -1;
	buf[n] = 0;
	buf[strcspn(buf, "\n")] = 0;
	return 0;
}

static const char *sys(const char *rest)
{
	static char path[600];
	const char *top = "/sys/class";
#ifdef TESTING
	if (getenv("SYS_DIR"))
		top = getenv("SYS_DIR");
#endif
	snprintf(path, sizeof(path), "%s/%s", top, rest);
	return path;
}

static int cable(void)
{
	char p[300], val[512];
	struct dirent *e;
	int in = -1;
	DIR *d = opendir(sys("extcon"));

	while (d && (e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;
		snprintf(p, sizeof(p), "extcon/%.80s/state", e->d_name);
		int fd = open(sys(p), O_RDONLY | O_CLOEXEC);
		ssize_t n = fd < 0 ? -1 : read(fd, val, sizeof(val) - 1);

		if (fd >= 0)
			close(fd);
		if (n <= 0)
			continue;
		val[n] = 0;
		if (strstr(val, "=1"))
			in = 1;
		else if (in < 0)
			in = 0;
	}
	if (d)
		closedir(d);
	return in;
}

static int charge_ma;

static int battery(int *plugged)
{
	struct dirent *e;
	char p[300], type[32], val[32];
	int pct = -1;
	DIR *d = opendir(sys("power_supply"));

	*plugged = -1;
	while (d && (e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;
		snprintf(p, sizeof(p), "power_supply/%.80s/type", e->d_name);
		if (read_text(sys(p), type, sizeof(type)))
			continue;
		if (!strcmp(type, "Battery")) {
			snprintf(p, sizeof(p), "power_supply/%.80s/capacity", e->d_name);
			if (!read_text(sys(p), val, sizeof(val)))
				pct = atoi(val);
			snprintf(p, sizeof(p), "power_supply/%.80s/current_now", e->d_name);
			if (!read_text(sys(p), val, sizeof(val)))
				charge_ma = atoi(val) / 1000;
		} else {
			snprintf(p, sizeof(p), "power_supply/%.80s/online", e->d_name);
			if (!read_text(sys(p), val, sizeof(val)) &&
			    *plugged != 1)
				*plugged = atoi(val) != 0;
		}
	}
	if (d)
		closedir(d);
	if (*plugged != 1 && cable() >= 0)
		*plugged = cable();
	return pct > 100 ? 100 : pct;
}

#define BRIGHT_MIN	10
#define BRIGHT_MAX	255

static int bright;

static void set_light(int level)
{
	char s[16];
	int fd = open(sys("backlight/panel/brightness"),
		      O_WRONLY | O_TRUNC | O_CLOEXEC);

	if (fd < 0)
		return;
	snprintf(s, sizeof(s), "%d", level);
	if (write(fd, s, strlen(s)) < 0)
		perror("charger: backlight");
	close(fd);
}

static void load_bright(void)
{
	char p[300], s[16];

	snprintf(p, sizeof(p), "%s/brightness", root);
	if (!read_text(p, s, sizeof(s)) ||
	    !read_text(sys("backlight/panel/brightness"), s, sizeof(s)))
		bright = atoi(s);
	if (bright <= 0)
		bright = 100;
	if (bright < BRIGHT_MIN)
		bright = BRIGHT_MIN;
	if (bright > BRIGHT_MAX)
		bright = BRIGHT_MAX;
}

static void save_bright(void)
{
	char p[300], tmp[310];
	FILE *f;

	snprintf(p, sizeof(p), "%s/brightness", root);
	snprintf(tmp, sizeof(tmp), "%s.new", p);
	f = fopen(tmp, "w");
	if (!f)
		return;
	fprintf(f, "%d\n", bright);
	fflush(f);
	fsync(fileno(f));
	if (fclose(f) || rename(tmp, p))
		unlink(tmp);
}

static void light(int on)
{
	if (!bright)
		load_bright();
	set_light(on ? bright : 0);
}

#define BAR_H		70
#define BAR_X		150
#define BAR_W		(W - 2 * BAR_X)
#define SLIDER_MS	3000

static int bar_y;
static long long slider_until;

static void slider_draw(void)
{
	int full = BAR_W * (bright - BRIGHT_MIN) / (BRIGHT_MAX - BRIGHT_MIN);

	box(BAR_X - 4, bar_y - 4, BAR_W + 8, BAR_H + 8, C_DIM);
	box(BAR_X, bar_y, BAR_W, BAR_H, C_CARD);
	box(BAR_X, bar_y, full, BAR_H, C_ON);
	text_mid(W / 2, bar_y - 60, 3, "BRIGHTNESS", C_TEXT);
}

static void slider_touch(int anywhere)
{
	static int down, start_x, start;
	int on_bar = ty >= bar_y - 30 && ty < bar_y + BAR_H + 30;

	if (!finger) {
		if (sliding)
			save_bright();
		down = sliding = 0;
		return;
	}
	if (!down) {
		down = 1;
		start_x = tx;
		start = bright;
		sliding = !anywhere && on_bar;
	}
	if (!sliding && anywhere && abs(tx - start_x) > 40)
		sliding = 1;
	if (!sliding)
		return;

	dragged = 1;
	slider_until = now_ms() + SLIDER_MS;
	bright = anywhere ?
		 start + (tx - start_x) * (BRIGHT_MAX - BRIGHT_MIN) / BAR_W :
		 BRIGHT_MIN + (tx - BAR_X) * (BRIGHT_MAX - BRIGHT_MIN) / BAR_W;
	if (bright < BRIGHT_MIN)
		bright = BRIGHT_MIN;
	if (bright > BRIGHT_MAX)
		bright = BRIGHT_MAX;
	set_light(bright);
}

static float power(void)
{
	return sat((charge_ma - 300) / 1500.f);
}

static int charge(int check_cable, int quick)
{
	struct theme *t = nthemes ? &themes[chosen()] : NULL;
	long long next = now_ms(), check = 0, off_at, gone = 0;
	int pct = -1, plugged = -1, lit = 1, seen = 0, slid = 0;
	int waiting = check_cable;
	char s[32];

	off_at = next + SCREEN_ON_MS;
	bar_y = H - BAR_H - 60;
	light(1);
	for (;;) {
		long long now = now_ms();
		int ev;

		if (now >= check) {
			pct = battery(&plugged);
			check = now + (seen ? 2000 : 500);
			if (plugged == 1) {
				seen = 1;
				if (waiting)
					off_at = now + SCREEN_ON_MS;
				waiting = 0;
			}
			if (plugged == 1 || (plugged < 0 && !waiting))
				gone = 0;
			else if (!gone)
				gone = now;
			else if (!seen && check_cable && now - gone >= (quick ? 1500 : 4000))
				return 3;
			else if (now - gone >= (seen ? 3500 : 60000))
				return 1;
		}
		if (waiting) {
			if (wait_event(now + 100) == EV_HOLD)
				return 0;
			continue;
		}
		if (lit && now >= off_at) {
			lit = 0;
			light(0);
		}
		if (lit) {
			int y0 = 0, h = H;

			if (t) {
				h = W * (int)t->h->h / (int)t->h->w;
				if (h > H)
					h = H;
				y0 = (H - h) / 2;
			}
			if (t && !play_frame(t, pct < 0 ? 1 : pct / 100.f, power(), y0, h, 1)) {
				if (pct >= 0)
					number(t, 0, y0, W, pct);
			} else {
				t = NULL;
				box(0, 0, W, H, 0);
				box(200, H / 2 - 60, W - 400, 120, C_CARD);
				box(200, H / 2 - 60, (W - 400) * (pct < 0 ? 0 : pct) / 100,
				    120, C_ON);
				snprintf(s, sizeof(s), "%d%%", pct);
				text_mid(W / 2, H / 2 + 100, 6, pct < 0 ? "--" : s, C_TEXT);
			}
			slider_touch(1);
			if (now < slider_until) {
				box(0, bar_y - 70, W, BAR_H + 80, 0);
				slider_draw();
				slid = 1;
				off_at = now + SCREEN_ON_MS;
			} else if (slid) {
				box(0, bar_y - 70, W, BAR_H + 80, 0);
				slid = 0;
			}
			show(0, H);
			next += 1000 / (t ? play_fps(t) : 2);
			if (next < now)
				next = now;
		} else {
			next = check;
		}

		ev = wait_event(next);
		if (ev == EV_HOLD) {
			light(1);
			return 0;
		}
		if (!lit && ev == EV_TAP)
			continue;
		if (ev == EV_OK && lit) {
			off_at = 0;
		} else if (ev != EV_NONE) {
			if (!lit) {
				light(1);
				play.start = now_ms();
				play.level = 0;
			}
			lit = 1;
			next = now_ms();
			off_at = next + SCREEN_ON_MS;
		}
	}
}

#define TOP	210
#define TW	250
#define TH	400
#define GAP	30
#define CELL_H	(TH + 90)

static void cell(int i, int *x, int *y)
{
	int k = i % PER_PAGE;

	*x = (W - COLS * TW - (COLS - 1) * GAP) / 2 + k % COLS * (TW + GAP);
	*y = TOP + k / COLS * CELL_H;
}

static void draw_page(int sel, int cur)
{
	int i, x, y, page = sel / PER_PAGE;
	char s[64];

	box(0, 0, W, H, C_BG);
	box(0, 0, W, 6, C_ON);
	text(55, 50, 4, "CHARGING THEME", C_TEXT);
	text(55, 130, 2, "Tap one to see it full size", C_DIM);
	for (i = page * PER_PAGE; i < nthemes && i < (page + 1) * PER_PAGE; i++) {
		cell(i, &x, &y);
		if (i == sel)
			box(x - 6, y - 6, TW + 12, TH + 12, C_ON);
		text_mid(x + TW / 2, y + TH + 14, 2, themes[i].h->name, C_TEXT);
		if (i == cur)
			text_mid(x + TW / 2, y + TH + 48, 2, "IN USE", C_ON);
	}
	if (!nthemes)
		text(55, 400, 2, "None yet. Make one on your PC and add it here", C_TEXT);
	if (nthemes > PER_PAGE) {
		snprintf(s, sizeof(s), "PAGE %d/%d - tap here for the next", page + 1,
			 (nthemes + PER_PAGE - 1) / PER_PAGE);
		text(55, H - 210, 2, s, C_ON);
	}
	box(55, H - 150, W / 2 - 75, 100, C_CARD);
	text_mid(W / 4 + 18, H - 124, 3, "BACK", C_TEXT);
	box(W / 2 + 20, H - 150, W / 2 - 75, 100, C_GO);
	text_mid(W * 3 / 4 - 18, H - 124, 3, "ADD FROM PC", C_TEXT);
}

static int preview_loop(struct theme *t)
{
	long long next = now_ms(), start = next;
	int h = W * (int)t->h->h / (int)t->h->w, y0 = (H - h) / 2, bh = 110;

	if (h > H) {
		h = H;
		y0 = 0;
	}
	bar_y = 100;
	light(1);
	for (;;) {
		int pct = (now_ms() - start) / 150 % 121, ev;

		if (pct > 100)
			pct = 100;
		box(0, 0, W, H, 0);
		if (play_frame(t, f_min(1, (now_ms() - start) / 15000.f - (now_ms() - start) / 18150 * 1.21f), .6f, y0, h, 0)) {
			play_stop();
			return 0;
		}
		number(t, 0, y0, W, pct);
		box(40, H - bh - 30, W / 2 - 60, bh, C_CARD);
		text_mid(W / 4 + 10, H - bh, 3, "BACK", C_TEXT);
		box(W / 2 + 20, H - bh - 30, W / 2 - 60, bh, C_GO);
		text_mid(W * 3 / 4 - 10, H - bh, 3, "USE THIS", C_TEXT);
		slider_touch(0);
		slider_draw();
		show(0, H);

		next += 1000 / play_fps(t);
		if (next < now_ms())
			next = now_ms();
		ev = wait_event(next);
		if (ev == EV_OK)
			return 1;
		if (ev == EV_BACK_ || ev == EV_HOLD)
			return 0;
		if (ev == EV_TAP && ty >= H - bh - 50)
			return tx >= W / 2;
	}
}

static int preview(struct theme *t)
{
	int r;

	play_stop();
	r = preview_loop(t);
	play_stop();
	return r;
}

#define RC_ADD	20

static int pick(void)
{
	int cur = chosen(), sel = cur, redraw = 1, i, x, y;
	long long next = now_ms();

	for (;;) {
		int page = sel / PER_PAGE, ev, open = -1;

		if (redraw) {
			draw_page(sel, cur);
			redraw = 0;
			i = H;
		} else {
			i = TOP + 3 * CELL_H;
		}
		for (int k = page * PER_PAGE;
		     k < nthemes && k < (page + 1) * PER_PAGE; k++) {
			cell(k, &x, &y);
			if (theme_next(&themes[k], theme_stage(&themes[k], 70)))
				continue;
			blit(&themes[k], x, y, TW, TH);
			number(&themes[k], x, y, TW, 70);
		}
		show(i == H ? 0 : TOP, i);

		next += 1000 / 12;
		if (next < now_ms())
			next = now_ms();
		ev = wait_event(next);
		switch (ev) {
		case EV_UP_:
		case EV_DOWN_:
			if (nthemes)
				sel = (sel + (ev == EV_UP_ ? nthemes - 1 : 1)) % nthemes;
			redraw = 1;
			break;
		case EV_OK:
			if (!nthemes)
				return RC_ADD;
			open = sel;
			break;
		case EV_BACK_:
		case EV_HOLD:
			return 0;
		case EV_TAP:
			if (ty >= H - 170)
				return tx >= W / 2 ? RC_ADD : 0;
			if (nthemes > PER_PAGE && ty >= H - 240) {
				sel = (page + 1) * PER_PAGE;
				if (sel >= nthemes)
					sel = 0;
				redraw = 1;
				break;
			}
			for (int k = page * PER_PAGE;
			     k < nthemes && k < (page + 1) * PER_PAGE; k++) {
				cell(k, &x, &y);
				if (tx >= x && tx < x + TW && ty >= y && ty < y + CELL_H)
					open = k;
			}
			break;
		}
		if (open >= 0) {
			sel = open;
			if (preview(&themes[open]) && !store(open))
				cur = open;
			redraw = 1;
			next = now_ms();
		}
	}
}

#define ADD_PORT	4585
#define ADD_MAX		(100 << 20)
#define ADD_FILE	".incoming"

static struct {
	int sock, file;
	char head[128], name[64];
	size_t nhead, size, got;
	long long last;
} add = { .sock = -1, .file = -1 };

static int add_listen(void)
{
	struct sockaddr_in a = {
		.sin_family = AF_INET,
		.sin_port = htons(ADD_PORT),
	};
	int one = 1;
	int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

	if (fd < 0)
		return -1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#ifdef TESTING
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#else
	if (setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, "usb0", 5)) {
		close(fd);
		return -1;
	}
#endif
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) || listen(fd, 1)) {
		close(fd);
		return -1;
	}
	return fd;
}

static void add_path(char *path, size_t len, const char *name)
{
	snprintf(path, len, "%s/%s", root, name);
}

static void add_end(const char *answer)
{
	char path[330];

	if (add.sock >= 0) {
		send(add.sock, answer, strlen(answer), MSG_NOSIGNAL | MSG_DONTWAIT);
		shutdown(add.sock, SHUT_WR);
		close(add.sock);
	}
	if (add.file >= 0)
		close(add.file);
	add.sock = add.file = -1;
	add_path(path, sizeof(path), ADD_FILE);
	unlink(path);
}

static const char *add_begin(void)
{
	char path[330];
	struct statvfs v;
	size_t n, i;

	if (sscanf(add.head, "T585ANIM 1 %63s %zu", add.name, &add.size) != 2)
		return "This is not the animation maker, or another version";
	n = strlen(add.name);
	if (n < 6 || n > 60 || strcmp(add.name + n - 5, ".anim"))
		return "Bad file name";
	for (i = 0; i < n - 5; i++)
		if (!strchr("abcdefghijklmnopqrstuvwxyz0123456789-", add.name[i]))
			return "Bad file name";
	if (add.size < sizeof(struct header) || add.size > ADD_MAX)
		return "The animation is larger than 100 MB";
	mkdir(root, 0755);
	if (statvfs(root, &v) ||
	    (unsigned long long)v.f_bavail * v.f_frsize < add.size + (20 << 20))
		return "Not enough free space on the tablet";
	add_path(path, sizeof(path), ADD_FILE);
	add.file = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	return add.file < 0 ? "The tablet cannot write the file" : NULL;
}

static const char *add_finish(int *at)
{
	static const char cannot[] = "The tablet cannot write the file";
	char path[330], to[330];
	struct theme t = { .file = ADD_FILE };
	int i, k, bad;

	bad = fsync(add.file);
	bad |= close(add.file);
	add.file = -1;
	if (bad)
		return cannot;
	if (theme_open(&t))
		return "This is not a working animation";
	for (i = 0; !bad && i < (int)t.h->stages; i++)
		for (k = 0; !bad && k < (int)t.h->loop; k++)
			bad = theme_next(&t, i);
	t.cur_stage = -1;
	for (i = 0; i < nthemes && strcmp(themes[i].file, add.name); i++)
		;
	if (bad || i == MAX_THEMES) {
		munmap((void *)t.map, t.len);
		free(t.pix);
		free(t.tmp);
		return bad ? "This is not a working animation" :
			     "There are 64 animations already";
	}
	add_path(path, sizeof(path), ADD_FILE);
	add_path(to, sizeof(to), add.name);
	if (rename(path, to)) {
		munmap((void *)t.map, t.len);
		free(t.pix);
		free(t.tmp);
		return cannot;
	}
	snprintf(t.file, sizeof(t.file), "%s", add.name);
	if (i < nthemes) {
		munmap((void *)themes[i].map, themes[i].len);
		free(themes[i].pix);
		free(themes[i].tmp);
	} else {
		nthemes++;
	}
	themes[i] = t;
	*at = i;
	return store(i) ? cannot : NULL;
}

static const char *add_read(int *at)
{
	static uint8_t buf[1 << 18];
	long long until = now_ms() + 60;
	const char *err;
	ssize_t n;

	while (now_ms() < until) {
		if (add.file < 0) {
			n = recv(add.sock, add.head + add.nhead, 1, 0);
		} else {
			size_t want = add.size - add.got;

			n = recv(add.sock, buf, want < sizeof(buf) ? want : sizeof(buf), 0);
		}
		if (n < 0 && errno == EAGAIN)
			return now_ms() - add.last > 15000 ? "The PC stopped sending" : NULL;
		if (n <= 0)
			return "The PC stopped sending";
		add.last = now_ms();
		if (add.file < 0) {
			if (add.head[add.nhead] != '\n') {
				if (++add.nhead == sizeof(add.head) - 1)
					return "This is not the animation maker, or another version";
				continue;
			}
			add.head[add.nhead] = 0;
			err = add_begin();
			if (err)
				return err;
			send(add.sock, "GO\n", 3, MSG_NOSIGNAL);
			continue;
		}
		if (write(add.file, buf, n) != n)
			return "The tablet cannot write the file";
		add.got += n;
		if (add.got == add.size)
			return add_finish(at);
	}
	return NULL;
}

static void draw_add(const char *msg, uint32_t col, struct theme *t)
{
	static const char *const step[] = {
		"1  Connect the tablet to your PC with a USB cable",
		"2  Make an animation in the animation maker",
		"3  Press \"Send to tablet\" there",
	};
	char s[96];
	int i;

	box(0, 0, W, H, C_BG);
	box(0, 0, W, 6, C_ON);
	text(55, 50, 4, "ADD FROM PC", C_TEXT);
	for (i = 0; i < 3; i++)
		text(55, 170 + i * 60, 2, step[i], C_TEXT);
	text(55, 400, 3, msg, col);
	if (add.sock >= 0 && add.size) {
		box(55, 480, W - 110, 30, C_CARD);
		box(55, 480, (int)((W - 110) * (add.got / 1024) / (add.size / 1024 + 1)), 30, C_ON);
	}
	if (t) {
		snprintf(s, sizeof(s), "%s is in use now", t->h->name);
		text(55, 470, 2, s, C_TEXT);
		if (!theme_next(t, theme_stage(t, 70))) {
			blit(t, W / 2 - 300, 600, 600, 960);
			number(t, W / 2 - 300, 600, 600, 70);
		}
	}
	box(55, H - 150, W - 110, 100, C_CARD);
	text_mid(W / 2, H - 124, 3, "BACK", C_TEXT);
	show(0, H);
}

static int receive_themes(void)
{
	static const char hello[] = "T585 READY 1\n";
	const char *msg = "Waiting for the PC";
	uint32_t col = C_ON;
	int fd = -1, at = -1, ev;
	long long used = now_ms(), drawn = 0;
	char s[160];

	add_end("");
	for (;;) {
		if (fd < 0)
			fd = add_listen();
		if (add.sock < 0 && fd >= 0) {
			add.sock = accept4(fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
			if (add.sock >= 0) {
				add.nhead = add.size = add.got = 0;
				add.last = used = now_ms();
				send(add.sock, hello, sizeof(hello) - 1, MSG_NOSIGNAL);
			}
		}
		if (add.sock >= 0) {
			struct pollfd p = { .fd = add.sock, .events = POLLIN };
			const char *err;
			int done = -1;

			poll(&p, 1, 40);
			err = add_read(&done);
			if (err) {
				if (add.nhead) {
					msg = err;
					col = 0x00ff7a66;
					at = -1;
					drawn = 0;
				}
				snprintf(s, sizeof(s), "ERROR %s\n", err);
				add_end(s);
			} else if (done >= 0) {
				add_end("OK\n");
				msg = "Done. Send another one, or go back";
				col = C_ON;
				at = done;
				drawn = 0;
			} else if (add.size) {
				msg = "Receiving";
				col = C_ON;
				at = -1;
			}
			used = now_ms();
		}
		if (now_ms() - drawn >= (at >= 0 ? 1000 / (int)themes[at].h->fps : 250)) {
			drawn = now_ms();
			draw_add(msg, col, at >= 0 ? &themes[at] : NULL);
		}
		ev = wait_event(add.sock >= 0 ? now_ms() : now_ms() + 30);
		if (ev == EV_BACK_ || ev == EV_HOLD ||
		    (ev == EV_TAP && ty >= H - 170) || now_ms() - used > 600000)
			break;
		if (ev != EV_NONE)
			used = now_ms();
	}
	add_end("ERROR Stopped on the tablet\n");
	if (fd >= 0)
		close(fd);
	return 0;
}

#define PMIC_ADDR	0x66
#define PMIC_STATUS1	0x07
#define PMIC_PWRONSRC	0x09
#define PMIC_OFFSRC	0x0a
#define SRC_CHARGER	0x04

static int pmic_read(int fd, uint8_t reg)
{
	uint8_t val;
	struct i2c_msg m[2] = {
		{ .addr = PMIC_ADDR, .len = 1, .buf = &reg },
		{ .addr = PMIC_ADDR, .flags = I2C_M_RD, .len = 1, .buf = &val },
	};
	struct i2c_rdwr_ioctl_data d = { m, 2 };

	return ioctl(fd, I2C_RDWR, &d) == 2 ? val : -1;
}

static int wake(void)
{
	DIR *d = opendir(sys("../bus/i2c/devices"));
	struct dirent *e;
	char path[32];
	int bus = -1, n, fd, src;
	unsigned int addr;

	while (d && (e = readdir(d)))
		if (sscanf(e->d_name, "%d-%x", &n, &addr) == 2 &&
		    addr == PMIC_ADDR)
			bus = n;
	if (d)
		closedir(d);
	snprintf(path, sizeof(path), "/dev/i2c-%d", bus);
	fd = open(path, O_RDWR | O_CLOEXEC);
	if (bus < 0 || fd < 0) {
		printf("unknown: no power chip\n");
		return 1;
	}
	src = pmic_read(fd, PMIC_PWRONSRC);
	printf("on=%02x off=%02x status=%02x\n", src & 0xff,
	       pmic_read(fd, PMIC_OFFSRC) & 0xff,
	       pmic_read(fd, PMIC_STATUS1) & 0xff);
	close(fd);
	return src != SRC_CHARGER;
}

int main(int argc, char **argv)
{
	int i, picking = 0, adding = 0, check_cable = 0, quick = 0;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--pick"))
			picking = 1;
		else if (!strcmp(argv[i], "--receive"))
			adding = 1;
		else if (!strcmp(argv[i], "--check"))
			check_cable = 1;
		else if (!strcmp(argv[i], "--quick"))
			quick = 1;
		else if (!strcmp(argv[i], "--wake"))
			return wake();
		else if (!strcmp(argv[i], "--root") && i + 1 < argc)
			snprintf(root, sizeof(root), "%s", argv[++i]);
		else
			return 2;
	}
	if (open_fb())
		return 2;
	open_inputs();
	find_themes();
	fprintf(stderr, "charger: %d themes, %d inputs\n", nthemes, nin);

	if (adding)
		return receive_themes();
	return picking ? pick() : charge(check_cable, quick);
}
