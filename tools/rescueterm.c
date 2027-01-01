// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <linux/reboot.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "ui/ui.h"

#define CW 16
#define CH 32
#define KB_ROWS 6
#define KB_TOP 40
#define ACTS_H 126
#define MAX_COLS 128
#define MAX_ROWS 80
#define HISTORY 1000
#define MAX_SLOTS 10
#define MAX_INPUTS 16
#define GAP 5
#define EDGE 18
#define PINCH 70
#define WIFI_SHELL_FLAG "/tmp/wifi-shell"

enum { TERM, KEYS };

static struct rect win[2];
static int hidden;
static const int min_w[] = { 760, 720 }, min_h[] = { 420, 430 };
static struct rect dirty;

static void soil(struct rect r)
{
	dirty = join(dirty, r);
}

static struct rect term_box(void)
{
	const struct rect *w = &win[TERM];

	return (struct rect){ w->x + PAD, w->y + BAR_H + BORDER, w->w - 2 * PAD,
			      w->h - BAR_H - ACTS_H - 2 * BORDER };
}

static struct rect term_text(void)
{
	struct rect b = term_box();

	return (struct rect){ b.x + 24, b.y + 20, b.w - 48, b.h - 40 };
}

struct cell {
	unsigned char c;
	unsigned char rev;
};

static struct cell screen[MAX_ROWS][MAX_COLS];
static struct cell shown[MAX_ROWS][MAX_COLS];
static struct cell history[HISTORY][MAX_COLS];
static int hist_len, hist_next, view;
static int cols, rows, cx, cy, save_x, save_y, wrap_next, reverse;
static int top, bottom;
static int pty_fd = -1;
static pid_t shell_pid;

static int insert;

static void blank(struct cell *c, int n)
{
	for (int i = 0; i < n; i++) {
		c[i].c = ' ';
		c[i].rev = 0;
	}
}

static void scroll_up(int from, int n)
{
	for (; n > 0; n--) {
		if (from == 0) {
			memcpy(history[hist_next], screen[0], sizeof(screen[0]));
			hist_next = (hist_next + 1) % HISTORY;
			if (hist_len < HISTORY)
				hist_len++;
		}
		memmove(screen[from], screen[from + 1],
			(size_t)(bottom - from) * sizeof(screen[0]));
		blank(screen[bottom], MAX_COLS);
	}
}

static void scroll_down(int from, int n)
{
	for (; n > 0; n--) {
		memmove(screen[from + 1], screen[from],
			(size_t)(bottom - from) * sizeof(screen[0]));
		blank(screen[from], MAX_COLS);
	}
}

static void line_feed(void)
{
	if (cy == bottom)
		scroll_up(top, 1);
	else if (cy < rows - 1)
		cy++;
}

static void term_reset(void)
{
	for (int r = 0; r < MAX_ROWS; r++)
		blank(screen[r], MAX_COLS);
	cx = cy = save_x = save_y = wrap_next = reverse = insert = top = 0;
	bottom = rows - 1;
}

static void send_bytes(const char *s, size_t n)
{
	while (pty_fd >= 0 && n) {
		ssize_t w = write(pty_fd, s, n);

		if (w <= 0) {
			if (w < 0 && errno == EINTR)
				continue;
			return;
		}
		s += w;
		n -= (size_t)w;
	}
}

