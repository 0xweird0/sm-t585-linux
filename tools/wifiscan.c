// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define MAX_NETS 128

struct net {
	int signal;
	const char *type;
	char name[33];
};

static struct net nets[MAX_NETS];
static int count;
static int fd = -1;
static struct sockaddr_un me = { .sun_family = AF_UNIX };

static long now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000L + t.tv_nsec / 1000000;
}

static int receive(char *buf, size_t size, long until)
{
	struct pollfd p = { .fd = fd, .events = POLLIN };
	long left = until - now_ms();
	ssize_t n;

	if (left <= 0 || poll(&p, 1, left) <= 0)
		return -1;
	n = recv(fd, buf, size - 1, 0);
	if (n < 0)
		return -1;
	buf[n] = 0;
	return n;
}

static int ask(const char *cmd, char *buf, size_t size)
{
	long until = now_ms() + 3000;

	if (send(fd, cmd, strlen(cmd), 0) < 0)
		return -1;
	while (receive(buf, size, until) >= 0)
		if (buf[0] != '<')
			return 0;
	return -1;
}

static int decode(const char *in, char *out, size_t size)
{
	size_t n = 0;

	while (*in) {
		unsigned int c = (unsigned char)*in++;

		if (c == '\\') {
			c = (unsigned char)*in++;
			if (c == 'x') {
				char hex[3] = "";

				if (!in[0] || !in[1])
					return -1;
				memcpy(hex, in, 2);
				c = strtoul(hex, NULL, 16);
				in += 2;
			} else if (c == 'e') {
				c = 27;
			} else if (c != '\\' && c != '"') {
				return -1;
			}
		}
		if (c < 32 || c == 127 || n + 1 >= size)
			return -1;
		out[n++] = c;
	}
	out[n] = 0;
	return n ? 0 : -1;
}

static void add(char *line)
{
	char *f[5], *p = line, name[33];
	const char *type;
	int i, signal;

	for (i = 0; i < 4; i++) {
		f[i] = p;
		p = strchr(p, '\t');
		if (!p)
			return;
		*p++ = 0;
	}
	f[4] = p;
	if (decode(f[4], name, sizeof(name)))
		return;
	signal = atoi(f[2]);
	if (strstr(f[3], "PSK"))
		type = "password";
	else if (strstr(f[3], "WPA") || strstr(f[3], "RSN") || strstr(f[3], "WEP") ||
		 strstr(f[3], "OWE"))
		type = "other";
	else
		type = "open";
	for (i = 0; i < count; i++) {
		if (strcmp(nets[i].name, name) || strcmp(nets[i].type, type))
			continue;
		if (signal > nets[i].signal)
			nets[i].signal = signal;
		return;
	}
	if (count == MAX_NETS)
		return;
	nets[count].signal = signal;
	nets[count].type = type;
	strcpy(nets[count++].name, name);
}

static int stronger(const void *a, const void *b)
{
	const struct net *x = a, *y = b;

	return y->signal - x->signal;
}

static void leave(void)
{
	unlink(me.sun_path);
}

int main(int argc, char **argv)
{
	struct sockaddr_un to = { .sun_family = AF_UNIX };
	static char buf[8192];
	char *line, *save;
	long until;
	int i;

	snprintf(to.sun_path, sizeof(to.sun_path), "%s",
		 argc > 1 ? argv[1] : "/var/run/wpa_supplicant/wlan0");
	snprintf(me.sun_path, sizeof(me.sun_path), "/tmp/wifiscan.%d", (int)getpid());
	fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	unlink(me.sun_path);
	if (fd < 0 || bind(fd, (struct sockaddr *)&me, sizeof(me)))
		return 1;
	atexit(leave);
	until = now_ms() + 20000;
	while (connect(fd, (struct sockaddr *)&to, sizeof(to))) {
		if (now_ms() > until)
			return 1;
		usleep(300000);
	}
	if (ask("ATTACH", buf, sizeof(buf)) || strncmp(buf, "OK", 2))
		return 1;
	if (ask("SCAN", buf, sizeof(buf)) ||
	    (strncmp(buf, "OK", 2) && strncmp(buf, "FAIL-BUSY", 9)))
		return 1;
	until = now_ms() + 12000;
	while (receive(buf, sizeof(buf), until) >= 0)
		if (strstr(buf, "CTRL-EVENT-SCAN-RESULTS") || strstr(buf, "CTRL-EVENT-SCAN-FAILED"))
			break;
	if (ask("SCAN_RESULTS", buf, sizeof(buf)))
		return 1;
	line = strtok_r(buf, "\n", &save);
	while (line && (line = strtok_r(NULL, "\n", &save)))
		add(line);
	qsort(nets, count, sizeof(nets[0]), stronger);
	for (i = 0; i < count; i++)
		printf("%d\t%s\t%s\n", nets[i].signal, nets[i].type, nets[i].name);
	return 0;
}
