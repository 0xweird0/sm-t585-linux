/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/reboot.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static unsigned width = 1200, height = 1920;
static int x = -1, y = -1, down;

static void log_line(const char *fmt, ...)
{
	int fd = open("/cache/button.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
	if (fd < 0)
		return;
	dprintf(fd, "[%ld] ", (long)time(NULL));
	va_list ap;
	va_start(ap, fmt);
	vdprintf(fd, fmt, ap);
	va_end(ap);
	dprintf(fd, "\n");
	close(fd);
}

static int in_button(void)
{
	unsigned bx = 80, by = height - 260, bw = width - 160, bh = 150;
	return x >= (int)bx && x < (int)(bx + bw) && y >= (int)by && y < (int)(by + bh);
}

static int in_test_button(void)
{
	unsigned bx = 80, by = height - 470, bw = width - 160, bh = 150;
	return x >= (int)bx && x < (int)(bx + bw) && y >= (int)by && y < (int)(by + bh);
}

static void request_test(void)
{
	log_line("button: panfrost test requested");
	int rc = system("/test-panfrost");
	log_line("button: panfrost test rc=%d", rc);
}

static void request_recovery(void)
{
	log_line("button: recovery requested");
	sync();
	syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
		LINUX_REBOOT_CMD_RESTART2, "recovery");
	log_line("button: RESTART2 failed, trying reboot -f");
	sync();
	execl("/bin/reboot", "reboot", "-f", NULL);
	_exit(1);
}

static void button_up(void)
{
	if (down && in_test_button()) {
		log_line("button: test release inside x=%d y=%d", x, y);
		request_test();
	} else if (down && in_button()) {
		log_line("button: release inside x=%d y=%d", x, y);
		request_recovery();
	}
	down = 0;
}

static void handle_event(const struct input_event *ev)
{
	if (ev->type == EV_ABS) {
		if (ev->code == ABS_MT_POSITION_X || ev->code == ABS_X) {
			x = ev->value;
		} else if (ev->code == ABS_MT_POSITION_Y || ev->code == ABS_Y) {
			y = ev->value;
		} else if (ev->code == ABS_MT_TRACKING_ID) {
			log_line("ev TRACKING_ID value=%d", ev->value);
			if (ev->value >= 0)
				down = 1;
			else
				button_up();
		}
	} else if (ev->type == EV_KEY && ev->code == BTN_TOUCH) {
		log_line("ev BTN_TOUCH value=%d", ev->value);
		if (ev->value)
			down = 1;
		else
			button_up();
	}
}

int main(void)
{
	int fds[16], nfds = 0, maxfd = -1;
	struct fb_var_screeninfo var;

	signal(SIGHUP, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);
	signal(SIGTTIN, SIG_IGN);
	signal(SIGTTOU, SIG_IGN);
	if (setsid() < 0)
		log_line("button: setsid failed errno=%d", errno);

	log_line("button: start pid=%d", (int)getpid());

	int fbfd = open("/dev/fb0", O_RDONLY);
	if (fbfd >= 0) {
		if (ioctl(fbfd, FBIOGET_VSCREENINFO, &var) == 0) {
			width = var.xres;
			height = var.yres;
		}
		close(fbfd);
	}

	for (int i = 0; i < 16; i++) {
		char path[32];
		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		int fd = open(path, O_RDONLY | O_NONBLOCK);
		if (fd >= 0) {
			fds[nfds++] = fd;
			if (fd > maxfd)
				maxfd = fd;
		}
	}
	if (!nfds) {
		log_line("button: no input devices");
		return 0;
	}
	log_line("button: waiting nfds=%d", nfds);

	for (;;) {
		fd_set set;
		FD_ZERO(&set);
		for (int i = 0; i < nfds; i++)
			FD_SET(fds[i], &set);
		if (select(maxfd + 1, &set, NULL, NULL, NULL) < 0) {
			if (errno == EINTR)
				continue;
			log_line("button: select failed errno=%d", errno);
			break;
		}
		for (int i = 0; i < nfds; i++) {
			if (!FD_ISSET(fds[i], &set))
				continue;
			struct input_event ev;
			while (read(fds[i], &ev, sizeof(ev)) == (ssize_t)sizeof(ev))
				handle_event(&ev);
		}
	}
	return 0;
}