static void csi(char cmd, const int *arg, int n, int private)
{
	int a = n > 0 ? arg[0] : 0, one = a > 0 ? a : 1;
	char reply[32];

	if ((cmd == 'h' || cmd == 'l') && !private && a == 4)
		insert = cmd == 'h';
	if (private)
		return;
	wrap_next = 0;
	switch (cmd) {
	case 'A': cy = clamp(cy - one, 0, rows - 1); break;
	case 'B': cy = clamp(cy + one, 0, rows - 1); break;
	case 'C': cx = clamp(cx + one, 0, cols - 1); break;
	case 'D': cx = clamp(cx - one, 0, cols - 1); break;
	case 'G': cx = clamp(one - 1, 0, cols - 1); break;
	case 'd': cy = clamp(one - 1, 0, rows - 1); break;
	case 'H':
	case 'f':
		cy = clamp(one - 1, 0, rows - 1);
		cx = clamp((n > 1 && arg[1] > 0 ? arg[1] : 1) - 1, 0, cols - 1);
		break;
	case 'J':
		if (a == 0) {
			blank(&screen[cy][cx], MAX_COLS - cx);
			for (int r = cy + 1; r < rows; r++)
				blank(screen[r], MAX_COLS);
		} else {
			for (int r = 0; r < (a == 1 ? cy : rows); r++)
				blank(screen[r], MAX_COLS);
			if (a == 1)
				blank(screen[cy], cx + 1);
		}
		break;
	case 'K':
		if (a == 0)
			blank(&screen[cy][cx], MAX_COLS - cx);
		else
			blank(screen[cy], a == 1 ? cx + 1 : MAX_COLS);
		break;
	case 'P':
		one = clamp(one, 1, cols - cx);
		memmove(&screen[cy][cx], &screen[cy][cx + one],
			(size_t)(cols - cx - one) * sizeof(struct cell));
		blank(&screen[cy][cols - one], one);
		break;
	case 'X': blank(&screen[cy][cx], clamp(one, 1, cols - cx)); break;
	case '@':
		one = clamp(one, 1, cols - cx);
		memmove(&screen[cy][cx + one], &screen[cy][cx],
			(size_t)(cols - cx - one) * sizeof(struct cell));
		blank(&screen[cy][cx], one);
		break;
	case 'L':
		if (cy >= top && cy <= bottom)
			scroll_down(cy, clamp(one, 1, bottom - cy + 1));
		break;
	case 'M':
		if (cy >= top && cy <= bottom) {
			one = clamp(one, 1, bottom - cy + 1);
			for (; one > 0; one--) {
				memmove(screen[cy], screen[cy + 1],
					(size_t)(bottom - cy) * sizeof(screen[0]));
				blank(screen[bottom], MAX_COLS);
			}
		}
		break;
	case 'r':
		top = clamp(one - 1, 0, rows - 1);
		bottom = clamp((n > 1 && arg[1] > 0 ? arg[1] : rows) - 1, 0, rows - 1);
		if (top >= bottom) {
			top = 0;
			bottom = rows - 1;
		}
		cx = cy = 0;
		break;
	case 'm':
		if (n == 0)
			reverse = 0;
		for (int i = 0; i < n; i++) {
			if (arg[i] == 7)
				reverse = 1;
			else if (arg[i] == 0 || arg[i] == 27)
				reverse = 0;
		}
		break;
	case 'n':
		if (a == 6) {
			int l = snprintf(reply, sizeof(reply), "\033[%d;%dR", cy + 1, cx + 1);

			send_bytes(reply, (size_t)l);
		}
		break;
	case 's': save_x = cx; save_y = cy; break;
	case 'u': cx = save_x; cy = save_y; break;
	}
}

static void put_char(unsigned char c)
{
	if (wrap_next) {
		cx = 0;
		line_feed();
		wrap_next = 0;
	}
	if (insert)
		memmove(&screen[cy][cx + 1], &screen[cy][cx],
			(size_t)(cols - cx - 1) * sizeof(struct cell));
	screen[cy][cx].c = c;
	screen[cy][cx].rev = (unsigned char)reverse;
	if (cx == cols - 1)
		wrap_next = 1;
	else
		cx++;
}

static void term_write(const unsigned char *s, size_t len)
{
	static enum { NORMAL, ESC, CSI, OSC, SKIP } state;
	static int arg[8], narg, private;

	for (size_t i = 0; i < len; i++) {
		unsigned char c = s[i];

		switch (state) {
		case ESC:
			state = NORMAL;
			if (c == '[') {
				state = CSI;
				memset(arg, 0, sizeof(arg));
				narg = private = 0;
			} else if (c == ']') {
				state = OSC;
			} else if (c == '(' || c == ')') {
				state = SKIP;
			} else if (c == '7') {
				save_x = cx;
				save_y = cy;
			} else if (c == '8') {
				cx = save_x;
				cy = save_y;
			} else if (c == 'M') {
				if (cy == top)
					scroll_down(top, 1);
				else if (cy > 0)
					cy--;
			} else if (c == 'c') {
				term_reset();
			}
			continue;
		case CSI:
			if (c >= '0' && c <= '9') {
				if (!narg)
					narg = 1;
				if (arg[narg - 1] < 10000)
					arg[narg - 1] = arg[narg - 1] * 10 + c - '0';
			} else if (c == ';') {
				if (!narg)
					narg = 1;
				if (narg < 8)
					narg++;
			} else if (c == '?' || c == '>' || c == '=') {
				private = 1;
			} else if (c >= 0x40 && c <= 0x7e) {
				csi((char)c, arg, narg, private);
				state = NORMAL;
			}
			continue;
		case OSC:
			if (c == 7)
				state = NORMAL;
			else if (c == 27)
				state = SKIP;
			continue;
		case SKIP:
			state = NORMAL;
			continue;
		case NORMAL:
			break;
		}
		switch (c) {
		case 27: state = ESC; break;
		case '\n': line_feed(); wrap_next = 0; break;
		case '\r': cx = 0; wrap_next = 0; break;
		case '\b': if (cx > 0) cx--; wrap_next = 0; break;
		case '\t': cx = clamp((cx | 7) + 1, 0, cols - 1); break;
		default:
			if (c >= 32 && c != 127 && (c & 0xc0) != 0x80)
				put_char(c);
		}
	}
}

static void draw_cell(int r, int c, const struct cell *want)
{
	struct rect t = term_text(), at = { t.x + c * CW, t.y + r * CH, CW, CH };

	if (want->rev)
		fill(at, C_TEXT);
	else
		lay(panel, at);
	if (want->c != ' ')
		glyph(F_TERM, at.x, at.y, want->c, want->rev ? C_DARK : C_TEXT);
}

