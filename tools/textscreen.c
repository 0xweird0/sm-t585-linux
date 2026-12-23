// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
#include <fcntl.h>
#include <linux/kd.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	static const char clear[] = "\033[2J\033[H\033[?25l";
	int on = argc > 1 && !strcmp(argv[1], "on"), bad = 0, fd;

	if (!on && (argc < 2 || strcmp(argv[1], "off"))) {
		fprintf(stderr, "usage: textscreen on|off\n");
		return 2;
	}
	fd = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (fd < 0) {
		perror("/dev/tty0");
		return 1;
	}
	if (write(fd, clear, sizeof(clear) - 1) < 0)
		bad = 1;
	if (ioctl(fd, KDSKBMODE, on ? K_UNICODE : K_OFF))
		bad = 1;
	if (ioctl(fd, KDSETMODE, on ? KD_TEXT : KD_GRAPHICS))
		bad = 1;
	if (bad)
		perror("textscreen");
	return bad;
}
