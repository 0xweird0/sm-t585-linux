/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static uint32_t *pixels;
static unsigned width = 1200;
static unsigned height = 1920;
static unsigned stride;
static int used_fbdev;
static int fake_fb;

static void fill_rect(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t color)
{
	for (unsigned yy = y; yy < y + h && yy < height; yy++)
		for (unsigned xx = x; xx < x + w && xx < width; xx++)
			pixels[yy * stride + xx] = color;
}

static const uint8_t font[][7] = {
	[' '] = {0, 0, 0, 0, 0, 0, 0},
	['0'] = {14, 17, 19, 21, 25, 17, 14},
	['1'] = {4, 12, 4, 4, 4, 4, 14},
	['2'] = {14, 17, 1, 2, 4, 8, 31},
	['3'] = {30, 1, 1, 14, 1, 1, 30},
	['4'] = {2, 6, 10, 18, 31, 2, 2},
	['5'] = {31, 16, 16, 30, 1, 1, 30},
	['6'] = {14, 16, 16, 30, 17, 17, 14},
	['7'] = {31, 1, 2, 4, 8, 8, 8},
	['8'] = {14, 17, 17, 14, 17, 17, 14},
	['9'] = {14, 17, 17, 15, 1, 1, 14},
	['A'] = {14, 17, 17, 31, 17, 17, 17},
	['B'] = {30, 17, 17, 30, 17, 17, 30},
	['C'] = {14, 17, 16, 16, 16, 17, 14},
	['D'] = {30, 17, 17, 17, 17, 17, 30},
	['E'] = {31, 16, 16, 30, 16, 16, 31},
	['F'] = {31, 16, 16, 30, 16, 16, 16},
	['G'] = {14, 17, 16, 23, 17, 17, 15},
	['H'] = {17, 17, 17, 31, 17, 17, 17},
	['I'] = {14, 4, 4, 4, 4, 4, 14},
	['J'] = {14, 4, 4, 4, 4, 20, 24},
	['K'] = {17, 18, 20, 24, 20, 18, 17},
	['L'] = {16, 16, 16, 16, 16, 16, 31},
	['M'] = {17, 27, 21, 21, 17, 17, 17},
	['N'] = {17, 25, 21, 19, 17, 17, 17},
	['O'] = {14, 17, 17, 17, 17, 17, 14},
	['P'] = {30, 17, 17, 30, 16, 16, 16},
	['Q'] = {14, 17, 17, 17, 21, 18, 13},
	['R'] = {30, 17, 17, 30, 20, 18, 17},
	['S'] = {15, 16, 16, 14, 1, 1, 30},
	['T'] = {31, 4, 4, 4, 4, 4, 4},
	['U'] = {17, 17, 17, 17, 17, 17, 14},
	['V'] = {17, 17, 17, 17, 17, 10, 4},
	['W'] = {17, 17, 17, 21, 21, 21, 10},
	['X'] = {17, 17, 10, 4, 10, 17, 17},
	['Y'] = {17, 17, 10, 4, 4, 4, 4},
	['Z'] = {31, 1, 2, 4, 8, 16, 31},
	[':'] = {0, 4, 4, 0, 4, 4, 0},
	['.'] = {0, 0, 0, 0, 0, 12, 12},
	['/'] = {1, 1, 2, 4, 8, 16, 16},
	['-'] = {0, 0, 0, 31, 0, 0, 0},
	['!'] = {4, 4, 4, 4, 4, 0, 4},
	['?'] = {14, 17, 1, 2, 4, 0, 4},
};

static void draw_text(unsigned x, unsigned y, unsigned scale, const char *text, uint32_t color)
{
	for (; *text; text++) {
		unsigned ch = (unsigned char)*text;
		if (ch >= sizeof(font) / sizeof(font[0])) {
			x += 6 * scale;
			continue;
		}
		for (unsigned row = 0; row < 7; row++)
			for (unsigned col = 0; col < 5; col++)
				if (font[ch][row] & (1u << (4 - col)))
					fill_rect(x + col * scale, y + row * scale, scale, scale, color);
		x += 6 * scale;
	}
}

static unsigned text_width(const char *text, unsigned scale)
{
	return (unsigned)strlen(text) * 6 * scale;
}

static void draw_button(void)
{
	unsigned x = 80;
	unsigned y = height - 260;
	unsigned w = width - 160;
	unsigned h = 150;
	unsigned scale = 8;
	const char *label = "REBOOT RECOVERY";
	unsigned tw = text_width(label, scale);

	fill_rect(x, y, w, h, 0x00204080);
	fill_rect(x, y, w, 5, 0x00ffffff);
	fill_rect(x, y + h - 5, w, 5, 0x00ffffff);
	fill_rect(x, y, 5, h, 0x00ffffff);
	fill_rect(x + w - 5, y, 5, h, 0x00ffffff);
	draw_text(x + (w - tw) / 2, y + (h - 7 * scale) / 2, scale, label, 0x00ffffff);
}

static void draw_test_button(void)
{
	unsigned x = 80;
	unsigned y = height - 470;
	unsigned w = width - 160;
	unsigned h = 150;
	unsigned scale = 8;
	const char *label = "TEST PANFROST";
	unsigned tw = text_width(label, scale);

	fill_rect(x, y, w, h, 0x00206040);
	fill_rect(x, y, w, 5, 0x00ffffff);
	fill_rect(x, y + h - 5, w, 5, 0x00ffffff);
	fill_rect(x, y, 5, h, 0x00ffffff);
	fill_rect(x + w - 5, y, 5, h, 0x00ffffff);
	draw_text(x + (w - tw) / 2, y + (h - 7 * scale) / 2, scale, label, 0x00ffffff);
}