static void draw_terminal(int scene)
{
	struct rect t = term_text();

	view = clamp(view, 0, hist_len);
	for (int r = 0; r < rows; r++) {
		const struct cell *line;
		int from = cols, to = 0;

		if (r < view)
			line = history[(hist_next - view + r + HISTORY) % HISTORY];
		else
			line = screen[r - view];
		for (int c = 0; c < cols; c++) {
			struct cell want = line[c];

			if (!view && r == cy && c == cx)
				want.rev ^= 1;
			if (!scene && want.c == shown[r][c].c && want.rev == shown[r][c].rev)
				continue;
			shown[r][c] = want;
			if (scene && want.c == ' ' && !want.rev)
				continue;
			draw_cell(r, c, &want);
			from = imin(from, c);
			to = c + 1;
		}
		if (!scene && to > from)
			ui_flush((struct rect){ t.x + from * CW, t.y + r * CH, (to - from) * CW, CH });
	}
}

static int size_changed;

static void term_fit(void)
{
	struct rect t = term_text();
	int c = clamp(t.w / CW, 10, MAX_COLS), r = clamp(t.h / CH, 3, MAX_ROWS);

	if (c == cols && r == rows)
		return;
	if (rows && cy >= r) {
		int n = cy - r + 1;

		top = 0;
		bottom = rows - 1;
		scroll_up(0, n);
		cy -= n;
		save_y = imax(0, save_y - n);
	}
	for (int i = r; i < MAX_ROWS; i++)
		blank(screen[i], MAX_COLS);
	cols = c;
	rows = r;
	top = 0;
	bottom = r - 1;
	cx = imin(cx, c - 1);
	save_x = imin(save_x, c - 1);
	save_y = imin(save_y, r - 1);
	wrap_next = 0;
	size_changed = 1;
}

static void tell_size(void)
{
	struct winsize ws = { .ws_row = (unsigned short)rows, .ws_col = (unsigned short)cols };

	size_changed = 0;
	if (pty_fd >= 0)
		ioctl(pty_fd, TIOCSWINSZ, &ws);
}

static void start_shell(void)
{
	struct winsize ws = { .ws_row = (unsigned short)rows, .ws_col = (unsigned short)cols };

	shell_pid = forkpty(&pty_fd, NULL, NULL, &ws);
	if (shell_pid == 0) {
		for (int s = 1; s < 32; s++)
			signal(s, SIG_DFL);
		setenv("TERM", "linux", 1);
		setenv("HOME", "/root", 1);
		setenv("PATH", "/bin", 0);
		setenv("ENV", "/etc/rescue.rc", 1);
		if (chdir("/root") < 0 && chdir("/") < 0)
			_exit(127);
#ifdef TESTING
		if (getenv("TEST_BUSYBOX"))
			execl(getenv("TEST_BUSYBOX"), "sh", "-i", NULL);
#endif
		execl("/bin/sh", "sh", "-i", NULL);
		_exit(127);
	}
	if (shell_pid < 0) {
		pty_fd = -1;
		return;
	}
	fcntl(pty_fd, F_SETFD, FD_CLOEXEC);
}

enum {
	K_SHIFT = 256, K_SYM, K_CTRL, K_ESC, K_TAB, K_BKSP, K_ENTER,
	K_UP, K_DOWN, K_LEFT, K_RIGHT,
	K_WIFI_SHELL, K_RECOVERY, K_REBOOT, K_POWEROFF,
};

struct key {
	int x, y, w, h;
	int code[3];
};

static struct key keys[80];
static int nkeys, layer, ctrl_on;

static void add_key(int row, int *unit, int units, int a, int b, int c)
{
	const struct rect *w = &win[KEYS];
	int x = w->x + 24, room = w->w - 48, h = (w->h - KB_TOP - 24) / KB_ROWS;
	int x0 = x + *unit * room / 20, x1 = x + (*unit + units) * room / 20;

	keys[nkeys++] = (struct key){ x0 + GAP, w->y + KB_TOP + row * h + GAP,
				      x1 - x0 - 2 * GAP, h - 2 * GAP, { a, b, c } };
	*unit += units;
}

static void add_row(int row, int *unit, const char *a, const char *b, const char *c)
{
	for (; *a; a++, b++, c++)
		add_key(row, unit, 2, *a, *b, *c);
}

