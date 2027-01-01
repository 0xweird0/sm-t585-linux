/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/reboot.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#define UI_LOGO
#include "ui/ui.h"

#define MAX_IMAGES 8
#define MAX_ENTRIES (MAX_IMAGES + 7)
#define PATH_LEN 512
#define LABEL_LEN 96
#define SNOW_MS 50
#define HOLD_MS 700
#define MAX_ROWS 10
#define MAX_LINES 9
#define LOW_MB 150

enum entry_type {
	ENTRY_IMAGE,
	ENTRY_ANDROID,
	ENTRY_THEME,
	ENTRY_LOOK,
	ENTRY_INSTALL,
	ENTRY_RESCUE,
	ENTRY_RECOVERY,
	ENTRY_POWEROFF,
};

struct image {
	char path[PATH_LEN];
	char label[LABEL_LEN];
	char distro[64];
	char version[32];
	int is_default;
	int enabled;
	int broken;
	int errors;
	long long used, size, room;
	dev_t dev;
	ino_t ino;
};

struct entry {
	enum entry_type type;
	int image;
	char label[LABEL_LEN];
};

static struct image images[MAX_IMAGES];
static int nimages;
static struct entry entries[MAX_ENTRIES];
static int nentries;

static int selected;
static int timeout_secs = 15;
static int menu_enabled = 1;
static char default_name[128];
static char android_boot_name[128] = "BOOT-android-current.img";
static char root_dir[PATH_LEN] = "/mnt/data/linux";
static char out_path[PATH_LEN] = "/tmp/bootmenu-choice";
static int alive_fd = -1;
static int input_fds[16];
static int ninputs, max_input_fd = -1;
static char logo_word[128] = "0xWeird0";

static int touch_new, touching, touch_x, touch_y, drag_x, drag_y;
static enum { T_NONE, T_ROW, T_DRAG } touch;
static int down_row = -1, touch_slot;

static struct rect win;
static int row_h = 76;
static struct rect dirty;
static int countdown_active;
static enum { P_MAIN, P_ANDROID, P_DISTRO, P_INFO, P_DELETE, P_SURE, P_LOOK, P_NOTE } page;
static int pick;
static enum act {
	A_BACK, A_CLOSE, A_FLASH, A_START, A_NO_MODEM, A_DEFAULT, A_CHECK, A_DRIVERS,
	A_RENAME, A_INFO, A_DELETE, A_SURE, A_SNOW, A_LOOK,
} row_act[MAX_ROWS + 6];
static char rows[MAX_ROWS + 6][LABEL_LEN];
static int nrows;
static char lines[MAX_LINES][64];
static int nlines;
static char note_path[PATH_LEN];
static int snow = 1;
static long long hold_at;
static unsigned hold_key;
static long long deadline_ms;