static void draw_status(const char *status_path)
{
	char lines[64][128];
	int total = 0;
	FILE *f;

	memset(lines, 0, sizeof(lines));
	f = fopen(status_path, "r");
	if (f) {
		while (total < 64 && fgets(lines[total], sizeof(lines[total]), f)) {
			char *p = strchr(lines[total], '\n');
			if (p)
				*p = 0;
			total++;
		}
		fclose(f);
	}
	if (!total) {
		strcpy(lines[0], "NO STATUS FILE");
		total = 1;
	}

	fill_rect(0, 0, width, height, 0x00101418);
	draw_text(60, 60, 8, "MAINLINE WIFI DEBUG", 0x00ffffff);
	fill_rect(60, 130, width - 120, 3, 0x00506070);

	int start = total > 18 ? total - 18 : 0;
	for (int i = start; i < total; i++) {
		uint32_t color = 0x00d0d8e0;
		if (strstr(lines[i], "FAIL") || strstr(lines[i], "ERROR") ||
		    strstr(lines[i], "MISSING") || strstr(lines[i], "EXITED"))
			color = 0x00ff6060;
		else if (strstr(lines[i], "OK") || strstr(lines[i], "READY") ||
			 strstr(lines[i], "RUNNING"))
			color = 0x0060ff90;
		draw_text(60, 170 + (i - start) * 54, 7, lines[i], color);
	}
	draw_test_button();
	draw_button();
}

static int draw_fbdev(const char *path)
{
	struct fb_var_screeninfo var;
	struct fb_fix_screeninfo fix;
	unsigned long len;
	void *map;
	int fd = open(path, O_RDWR);

	if (fd < 0)
		return -1;
	if (ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0 ||
	    ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0) {
		close(fd);
		return -1;
	}
	width = var.xres;
	height = var.yres;
	stride = fix.line_length / 4;
	len = (unsigned long)fix.line_length * var.yres;
	map = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (map == MAP_FAILED) {
		close(fd);
		return -1;
	}
	pixels = map;
	close(fd);
	used_fbdev = 1;
	return 0;
}

static int draw_mem(unsigned long addr)
{
	unsigned long len = (unsigned long)width * height * 4;
	void *map;
	int fd = open("/dev/mem", O_RDWR | O_SYNC);

	if (fd < 0)
		return -1;
	map = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, addr);
	close(fd);
	if (map == MAP_FAILED)
		return -1;
	pixels = map;
	stride = width;
	used_fbdev = 0;
	return 0;
}

static int dump_ppm(const char *path)
{
	FILE *f = fopen(path, "wb");
	if (!f)
		return -1;
	fprintf(f, "P6\n%u %u\n255\n", width, height);
	for (unsigned y = 0; y < height; y++) {
		for (unsigned x = 0; x < width; x++) {
			uint32_t p = pixels[y * stride + x];
			unsigned char rgb[3] = { (p >> 16) & 0xff, (p >> 8) & 0xff, p & 0xff };
			fwrite(rgb, 1, sizeof(rgb), f);
		}
	}
	fclose(f);
	return 0;
}

int main(int argc, char **argv)
{
	const char *fb = "/dev/fb0";
	const char *status_path = NULL;
	const char *dump_path = NULL;
	unsigned long addr = 0x67000000;
	int use_mem = 0;

	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--mem")) {
			use_mem = 1;
		} else if (!strcmp(argv[i], "--fake")) {
			fake_fb = 1;
		} else if (!strcmp(argv[i], "--status") && i + 1 < argc) {
			status_path = argv[++i];
		} else if (!strcmp(argv[i], "--dump") && i + 1 < argc) {
			dump_path = argv[++i];
		}
	}

	if (fake_fb) {
		pixels = calloc((size_t)width * height, sizeof(uint32_t));
		stride = width;
	} else if (use_mem) {
		if (draw_mem(addr) < 0)
			return 1;
	} else if (draw_fbdev(fb) < 0) {
		if (draw_mem(addr) < 0) {
			fprintf(stderr, "fbwrite: no framebuffer: %s\n", strerror(errno));
			return 1;
		}
	}

	if (status_path) {
		draw_status(status_path);
	} else {
		fill_rect(0, 0, width, height / 4, 0x00ff0000);
		fill_rect(0, height / 4, width, height / 4, 0x0000ff00);
		fill_rect(0, height / 2, width, height / 4, 0x000000ff);
		fill_rect(0, 3 * height / 4, width, height / 4, 0x00ffffff);
		fill_rect(0, height / 2 - 40, width, 80, 0x00000000);
		draw_text(80, height / 2 - 32, 8,
			  used_fbdev ? "DRM FB0 OK" : "MEM FALLBACK", 0x00ffffff);
	}

	if (dump_path && dump_ppm(dump_path) < 0)
		fprintf(stderr, "fbwrite: dump: %s\n", strerror(errno));

	if (used_fbdev && msync(pixels, (unsigned long)stride * height * 4, MS_SYNC) < 0)
		fprintf(stderr, "fbwrite: msync: %s\n", strerror(errno));
	return 0;
}