static void build_keys(void)
{
	static const int top_row[] = { K_ESC, K_TAB, K_CTRL, K_UP, K_DOWN, K_LEFT, K_RIGHT };
	static const int acts[] = { K_WIFI_SHELL, K_RECOVERY, K_REBOOT, K_POWEROFF };
	const struct rect *w = &win[TERM];
	int u = 0, room = w->w - 2 * PAD + 2 * 8, x = w->x + PAD - 8;

	nkeys = 0;
	for (int i = 0; i < 4; i++) {
		int x0 = x + (i ? 3 + 2 * (i - 1) : 0) * room / 9, x1 = x + (3 + 2 * i) * room / 9;

		keys[nkeys++] = (struct key){ x0 + 8, w->y + w->h - ACTS_H + BORDER + 14,
					      x1 - x0 - 16, 78, { acts[i], acts[i], acts[i] } };
	}
	if (hidden)
		return;
	for (int i = 0; i < 7; i++)
		add_key(0, &u, i < 6 ? 3 : 2, top_row[i], top_row[i], top_row[i]);
	u = 0;
	add_row(1, &u, "1234567890", "!@#$%^&*()", "!@#$%^&*()");
	u = 0;
	add_row(2, &u, "qwertyuiop", "QWERTYUIOP", "~`_+={}[]\\");
	u = 1;
	add_row(3, &u, "asdfghjkl", "ASDFGHJKL", "\"':;<>?,.");
	u = 0;
	add_key(4, &u, 3, K_SHIFT, K_SHIFT, K_SHIFT);
	add_row(4, &u, "zxcvbnm", "ZXCVBNM", "|/-*$#&");
	add_key(4, &u, 3, K_BKSP, K_BKSP, K_BKSP);
	u = 0;
	add_key(5, &u, 2, K_SYM, K_SYM, K_SYM);
	add_key(5, &u, 2, '/', '?', '/');
	add_key(5, &u, 2, '-', '_', '-');
	add_key(5, &u, 8, ' ', ' ', ' ');
	add_key(5, &u, 2, '.', '>', '.');
	add_key(5, &u, 4, K_ENTER, K_ENTER, K_ENTER);
}

static int armed;
static long long armed_until;

static int wifi_shell_on(void)
{
	return access(WIFI_SHELL_FLAG, F_OK) == 0;
}

static void draw_key(const struct key *k, int down)
{
	static const char *const name[] = {
		[K_SHIFT - 256] = "Shift", [K_CTRL - 256] = "Ctrl", [K_ESC - 256] = "Esc",
		[K_TAB - 256] = "Tab", [K_BKSP - 256] = "Del", [K_ENTER - 256] = "Enter",
		[K_UP - 256] = S_UP, [K_DOWN - 256] = S_DOWN, [K_LEFT - 256] = S_LEFT,
		[K_RIGHT - 256] = S_RIGHT, [K_RECOVERY - 256] = "Recovery",
		[K_REBOOT - 256] = "Reboot", [K_POWEROFF - 256] = "Power off",
	};
	struct rect r = { k->x, k->y, k->w, k->h };
	int code = k->code[layer], act = code >= K_WIFI_SHELL;
	int word = code >= 256 && !act && !(code >= K_UP && code <= K_RIGHT);
	const char *label, one[2] = { (char)code, 0 };
	uint32_t fg = word || code == ' ' ? C_LINE : C_TEXT, line = mix(C_INK, C_LINE, 115);

	if (code == K_WIFI_SHELL)
		label = k->w < 250 ? wifi_shell_on() ? "Wi-Fi: on" : "Wi-Fi: off" :
			wifi_shell_on() ? "Wi-Fi shell: on" : "Wi-Fi shell: off";
	else if (code == K_SYM)
		label = layer == 2 ? "abc" : "#+=";
	else if (code == ' ')
		label = "Space";
	else
		label = code < 256 ? one : name[code - 256];
	if (armed && code == armed) {
		fill(r, C_WARN);
		label = "Sure?";
	} else if (down || (code == K_SHIFT && layer == 1) || (code == K_SYM && layer == 2) ||
		   (code == K_CTRL && ctrl_on) || (code == K_WIFI_SHELL && wifi_shell_on())) {
		fill(r, C_LINE);
		fg = C_DARK;
	} else {
		draw_box(r, line);
	}
	text_in(word || code == ' ' || (act && text_w(F_TERM, label) > k->w - 12) ? F_SMALL :
		act ? F_TERM : F_KEY, r, label, fg);
}

static void show_key(int i, int down)
{
	if (i < 0 || i >= nkeys)
		return;
	draw_key(&keys[i], down);
	ui_flush((struct rect){ keys[i].x, keys[i].y, keys[i].w, keys[i].h });
}

static void draw_keys(void)
{
	for (int i = 0; i < nkeys; i++)
		show_key(i, 0);
}

static char status[64];

static void draw_title(void)
{
	const struct rect *w = &win[TERM];
	int x = w->x + PAD, y = w->y + BORDER + (BAR_H - BORDER - 36) / 2;

	text(F_BOLD, x, y, S_RIGHT " RESCUE SHELL", C_LINE);
	x += 17 * 18;
	if (x + text_w(F_SMALL, status) < bar_button(*w, 1).x)
		text(F_SMALL, x, y + 3, status, C_DIM);
	draw_min(bar_button(*w, 1));
	draw_max(bar_button(*w, 0));
}

static void redraw(struct rect r)
{
	draw_terminal(0);
	clip = cross(r, (struct rect){ 0, 0, W, H });
	lay(wall, clip);
	draw_window(win[TERM]);
	if (!hidden)
		draw_window(win[KEYS]);
	draw_title();
	draw_box(term_box(), mix(C_INK, C_LINE, 218));
	draw_terminal(1);
	for (int i = 0; i < nkeys; i++)
		draw_key(&keys[i], 0);
	if (!hidden)
		fill((struct rect){ win[KEYS].x + win[KEYS].w / 2 - 65, win[KEYS].y + 20, 130, 6 },
		     mix(C_TINT, C_LINE, 180));
	ui_flush(clip);
	clip = (struct rect){ 0, 0, W, H };
}