static void log_msg(const char *fmt, ...)
{
	int fd = open("/cache/bootmenu.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
	va_list ap;

	if (fd < 0)
		return;
	va_start(ap, fmt);
	vdprintf(fd, fmt, ap);
	va_end(ap);
	dprintf(fd, "\n");
	close(fd);
}

static char *trim(char *s)
{
	char *e;

	while (*s && isspace((unsigned char)*s))
		s++;
	e = s + strlen(s);
	while (e > s && isspace((unsigned char)e[-1]))
		*--e = 0;
	return s;
}

static void copy_str(char *dst, size_t dst_len, const char *src)
{
	if (!dst_len)
		return;
	snprintf(dst, dst_len, "%s", src ? src : "");
}

static void label_from_path(const char *path, char *out, size_t out_len)
{
	const char *base = strrchr(path, '/');
	char *dot;

	base = base ? base + 1 : path;
	copy_str(out, out_len, base);
	dot = strrchr(out, '.');
	if (dot && !strcasecmp(dot, ".img"))
		*dot = 0;
	if (!out[0])
		copy_str(out, out_len, "Linux");
	out[0] = (char)toupper((unsigned char)out[0]);
}

static void read_meta(struct image *img)
{
	char meta[PATH_LEN + 16];
	char line[512];
	FILE *f;

	snprintf(meta, sizeof(meta), "%s.meta", img->path);
	f = fopen(meta, "r");
	if (!f) {
		label_from_path(img->path, img->label, sizeof(img->label));
		return;
	}
	while (fgets(line, sizeof(line), f)) {
		char *key, *val, *eq;

		key = trim(line);
		if (!*key || *key == '#')
			continue;
		eq = strchr(key, '=');
		if (!eq)
			continue;
		*eq = 0;
		val = trim(eq + 1);
		key = trim(key);
		if (!strcasecmp(key, "name") || !strcasecmp(key, "label"))
			copy_str(img->label, sizeof(img->label), val);
		else if (!strcasecmp(key, "distro"))
			copy_str(img->distro, sizeof(img->distro), val);
		else if (!strcasecmp(key, "version"))
			copy_str(img->version, sizeof(img->version), val);
		else if (!strcasecmp(key, "default"))
			img->is_default = atoi(val) != 0;
		else if (!strcasecmp(key, "enabled"))
			img->enabled = atoi(val) != 0;
	}
	fclose(f);
	if (!img->label[0]) {
		if (img->distro[0]) {
			char label[LABEL_LEN];
			snprintf(label, sizeof(label), "%s%s%s",
				 img->distro, img->version[0] ? " " : "", img->version);
			copy_str(img->label, sizeof(img->label), label);
		} else {
			label_from_path(img->path, img->label, sizeof(img->label));
		}
	}
}

static uint32_t le32(const unsigned char *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Only looks at the head of the file system, nothing is mounted */
static int read_ext4(struct image *img)
{
	unsigned char b[1024];
	int fd = open(img->path, O_RDONLY | O_CLOEXEC), shift;
	ssize_t n;

	if (fd < 0)
		return 0;
	n = pread(fd, b, sizeof(b), 1024);
	close(fd);
	if (n != (ssize_t)sizeof(b) || b[56] != 0x53 || b[57] != 0xef)
		return 0;
	shift = 10 + (le32(b + 24) & 7);
	img->size = (long long)le32(b + 4) << shift;
	img->room = (long long)le32(b + 12) << shift;
	img->errors = b[58] & 2 || le32(b + 0x194);
	return 1;
}

static const char *problem(const struct image *img)
{
	if (img->broken)
		return "The file is damaged, it does not open.";
	if (img->errors)
		return "Linux found errors in its files.";
	if (img->size && img->room >> 20 < LOW_MB)
		return "It is almost full.";
	return NULL;
}

static int add_image(const char *path, int must_open)
{
	struct stat st;
	struct image *img;

	if (nimages >= MAX_IMAGES)
		return 0;
	if (stat(path, &st) < 0 || !S_ISREG(st.st_mode))
		return 0;
	for (int i = 0; i < nimages; i++)
		if (images[i].dev == st.st_dev && images[i].ino == st.st_ino)
			return 0;
	img = &images[nimages];
	memset(img, 0, sizeof(*img));
	copy_str(img->path, sizeof(img->path), path);
	img->enabled = 1;
	img->dev = st.st_dev;
	img->ino = st.st_ino;
	img->used = (long long)st.st_blocks * 512;
	if (!read_ext4(img)) {
		log_msg("scan: not ext4 %s", path);
		if (must_open)
			return 0;
		img->broken = 1;
	}
	read_meta(img);
	if (!img->enabled) {
		log_msg("scan: disabled %s", path);
		return 0;
	}
	nimages++;
	log_msg("scan: image %s label=%s", path, img->label);
	return 1;
}

static void scan_dir(const char *dir, int must_open)
{
	DIR *d = opendir(dir);
	struct dirent *de;

	if (!d) {
		log_msg("scan: opendir %s failed errno=%d", dir, errno);
		return;
	}
	while ((de = readdir(d))) {
		char path[PATH_LEN];
		const char *dot;

		if (de->d_name[0] == '.')
			continue;
		dot = strrchr(de->d_name, '.');
		if (!dot || strcasecmp(dot, ".img"))
			continue;
		snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
		add_image(path, must_open);
	}
	closedir(d);
}

static int image_cmp(const void *a, const void *b)
{
	const struct image *ia = a;
	const struct image *ib = b;
	return strcasecmp(ia->label, ib->label);
}

static int name_matches(const struct image *img, const char *name)
{
	const char *base = strrchr(img->path, '/');
	const char *nbase = strrchr(name, '/');
	char base_copy[PATH_LEN];
	char name_copy[PATH_LEN];
	char *dot;

	base = base ? base + 1 : img->path;
	nbase = nbase ? nbase + 1 : name;
	copy_str(base_copy, sizeof(base_copy), base);
	copy_str(name_copy, sizeof(name_copy), nbase);
	dot = strrchr(base_copy, '.');
	if (dot && !strcasecmp(dot, ".img"))
		*dot = 0;
	dot = strrchr(name_copy, '.');
	if (dot && !strcasecmp(dot, ".img"))
		*dot = 0;
	return !strcasecmp(name, base_copy) || !strcasecmp(name_copy, base_copy) ||
	       !strcasecmp(name, img->path) || !strcasecmp(name, img->label);
}

static void read_config(void)
{
	char conf[PATH_LEN + 32];
	char line[512];
	FILE *f;

	snprintf(conf, sizeof(conf), "%s/bootmenu.conf", root_dir);
	f = fopen(conf, "r");
	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		char *key, *val, *eq;

		key = trim(line);
		if (!*key || *key == '#')
			continue;
		eq = strchr(key, '=');
		if (!eq)
			continue;
		*eq = 0;
		val = trim(eq + 1);
		key = trim(key);
		if (!strcasecmp(key, "enabled"))
			menu_enabled = atoi(val) != 0;
		else if (!strcasecmp(key, "timeout"))
			timeout_secs = atoi(val);
		else if (!strcasecmp(key, "default"))
			copy_str(default_name, sizeof(default_name), val);
		else if (!strcasecmp(key, "logo"))
			copy_str(logo_word, sizeof(logo_word), val);
		else if (!strcasecmp(key, "theme"))
			ui_theme(val);
		else if (!strcasecmp(key, "snow"))
			snow = atoi(val) != 0;
		else if (!strcasecmp(key, "android_boot"))
			copy_str(android_boot_name, sizeof(android_boot_name), val);
	}
	fclose(f);
	log_msg("config: enabled=%d timeout=%d default=%s android_boot=%s", menu_enabled,
		timeout_secs, default_name[0] ? default_name : "(auto)",
		android_boot_name[0] ? android_boot_name : "(none)");
}

static void android_path(char *buf, size_t len)
{
	if (android_boot_name[0] == '/')
		copy_str(buf, len, android_boot_name);
	else
		snprintf(buf, len, "%s/%s", root_dir, android_boot_name);
}

static void build_entries(void)
{
	char apath[PATH_LEN * 2];

	nentries = 0;
	for (int i = 0; i < nimages; i++) {
		entries[nentries].type = ENTRY_IMAGE;
		entries[nentries].image = i;
		copy_str(entries[nentries].label, sizeof(entries[nentries].label), images[i].label);
		nentries++;
	}
	android_path(apath, sizeof(apath));
	if (access(apath, R_OK) == 0) {
		entries[nentries].type = ENTRY_ANDROID;
		entries[nentries].image = -1;
		copy_str(entries[nentries].label, sizeof(entries[nentries].label), "Flash Android boot");
		nentries++;
	}
	if (access("/bin/charger", X_OK) == 0) {
		entries[nentries].type = ENTRY_THEME;
		entries[nentries].image = -1;
		copy_str(entries[nentries].label, sizeof(entries[nentries].label), "Charging look");
		nentries++;
	}
	entries[nentries].type = ENTRY_LOOK;
	entries[nentries].image = -1;
	copy_str(entries[nentries].label, sizeof(entries[nentries].label), "Menu look");
	nentries++;
	snprintf(apath, sizeof(apath), "%s/installer/install.sh", root_dir);
	if (access(apath, R_OK) == 0) {
		entries[nentries].type = ENTRY_INSTALL;
		entries[nentries].image = -1;
		copy_str(entries[nentries].label, sizeof(entries[nentries].label), "Install a distro");
		nentries++;
	}
	entries[nentries].type = ENTRY_RESCUE;
	copy_str(entries[nentries].label, sizeof(entries[nentries].label), "Rescue shell");
	nentries++;
	entries[nentries].type = ENTRY_RECOVERY;
	copy_str(entries[nentries].label, sizeof(entries[nentries].label), "Reboot to recovery");
	nentries++;
	entries[nentries].type = ENTRY_POWEROFF;
	copy_str(entries[nentries].label, sizeof(entries[nentries].label), "Power off");
	nentries++;
}

static int find_default(void)
{
	if (default_name[0])
		for (int i = 0; i < nimages; i++)
			if (!images[i].broken && name_matches(&images[i], default_name))
				return i;
	for (int i = 0; i < nimages; i++)
		if (!images[i].broken && images[i].is_default)
			return i;
	for (int i = 0; i < nimages; i++)
		if (!images[i].broken)
			return i;
	return -1;
}

static void scan(void)
{
	char dir[PATH_LEN + 32];

	nimages = 0;
	scan_dir(root_dir, 1);
	snprintf(dir, sizeof(dir), "%s/images", root_dir);
	scan_dir(dir, 0);
	qsort(images, nimages, sizeof(images[0]), image_cmp);
	build_entries();
}

/* key=value in bootmenu.conf, the other lines stay */
static int conf_set(const char *key, const char *val)
{
	char path[PATH_LEN + 32], new[PATH_LEN + 40], line[512];
	size_t n = strlen(key);
	FILE *in, *out;
	int fd, bad, ends = 1;

	snprintf(path, sizeof(path), "%s/bootmenu.conf", root_dir);
	snprintf(new, sizeof(new), "%s.new", path);
	fd = open(new, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	out = fd < 0 ? NULL : fdopen(fd, "w");
	if (!out)
		return -1;
	in = fopen(path, "r");
	while (in && fgets(line, sizeof(line), in)) {
		if (ends && !strncmp(line, key, n) && line[n + strspn(line + n, " \t")] == '=') {
			ends = strchr(line, '\n') != NULL;
			continue;
		}
		ends = strchr(line, '\n') != NULL;
		fputs(line, out);
	}
	bad = in && ferror(in);
	if (in)
		fclose(in);
	fprintf(out, "%s%s=%s\n", ends ? "" : "\n", key, val);
	bad |= fflush(out) || ferror(out) || fsync(fd);
	bad |= fclose(out) != 0;
	if (bad || rename(new, path)) {
		log_msg("config: %s not saved errno=%d", key, errno);
		unlink(new);
		return -1;
	}
	log_msg("config: %s=%s", key, val);
	return 0;
}

static void add_row(enum act act, const char *label)
{
	row_act[nrows] = act;
	copy_str(rows[nrows++], LABEL_LEN, label);
}

static void __attribute__((format(printf, 1, 2))) add_line(const char *fmt, ...)
{
	va_list ap;

	if (nlines == MAX_LINES)
		return;
	va_start(ap, fmt);
	vsnprintf(lines[nlines++], sizeof(lines[0]), fmt, ap);
	va_end(ap);
}

static const struct image *held(void)
{
	return &images[entries[selected].image];
}

static void gb(char *s, size_t len, long long n)
{
	if (n >> 30)
		snprintf(s, len, "%lld.%lld GB", n >> 30, (n >> 20) % 1024 * 10 / 1024);
	else
		snprintf(s, len, "%lld MB", n >> 20);
}

static void read_note(void)
{
	FILE *f = fopen(note_path, "r");
	char line[128];

	while (f && fgets(line, sizeof(line), f))
		add_line("%.63s", trim(line));
	if (f)
		fclose(f);
	unlink(note_path);
}

static void open_page(int p)
{
	const struct image *img = p >= P_DISTRO && p <= P_SURE ? held() : NULL;
	const char *bad = img ? problem(img) : NULL;
	char a[32], b[32];

	page = p;
	pick = nrows = nlines = 0;
	countdown_active = 0;
	hold_at = 0;
	switch (page) {
	case P_MAIN:
		break;
	case P_ANDROID:
		add_line("This replaces the boot partition with:");
		add_line("%.57s", android_boot_name);
		add_line("Then the tablet starts Android.");
		add_row(A_CLOSE, "Cancel");
		add_row(A_FLASH, "Flash and restart");
		break;
	case P_DISTRO:
		if (bad)
			add_line("%s", bad);
		if (!img->broken) {
			add_row(A_START, "Start");
			add_row(A_NO_MODEM, "Start without modem");
			if (selected != find_default())
				add_row(A_DEFAULT, "Make default");
			add_row(A_CHECK, "Check and fix");
			add_row(A_DRIVERS, "Reinstall drivers");
		}
		add_row(A_RENAME, "Rename");
		add_row(A_INFO, "Info");
		add_row(A_DELETE, "Delete");
		add_row(A_CLOSE, "Back");
		break;
	case P_INFO:
		if (img->distro[0])
			add_line("System   %s %s", img->distro, img->version);
		add_line("File     %.48s", strrchr(img->path, '/') + 1);
		gb(a, sizeof(a), img->used);
		add_line("Takes    %s of the tablet", a);
		if (!img->broken) {
			gb(a, sizeof(a), img->room);
			gb(b, sizeof(b), img->size);
			add_line("Free     about %s of %s", a, b);
		}
		add_line("Default  %s", selected == find_default() ? "yes" : "no");
		add_line("%s", bad ? bad : "No problem found.");
		add_row(A_BACK, "Back");
		break;
	case P_DELETE:
		gb(a, sizeof(a), img->used);
		add_line("This deletes the system and all files in it.");
		add_line("It gives back %s.", a);
		add_row(A_BACK, "Cancel");
		add_row(A_DELETE, "Delete");
		break;
	case P_SURE:
		/* The other way round, so a double tap does not delete */
		add_line("Really? It cannot be undone.");
		add_row(A_SURE, "Delete it for ever");
		add_row(A_BACK, "Cancel");
		pick = 1;
		break;
	case P_LOOK:
		for (int i = 0; i < THEMES; i++) {
			snprintf(a, sizeof(a), "%c%s%s", toupper(themes[i].name[0]), themes[i].name + 1,
				 i == theme ? " - now" : "");
			add_row(A_LOOK + i, a);
		}
		add_row(A_SNOW, snow ? "Snow: on" : "Snow: off");
		add_row(A_CLOSE, "Back");
		pick = theme;
		break;
	case P_NOTE:
		read_note();
		add_row(A_CLOSE, "Okay");
		break;
	}
}

#define LOGO_H	350
#define FOOT_H	92

static struct rect logo_box(void)
{
	return (struct rect){ win.x + PAD, win.y + BAR_H + BORDER, win.w - 2 * PAD, LOGO_H };
}

static struct rect list_box(void)
{
	struct rect r = logo_box();

	r.y += LOGO_H + 44;
	r.h = win.y + win.h - FOOT_H - r.y;
	return r;
}

static struct rect foot(void)
{
	return (struct rect){ win.x + PAD, win.y + win.h - FOOT_H, win.w - 2 * PAD, FOOT_H - BORDER };
}

static int row_count(void)
{
	return page == P_MAIN ? nentries : nrows;
}

static struct rect row_rect(int i)
{
	struct rect r = list_box();
	int skip = page != P_MAIN && nlines ? nlines * 42 + 34 : 0, h = row_h;

	if (page != P_MAIN)
		h = imin(76, (r.h - 98 - 20 - skip) / imax(1, nrows));
	return (struct rect){ r.x + 26, r.y + 98 + skip + i * h, r.w - 52, h };
}

static int row_at(int x, int y)
{
	for (int i = 0; i < row_count(); i++)
		if (inside(row_rect(i), x, y))
			return i;
	return -1;
}

static void place_window(void)
{
	int need = BORDER + BAR_H + LOGO_H + 44 + 98 + 34 + FOOT_H;

	win.w = imin(940, W - 60);
	while (need + imax(nentries, 9) * row_h > H - 60 && row_h > 48)
		row_h -= 2;
	win.h = imin(H, imax(1200, need + imax(nentries, 9) * row_h));
	win.x = (W - win.w) / 2;
	win.y = (H - win.h) / 2;
}

static void row_label(int i, int room, char *out, size_t len)
{
	const struct entry *e = &entries[i];
	int def = nimages > 0 && e->type == ENTRY_IMAGE && e->image == find_default();

	int bad = e->type == ENTRY_IMAGE && problem(&images[e->image]);

	snprintf(out, len, "%s%s%s", e->label, def ? " - default" : "", bad ? " - problem" : "");
	if ((int)strlen(out) > room && bad)
		snprintf(out, len, "%.*s - problem", imax(1, room - 10), e->label);
	if ((int)strlen(out) > room)
		copy_str(out, len, e->label);
	if ((int)strlen(out) > room && room > 3)
		strcpy(out + room - 3, "...");
}

static void draw_row(int i, const char *label, int chosen)
{
	struct rect r = row_rect(i);
	int y = r.y + (r.h - 36) / 2;
	uint32_t c = chosen ? C_DARK : C_TEXT;

	if (chosen)
		fill(r, C_LINE);
	text(F_ROW, r.x + 22, y, chosen ? "[X]" : "[ ]", c);
	text(F_ROW, r.x + 22 + 4 * 18, y, label, c);
}

static void page_title(char *s, size_t len, int room)
{
	static const char *const names[] = {
		[P_MAIN] = "BOOT MENU", [P_ANDROID] = "FLASH ANDROID BOOT?",
		[P_LOOK] = "MENU LOOK", [P_NOTE] = "RESULT",
	};

	if (page == P_NOTE && !nrows)
		snprintf(s, len, S_RIGHT " WORKING");
	else if (names[page])
		snprintf(s, len, S_RIGHT " %s", names[page]);
	else
		snprintf(s, len, S_RIGHT " %s%.*s%s", page == P_DELETE || page == P_SURE ? "DELETE " : "",
			 imax(1, room - 10), held()->label, page == P_DELETE || page == P_SURE ? "?" : "");
}

static void draw_scene(void)
{
	struct rect list = list_box();
	int room = (row_rect(0).w - 44) / 18 - 4;
	char s[160];

	lay(wall, clip);
	draw_window(win);
	draw_min(bar_button(win, 2));
	draw_max(bar_button(win, 1));
	text_in(F_KEY, bar_button(win, 0), S_CROSS, C_TEXT);
	if (cross(logo_box(), clip).h) {
		int flakes = logo.flakes;

		logo.flakes = snow ? flakes : 0;
		draw_logo(logo_box());
		logo.flakes = flakes;
	}

	draw_box(list, mix(C_INK, C_LINE, 218));
	page_title(s, sizeof(s), (list.w - 76) / 18);
	text(F_BOLD, list.x + 38, list.y + 36, s, C_LINE);
	if (page != P_MAIN) {
		for (int i = 0; i < nlines; i++) {
			snprintf(s, sizeof(s), "%.*s", (list.w - 76) / 16, lines[i]);
			text(F_TERM, list.x + 38, list.y + 104 + i * 42, s, C_TEXT);
		}
		for (int i = 0; i < nrows; i++)
			draw_row(i, rows[i], i == pick);
	} else {
		for (int i = 0; i < nentries; i++) {
			row_label(i, room, s, sizeof(s));
			draw_row(i, s, i == selected);
		}
	}
	if (countdown_active)
		snprintf(s, sizeof(s), "Starts in %d s. Touch or a key stops that.",
			 imax(0, (int)((deadline_ms - now_ms() + 999) / 1000)));
	else if (page == P_MAIN && nimages)
		snprintf(s, sizeof(s), "Tap starts. Hold a distro for its options.");
	else
		snprintf(s, sizeof(s), "Volume keys move, power button chooses. Or tap.");
	text_in(F_SMALL, foot(), s, C_DIM);
}

static void redraw(struct rect r)
{
	clip = cross(r, (struct rect){ 0, 0, W, H });
	draw_scene();
	ui_flush(clip);
	clip = (struct rect){ 0, 0, W, H };
}

static int write_choice(const char *what, const char *path)
{
	char s[PATH_LEN + 32];
	int fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	ssize_t n;

	if (fd < 0) {
		log_msg("choice: open %s failed errno=%d", out_path, errno);
		return -1;
	}
	snprintf(s, sizeof(s), "%s%s\n", what, path);
	n = write(fd, s, strlen(s));
	fsync(fd);
	close(fd);
	if (n != (ssize_t)strlen(s)) {
		log_msg("choice: write failed errno=%d", errno);
		return -1;
	}
	log_msg("choice: %s%s", what, path);
	return 0;
}

static void delete_image(void)
{
	char meta[PATH_LEN + 16], path[PATH_LEN];
	int bad;

	copy_str(path, sizeof(path), held()->path);
	snprintf(meta, sizeof(meta), "%s.meta", path);
	bad = unlink(path);
	log_msg("delete: %s rc=%d errno=%d", path, bad, bad ? errno : 0);
	if (!bad)
		unlink(meta);
	sync();
	scan();
	selected = imax(0, find_default());
	open_page(P_NOTE);
	nlines = 0;
	add_line(bad ? "It could not be deleted." : "It is deleted.");
}

static int choose_row(void)
{
	const struct image *img = page >= P_DISTRO && page <= P_SURE ? held() : NULL;
	enum act act = row_act[pick];
	const char *what = act == A_NO_MODEM ? "nomodem " : act == A_CHECK ? "check " :
			   act == A_DRIVERS ? "drivers " : act == A_RENAME ? "rename " : "";

	switch (act) {
	case A_CLOSE:
		open_page(P_MAIN);
		return -2;
	case A_BACK:
		open_page(P_DISTRO);
		return -2;
	case A_FLASH:
		log_msg("choice: flash android boot");
		return 13;
	case A_START:
		return write_choice("", img->path) == 0 ? 0 : 2;
	case A_NO_MODEM:
	case A_CHECK:
	case A_DRIVERS:
	case A_RENAME:
		if (write_choice(what, img->path))
			return 2;
		if (act == A_CHECK || act == A_DRIVERS) {
			/* The init script works now, this stays on the screen */
			open_page(P_NOTE);
			nrows = nlines = 0;
			add_line("One moment ...");
			redraw((struct rect){ 0, 0, W, H });
		}
		return 16;
	case A_DEFAULT:
		if (!conf_set("default", strrchr(img->path, '/') + 1))
			copy_str(default_name, sizeof(default_name), strrchr(img->path, '/') + 1);
		open_page(P_MAIN);
		return -2;
	case A_INFO:
		open_page(P_INFO);
		return -2;
	case A_DELETE:
		open_page(page == P_DELETE ? P_SURE : P_DELETE);
		return -2;
	case A_SURE:
		delete_image();
		return -2;
	case A_SNOW:
		snow = !snow;
		conf_set("snow", snow ? "1" : "0");
		act = pick;
		open_page(P_LOOK);
		pick = act;
		return -2;
	default:
		theme = act - A_LOOK;
		conf_set("theme", themes[theme].name);
		if (ui_backdrop())
			log_msg("out of memory");
		open_page(P_LOOK);
		dirty = (struct rect){ 0, 0, W, H };
		return -2;
	}
}

static int choose_entry(void)
{
	struct entry *e;

	if (selected < 0 || selected >= nentries)
		return 2;
	if (page != P_MAIN)
		return choose_row();
	e = &entries[selected];
	switch (e->type) {
	case ENTRY_IMAGE:
		if (images[e->image].broken) {
			open_page(P_DISTRO);
			return -2;
		}
		return write_choice("", images[e->image].path) == 0 ? 0 : 2;
	case ENTRY_ANDROID:
		log_msg("confirm: android boot flash");
		open_page(P_ANDROID);
		return -2;
	case ENTRY_LOOK:
		open_page(P_LOOK);
		return -2;
	case ENTRY_THEME:
		log_msg("choice: charging theme");
		return 14;
	case ENTRY_INSTALL:
		log_msg("choice: install a distro");
		return 15;
	case ENTRY_RESCUE:
		log_msg("choice: rescue shell");
		return 10;
	case ENTRY_RECOVERY:
		log_msg("choice: recovery");
#ifndef TESTING
		sync();
		syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
			LINUX_REBOOT_CMD_RESTART2, "recovery");
		log_msg("recovery syscall failed errno=%d", errno);
		execl("/bin/busybox", "busybox", "reboot", "-f", NULL);
#endif
		return 11;
	case ENTRY_POWEROFF:
		log_msg("choice: poweroff");
		return 12;
	}
	return 2;
}

static void open_inputs(void)
{
	for (int i = 0; i < 16; i++) {
		char path[32];
		int fd;

		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		fd = open(path, O_RDONLY | O_NONBLOCK);
#ifdef TESTING
		if (fd >= 0)
			close(fd);
		if (i)
			break;
		fd = open(getenv("TEST_INPUT"), O_RDWR | O_NONBLOCK);
#endif
		if (fd >= 0) {
			input_fds[ninputs++] = fd;
			if (fd > max_input_fd)
				max_input_fd = fd;
		}
	}
	log_msg("input: %d devices", ninputs);
}

static void close_inputs(void)
{
	for (int i = 0; i < ninputs; i++)
		close(input_fds[i]);
	ninputs = 0;
}

static void move_selection(int delta)
{
	if (nentries <= 0)
		return;
	selected = (selected + delta + nentries) % nentries;
	countdown_active = 0;
	log_msg("select: %d %s", selected, entries[selected].label);
}

static int handle_key(unsigned code, int value)
{
	/* On a distro the button waits: short starts it, long opens its options */
	if (!value && code == hold_key && hold_at) {
		hold_at = 0;
		return choose_entry();
	}
	if (value != 1)
		return -1;
	countdown_active = 0;
	hold_at = 0;
	switch (code) {
	case KEY_UP:
	case KEY_VOLUMEUP:
	case KEY_DOWN:
	case KEY_VOLUMEDOWN:
		if (page != P_MAIN)
			pick = (pick + (code == KEY_UP || code == KEY_VOLUMEUP ? nrows - 1 : 1)) % nrows;
		else
			move_selection(code == KEY_UP || code == KEY_VOLUMEUP ? -1 : 1);
		return -2;
	case KEY_ENTER:
	case KEY_KPENTER:
	case KEY_POWER:
		if (page == P_MAIN && entries[selected].type == ENTRY_IMAGE) {
			hold_key = code;
			hold_at = now_ms() + HOLD_MS;
			return -2;
		}
		return choose_entry();
	case KEY_ESC:
	case KEY_BACK:
		open_page(page >= P_INFO && page <= P_SURE ? P_DISTRO : P_MAIN);
		return -2;
	}
	return -2;
}

static int touch_sync(void)
{
	struct rect old = win;
	int row;

	if (touch_new) {
		struct rect bar = { win.x, win.y, win.w, BAR_H };

		touch_new = 0;
		countdown_active = 0;
		down_row = row_at(touch_x, touch_y);
		touch = T_NONE;
		hold_at = 0;
		if (down_row >= 0) {
			touch = T_ROW;
			if (page == P_MAIN && entries[down_row].type == ENTRY_IMAGE) {
				hold_key = 0;
				hold_at = now_ms() + HOLD_MS;
			}
		} else if (inside(bar, touch_x, touch_y) || inside(logo_box(), touch_x, touch_y)) {
			touch = T_DRAG;
			drag_x = touch_x - win.x;
			drag_y = touch_y - win.y;
		}
		if (touching)
			return -2;
	}
	if (touch == T_DRAG) {
		win.x = clamp(touch_x - drag_x, 0, W - win.w);
		win.y = clamp(touch_y - drag_y, 0, H - win.h);
		if (win.x != old.x || win.y != old.y)
			dirty = join(dirty, join(grow(old, SHADOW), grow(win, SHADOW)));
	}
	if (touching)
		return -1;
	hold_at = 0;
	row = touch == T_ROW ? row_at(touch_x, touch_y) : -1;
	touch = T_NONE;
	if (row < 0 || row != down_row)
		return -1;
	if (page != P_MAIN)
		pick = row;
	else
		selected = row;
	return choose_entry();
}

static int handle_event(const struct input_event *ev)
{
	static int changed;

	if (ev->type == EV_ABS) {
		if (ev->code == ABS_MT_SLOT)
			touch_slot = ev->value;
		else if (touch_slot)
			return -1;
		else if (ev->code == ABS_MT_POSITION_X)
			touch_x = ev->value;
		else if (ev->code == ABS_MT_POSITION_Y)
			touch_y = ev->value;
		else if (ev->code == ABS_MT_TRACKING_ID) {
			touching = ev->value >= 0;
			touch_new |= touching;
		}
		changed = 1;
	} else if (ev->type == EV_SYN && ev->code == SYN_REPORT && changed) {
		changed = 0;
		return touch_sync();
	} else if (ev->type == EV_KEY && ev->code < BTN_MISC) {
		return handle_key(ev->code, ev->value);
	}
	return -1;
}

static void hold(void)
{
	if (!hold_at || now_ms() < hold_at)
		return;
	hold_at = 0;
	if (!hold_key) {
		if (touch != T_ROW || row_at(touch_x, touch_y) != down_row)
			return;
		selected = down_row;
		touch = T_NONE;
	}
	log_msg("hold: %s", entries[selected].label);
	open_page(P_DISTRO);
	dirty = join(dirty, win);
}

/* The init script stops the menu when this number stays the same */
static void still_alive(void)
{
	static long long last;
	long long now = now_ms() / 1000;
	char buf[24];
	int n;

	if (alive_fd < 0 || now == last)
		return;
	last = now;
	n = snprintf(buf, sizeof(buf), "%012lld\n", now);
	if (pwrite(alive_fd, buf, n, 0) != n)
		log_msg("alive: write failed errno=%d", errno);
}

static void usage(const char *argv0)
{
	fprintf(stderr,
		"usage: %s [--root DIR] [--out FILE] [--alive FILE] [--note FILE] [--timeout SECONDS] [--list | --default]\n",
		argv0);
}

int main(int argc, char **argv)
{
	int arg_timeout = -1;
	int list_only = 0;
	int default_only = 0;
	int rc = 2;
	long long last;

	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--root") && i + 1 < argc)
			copy_str(root_dir, sizeof(root_dir), argv[++i]);
		else if (!strcmp(argv[i], "--out") && i + 1 < argc)
			copy_str(out_path, sizeof(out_path), argv[++i]);
		else if (!strcmp(argv[i], "--timeout") && i + 1 < argc)
			arg_timeout = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--note") && i + 1 < argc)
			copy_str(note_path, sizeof(note_path), argv[++i]);
		else if (!strcmp(argv[i], "--list"))
			list_only = 1;
		else if (!strcmp(argv[i], "--default"))
			default_only = 1;
		else if (!strcmp(argv[i], "--alive") && i + 1 < argc)
			alive_fd = open(argv[++i], O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
		else if (!strcmp(argv[i], "--help")) {
			usage(argv[0]);
			return 0;
		} else {
			usage(argv[0]);
			return 2;
		}
	}

	signal(SIGHUP, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);
	signal(SIGTTIN, SIG_IGN);
	signal(SIGTTOU, SIG_IGN);

	read_config();
	if (arg_timeout >= 0)
		timeout_secs = arg_timeout;

	scan();
	selected = imax(0, find_default());
	if (nentries > 0)
		selected = selected < nentries ? selected : 0;

	if (list_only) {
		for (int i = 0; i < nimages; i++)
			printf("%s\t%s\n", images[i].path, images[i].label);
		return 0;
	}
	if (default_only) {
		if (find_default() >= 0)
			puts(images[find_default()].path);
		return 0;
	}
	if (!menu_enabled) {
		log_msg("menu disabled by config");
		return 2;
	}
	if (ui_open() < 0) {
		log_msg("no screen, errno=%d", errno);
		return 2;
	}

	open_inputs();
	countdown_active = timeout_secs > 0 && find_default() >= 0;
	log_msg("start: images=%d entries=%d selected=%d timeout=%d", nimages,
		nentries, selected, timeout_secs);

	place_window();
	if (note_path[0] && !access(note_path, R_OK))
		open_page(P_NOTE);
	if (ui_backdrop() || logo_init(logo_word, logo_box().w, LOGO_H)) {
		log_msg("out of memory");
		goto out;
	}
	deadline_ms = now_ms() + (long long)timeout_secs * 1000;
	redraw((struct rect){ 0, 0, W, H });
	log_msg("shown");
	last = now_ms();
	for (;;) {
		struct timeval tv = { 0, 0 };
		long long now = now_ms();
		int wait = (int)(last + SNOW_MS - now);
		fd_set set;
		int n;

		still_alive();
		hold();
		FD_ZERO(&set);
		for (int i = 0; i < ninputs; i++)
			FD_SET(input_fds[i], &set);
		tv.tv_usec = clamp(wait, 0, SNOW_MS) * 1000;
		n = select(max_input_fd + 1, &set, NULL, NULL, &tv);
		if (n < 0 && errno != EINTR) {
			log_msg("select failed errno=%d", errno);
			break;
		}
		for (int i = 0; n > 0 && i < ninputs; i++) {
			struct input_event ev;

			if (!FD_ISSET(input_fds[i], &set))
				continue;
			while (read(input_fds[i], &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
				int r = handle_event(&ev);

				if (r >= 0) {
					rc = r;
					goto out;
				}
				if (r == -2)
					dirty = join(dirty, win);
			}
		}
		if (countdown_active && now_ms() >= deadline_ms) {
			countdown_active = 0;
			log_msg("timeout: selecting %d %s", selected,
				selected < nentries ? entries[selected].label : "?");
			rc = choose_entry();
			if (rc != -2)
				break;
			rc = 2;
			dirty = win;
		}
		if (dirty.w) {
			redraw(dirty);
			dirty.w = 0;
		}
		now = now_ms();
		if (now - last >= SNOW_MS) {
			if (snow) {
				logo_step(imin(100, (int)(now - last)) / 1000.f);
				redraw(logo_box());
			}
			last = now;
			if (countdown_active)
				redraw(foot());
		}
	}
out:
	close_inputs();
	log_msg("exit: rc=%d", rc);
	return rc;
}