static int meet(int a, int alen, int b, int blen)
{
	return a < b + blen && b < a + alen;
}

static const struct rect *other(int i)
{
	return hidden ? NULL : &win[!i];
}

static void move_side(int i, char side, int v)
{
	const struct rect *o = other(i);
	struct rect *r = &win[i];
	int across = side == 'w' || side == 'e';
	int *p = across ? &r->x : &r->y, *len = across ? &r->w : &r->h;
	int min = across ? min_w[i] : min_h[i], max = across ? W : H;
	int end = *p + *len, lo = 0, op = 0, olen = 0, beside = 0;

	if (o) {
		op = across ? o->x : o->y;
		olen = across ? o->w : o->h;
		beside = across ? meet(r->y, r->h, o->y, o->h) : meet(r->x, r->w, o->x, o->w);
	}
	if (side == 'e' || side == 's') {
		if (beside && op >= end)
			max = op;
		*len = clamp(v, imin(*p + min, max), max) - *p;
	} else {
		if (beside && op + olen <= *p)
			lo = op + olen;
		*p = clamp(v, lo, imax(lo, end - min));
		*len = end - *p;
	}
}

static void move_to(int i, int x, int y)
{
	const struct rect *o = other(i);
	struct rect *r = &win[i];
	int lo = 0, hi = W - r->w;

	if (o && meet(r->y, r->h, o->y, o->h)) {
		if (o->x >= r->x + r->w)
			hi = o->x - r->w;
		else
			lo = o->x + o->w;
	}
	r->x = clamp(x, lo, hi);
	lo = 0;
	hi = H - r->h;
	if (o && meet(r->x, r->w, o->x, o->w)) {
		if (o->y >= r->y + r->h)
			hi = o->y - r->h;
		else
			lo = o->y + o->h;
	}
	r->y = clamp(y, lo, hi);
}

static int swap_places(int i, int y)
{
	struct rect *r = &win[i], *o = &win[!i];
	int above = r->y < o->y, mid = y + r->h / 2, omid = o->y + o->h / 2;

	if (hidden || r->h + o->h > H || !meet(r->x, r->w, o->x, o->w) ||
	    (above ? mid <= omid + o->h / 4 : mid >= omid - o->h / 4))
		return 0;
	o->y = above ? 0 : H - o->h;
	r->y = above ? H - r->h : 0;
	return 1;
}

static void dock(void)
{
	struct rect *k = &win[KEYS], *t = &win[TERM];
	int room;

	if (hidden)
		return;
	k->h = imin(k->h, H - min_h[TERM]);
	k->y = H - k->h;
	room = k->y;
	if (t->y + t->h > room) {
		t->y = imin(t->y, room - min_h[TERM]);
		t->h = imin(t->h, room - t->y);
	}
}

static void windows_changed(const struct rect old[2])
{
	for (int i = 0; i < 2; i++)
		if (memcmp(&old[i], &win[i], sizeof(win[i])))
			soil(join(grow(old[i], SHADOW), grow(win[i], SHADOW)));
	term_fit();
	build_keys();
#ifdef TESTING
	for (int i = 0; i < 2 - hidden; i++)
		if (win[i].x < 0 || win[i].y < 0 || win[i].x + win[i].w > W ||
		    win[i].y + win[i].h > H || win[i].w < min_w[i] || win[i].h < min_h[i])
			abort();
	if (!hidden && meet(win[0].x, win[0].w, win[1].x, win[1].w) &&
	    meet(win[0].y, win[0].h, win[1].y, win[1].h))
		abort();
#endif
}

static void toggle_keyboard(void)
{
	struct rect old[2] = { win[0], win[1] };

	hidden = !hidden;
	dock();
	windows_changed(old);
	soil(grow(win[KEYS], SHADOW));
}

static void toggle_full(void)
{
	static struct rect before;
	static int full;
	struct rect old[2] = { win[0], win[1] }, whole = { 0, 0, W, 0 };

	whole.h = hidden ? H : H - imin(win[KEYS].h, H - min_h[TERM]);
	if (full && !memcmp(&win[TERM], &whole, sizeof(whole))) {
		win[TERM] = before;
		full = 0;
		dock();
	} else {
		before = win[TERM];
		full = 1;
		dock();
		win[TERM] = whole;
	}
	windows_changed(old);
}

static void power_action(int code)
{
#ifndef TESTING
	sync();
	if (code == K_RECOVERY)
		syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
			LINUX_REBOOT_CMD_RESTART2, "recovery");
	else
		syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
			code == K_POWEROFF ? LINUX_REBOOT_CMD_POWER_OFF : LINUX_REBOOT_CMD_RESTART,
			NULL);
#else
	printf("power action %d\n", code);
#endif
}

static void toggle_wifi_shell(void)
{
	int fd;

	if (unlink(WIFI_SHELL_FLAG) == 0)
		return;
	fd = open(WIFI_SHELL_FLAG, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
	if (fd >= 0)
		close(fd);
}

static void press(int code)
{
	int old_armed = armed;
	char c;

	armed = 0;
	view = 0;
	switch (code) {
	case K_SHIFT: layer = layer == 1 ? 0 : 1; draw_keys(); return;
	case K_SYM: layer = layer == 2 ? 0 : 2; draw_keys(); return;
	case K_CTRL: ctrl_on = !ctrl_on; draw_keys(); return;
	case K_ESC: send_bytes("\033", 1); break;
	case K_TAB: send_bytes("\t", 1); break;
	case K_BKSP: send_bytes("\177", 1); break;
	case K_ENTER: send_bytes("\r", 1); break;
	case K_UP: send_bytes("\033[A", 3); break;
	case K_DOWN: send_bytes("\033[B", 3); break;
	case K_RIGHT: send_bytes("\033[C", 3); break;
	case K_LEFT: send_bytes("\033[D", 3); break;
	case K_WIFI_SHELL: toggle_wifi_shell(); draw_keys(); return;
	case K_RECOVERY:
	case K_REBOOT:
	case K_POWEROFF:
		if (old_armed == code) {
			power_action(code);
		} else {
			armed = code;
			armed_until = now_ms() + 4000;
		}
		draw_keys();
		return;
	default:
		if (code >= 256)
			return;
		c = (char)code;
		if (ctrl_on)
			c &= 0x1f;
		send_bytes(&c, 1);
	}
	if (layer == 1 || ctrl_on || old_armed) {
		if (layer == 1)
			layer = 0;
		ctrl_on = 0;
		draw_keys();
	}
}

enum { G_NONE, G_KEY, G_MOVE, G_SIDE, G_BUTTON, G_SCROLL, G_PINCH };

static struct finger {
	int id, x, y;
	int down;
	int what, win;
	int key;
	int sx, sy;
	struct rect start;
	char sides[3];
	int view, repeated;
	long long repeat_at;
} fingers[MAX_SLOTS];
static int cur_slot;

static struct {
	int win, a, b;
	int dx, dy;
	struct rect start;
} pinch = { .win = -1 };

static int key_at(int x, int y)
{
	for (int i = 0; i < nkeys; i++)
		if (inside(grow((struct rect){ keys[i].x, keys[i].y, keys[i].w, keys[i].h }, GAP), x, y))
			return i;
	return -1;
}

static int repeats(int code)
{
	return code == K_BKSP || (code >= K_UP && code <= K_RIGHT);
}

static int window_at(int x, int y, int more)
{
	for (int i = 0; i < 2 - hidden; i++)
		if (inside(grow(win[i], more), x, y))
			return i;
	return -1;
}

static void finger_down(struct finger *f)
{
	int i, n = 0;
	struct rect r;

	f->down = 1;
	f->what = G_NONE;
	f->sx = f->x;
	f->sy = f->y;
	f->win = window_at(f->x, f->y, 0);
	f->repeated = 0;
	i = f->win >= 0 ? f->win : window_at(f->x, f->y, EDGE);
	if (i < 0)
		return;
	f->start = r = win[i];
	f->key = key_at(f->x, f->y);
	if (f->win >= 0 && f->key >= 0) {
		f->what = G_KEY;
		f->repeat_at = now_ms() + 450;
		show_key(f->key, 1);
		return;
	}
	if (i == TERM && (inside(bar_button(r, 0), f->x, f->y) || inside(bar_button(r, 1), f->x, f->y))) {
		f->what = G_BUTTON;
		f->key = inside(bar_button(r, 1), f->x, f->y);
		return;
	}
	{
		int near = f->x < r.x + EDGE || f->x >= r.x + r.w - EDGE ||
			   f->y < r.y + EDGE || f->y >= r.y + r.h - EDGE;
		int c = near ? 3 * EDGE : 0;

		if (f->y < r.y + imax(c, EDGE) && near)
			f->sides[n++] = 'n';
		else if (f->y >= r.y + r.h - imax(c, EDGE) && near)
			f->sides[n++] = 's';
		if (f->x < r.x + imax(c, EDGE) && near)
			f->sides[n++] = 'w';
		else if (f->x >= r.x + r.w - imax(c, EDGE) && near)
			f->sides[n++] = 'e';
		f->sides[n] = 0;
		f->win = i;
	}
	if (n) {
		f->what = G_SIDE;
	} else if (f->y < r.y + (i == TERM ? BAR_H : KB_TOP)) {
		f->what = G_MOVE;
	} else if (i == TERM && inside(term_box(), f->x, f->y)) {
		f->what = G_SCROLL;
		f->view = view;
	}
}

static void finger_moved(struct finger *f)
{
	struct rect old[2] = { win[0], win[1] };
	int dx = f->x - f->sx, dy = f->y - f->sy, v;

	switch (f->what) {
	case G_MOVE:
		if (swap_places(f->win, f->start.y + dy)) {
			f->start = win[f->win];
			f->sx = f->x;
			f->sy = f->y;
		} else {
			move_to(f->win, f->start.x + dx, f->start.y + dy);
		}
		windows_changed(old);
		break;
	case G_SIDE:
		for (const char *c = f->sides; *c; c++)
			move_side(f->win, *c,
				  *c == 'n' ? f->start.y + dy : *c == 's' ? f->start.y + f->start.h + dy :
				  *c == 'w' ? f->start.x + dx : f->start.x + f->start.w + dx);
		windows_changed(old);
		break;
	case G_SCROLL:
		v = clamp(f->view + dy / CH, 0, hist_len);
		if (abs(dy) >= CH)
			view = v;
		break;
	}
}

static void finger_up(struct finger *f, int tap)
{
	int what = f->what, k = f->key;

	f->down = 0;
	f->what = G_NONE;
	if (what == G_KEY) {
		show_key(k, 0);
		if (tap && !f->repeated && k < nkeys && key_at(f->x, f->y) == k)
			press(keys[k].code[layer]);
	} else if (what == G_BUTTON && tap && inside(grow(bar_button(win[TERM], k), 10), f->x, f->y)) {
		if (k)
			toggle_keyboard();
		else
			toggle_full();
	}
}

static void check_pinch(void)
{
	struct rect old[2] = { win[0], win[1] }, *s = &pinch.start;
	struct finger *a, *b;
	int dx, dy, i;

	if (pinch.win < 0) {
		int n = 0, at[2] = { 0, 0 };

		for (i = 0; i < MAX_SLOTS; i++)
			if (fingers[i].down && fingers[i].win >= 0 && n < 2)
				at[n++] = i;
		a = &fingers[at[0]];
		b = &fingers[at[1]];
		if (n < 2 || a->win != b->win)
			return;
		dx = abs(a->x - b->x) - abs(a->sx - b->sx);
		dy = abs(a->y - b->y) - abs(a->sy - b->sy);
		if (dx * dx + dy * dy < PINCH * PINCH)
			return;
		pinch.win = a->win;
		pinch.a = at[0];
		pinch.b = at[1];
		pinch.dx = abs(a->x - b->x);
		pinch.dy = abs(a->y - b->y);
		pinch.start = win[a->win];
		for (i = 0; i < 2; i++) {
			if (fingers[at[i]].what == G_KEY)
				show_key(fingers[at[i]].key, 0);
			fingers[at[i]].what = G_PINCH;
		}
	}
	a = &fingers[pinch.a];
	b = &fingers[pinch.b];
	i = pinch.win;
	dx = abs(a->x - b->x) - pinch.dx;
	dy = abs(a->y - b->y) - pinch.dy;
	move_side(i, 'w', s->x - dx / 2);
	move_side(i, 'e', win[i].x + imax(min_w[i], s->w + dx));
	move_side(i, 'n', s->y - dy / 2);
	move_side(i, 's', win[i].y + imax(min_h[i], s->h + dy));
	windows_changed(old);
}

static void touch_sync(void)
{
	for (int i = 0; i < MAX_SLOTS; i++) {
		struct finger *f = &fingers[i];

		if (f->id >= 0 && !f->down) {
			finger_down(f);
		} else if (f->id < 0 && f->down) {
			if (pinch.win >= 0 && (i == pinch.a || i == pinch.b))
				pinch.win = -1;
			finger_up(f, 1);
		}
	}
	check_pinch();
	if (pinch.win < 0)
		for (int i = 0; i < MAX_SLOTS; i++)
			if (fingers[i].down)
				finger_moved(&fingers[i]);
}

#define LIGHT "/sys/class/backlight/panel/brightness"
static int dark;

static void screen_light(int on)
{
	static int level = 100;
	FILE *f;

	if (!on && (f = fopen(LIGHT, "r"))) {
		if (fscanf(f, "%d", &level) != 1 || level <= 0)
			level = 100;
		fclose(f);
	}
	f = fopen(LIGHT, "w");
	if (!f)
		return;
	fprintf(f, "%d\n", on ? level : 0);
	fclose(f);
	dark = !on;
}

static void input_event(const struct input_event *ev)
{
	if (ev->type == EV_KEY && ev->code == KEY_POWER) {
		if (ev->value == 1)
			screen_light(dark);
		return;
	}
	if (dark && ev->type == EV_ABS && ev->code == ABS_MT_TRACKING_ID && ev->value >= 0)
		return;
	if (ev->type == EV_ABS) {
		if (ev->code == ABS_MT_SLOT)
			cur_slot = clamp(ev->value, 0, MAX_SLOTS - 1);
		else if (ev->code == ABS_MT_TRACKING_ID)
			fingers[cur_slot].id = ev->value;
		else if (ev->code == ABS_MT_POSITION_X)
			fingers[cur_slot].x = ev->value;
		else if (ev->code == ABS_MT_POSITION_Y)
			fingers[cur_slot].y = ev->value;
	} else if (ev->type == EV_SYN && ev->code == SYN_REPORT) {
		touch_sync();
	} else if (ev->type == EV_KEY && ev->value) {
		if (ev->code == KEY_VOLUMEUP)
			view += rows / 2;
		else if (ev->code == KEY_VOLUMEDOWN)
			view -= rows / 2;
	}
}

static void read_status(void)
{
	char line[128], now[sizeof(status)] = "Wi-Fi starting";
	const char *path = "/tmp/mainline-status";
	FILE *f;

#ifdef TESTING
	path = getenv("TEST_STATUS");
#endif
	f = fopen(path, "r");
	if (f) {
		snprintf(now, sizeof(now), "%s", "");
		while (fgets(line, sizeof(line), f)) {
			line[strcspn(line, "\n")] = 0;
			if (!strncmp(line, "WLAN0 OK ", 9))
				snprintf(now, sizeof(now), "Wi-Fi %.30s", line + 9);
			else if (!strncmp(line, "WLAN0 ", 6))
				snprintf(now, sizeof(now), "No Wi-Fi");
		}
		fclose(f);
	}
	if (!strcmp(now, status))
		return;
	strcpy(status, now);
	soil((struct rect){ win[TERM].x, win[TERM].y, win[TERM].w, BAR_H });
}

static void read_theme(void)
{
	FILE *f = fopen("/mnt/data/linux/bootmenu.conf", "r");
	char line[256];

	while (f && fgets(line, sizeof(line), f))
		if (!strncmp(line, "theme=", 6)) {
			line[6 + strcspn(line + 6, " \t\r\n")] = 0;
			ui_theme(line + 6);
		}
	if (f)
		fclose(f);
}

int main(int argc, char **argv)
{
	struct pollfd fds[MAX_INPUTS + 1];
	int inputs[MAX_INPUTS], ninputs = 0;
	long long status_at = 0, tell_at = 0;

	if (ui_open() < 0)
		return 2;
	if (argc > 1 && !strcmp(argv[1], "--check")) {
		int fd = open("/dev/ptmx", O_RDWR | O_NOCTTY);

		return fd < 0 ? 2 : 0;
	}
	signal(SIGPIPE, SIG_IGN);
	signal(SIGHUP, SIG_IGN);
	setsid();
#ifndef TESTING
	{
		int tty = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC);

		if (tty >= 0)
			ioctl(tty, KDSETMODE, KD_GRAPHICS);
	}
#endif
	for (int i = 0; i < MAX_SLOTS; i++)
		fingers[i].id = -1;
	win[KEYS] = (struct rect){ 30, H - 716, W - 60, 680 };
	win[TERM] = (struct rect){ 30, 40, W - 60, win[KEYS].y - 24 - 40 };
	read_theme();
	if (ui_backdrop())
		return 2;
	term_reset();
	term_fit();
	build_keys();
	redraw((struct rect){ 0, 0, W, H });

	for (int i = 0; i < MAX_INPUTS; i++) {
		char path[64];
		int fd;

		snprintf(path, sizeof(path), "/dev/input/event%d", i);
#ifdef TESTING
		if (i)
			break;
		snprintf(path, sizeof(path), "%s", getenv("TEST_INPUT"));
#endif
		fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (fd >= 0)
			inputs[ninputs++] = fd;
	}
	start_shell();

	for (;;) {
		long long now;
		int n = 0;

		for (int i = 0; i < ninputs; i++)
			fds[n++] = (struct pollfd){ .fd = inputs[i], .events = POLLIN };
		fds[n++] = (struct pollfd){ .fd = pty_fd, .events = POLLIN };
		poll(fds, (nfds_t)n, size_changed ? 20 : 50);

		for (int i = 0; i < ninputs; i++) {
			struct input_event ev;

			while (read(inputs[i], &ev, sizeof(ev)) == (ssize_t)sizeof(ev))
				input_event(&ev);
		}
		if (pty_fd >= 0 && (fds[n - 1].revents & (POLLIN | POLLHUP | POLLERR))) {
			unsigned char buf[4096];
			ssize_t r = read(pty_fd, buf, sizeof(buf));

			if (r > 0) {
				term_write(buf, (size_t)r);
			} else if (r == 0 || (errno != EINTR && errno != EAGAIN)) {
				close(pty_fd);
				pty_fd = -1;
				waitpid(shell_pid, NULL, WNOHANG);
			}
		}
		now = now_ms();
		for (int i = 0; i < MAX_SLOTS; i++) {
			int code;

			struct finger *f = &fingers[i];

			if (!f->down || f->what != G_KEY || f->key >= nkeys || now < f->repeat_at)
				continue;
			code = keys[f->key].code[layer];
			if (repeats(code) && key_at(f->x, f->y) == f->key) {
				press(code);
				f->repeated = 1;
				f->repeat_at = now + 70;
			}
		}
		if (armed && now > armed_until) {
			armed = 0;
			draw_keys();
		}
		if (now >= status_at) {
			read_status();
			while (waitpid(-1, NULL, WNOHANG) > 0)
				;
			if (pty_fd < 0) {
				term_reset();
				start_shell();
			}
			status_at = now + 1000;
		}
		if (size_changed && now >= tell_at) {
			tell_size();
			tell_at = now + 100;
		}
		if (dirty.w) {
			redraw(dirty);
			dirty.w = 0;
		}
		draw_terminal(0);
	}
}
