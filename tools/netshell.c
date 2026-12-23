// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_SHELLS 8

static struct {
	pid_t pid;
	int side;
} shells[MAX_SHELLS];

static int listen_on(const char *ifname, int port)
{
	struct sockaddr_in addr = {
		.sin_family = AF_INET,
		.sin_port = htons((unsigned short)port),
	};
	int one = 1;
	int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

	if (fd < 0)
		return -1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, ifname,
		       (socklen_t)strlen(ifname) + 1) < 0 ||
	    bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
	    listen(fd, 4) < 0) {
		close(fd);
		return -1;
	}
	return fd;
}

static void open_shell(int listener, int side)
{
	int one = 1, slot = 0;
	int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
	pid_t pid;

	if (fd < 0)
		return;
	while (slot < MAX_SHELLS && shells[slot].pid)
		slot++;
	if (slot == MAX_SHELLS) {
		close(fd);
		return;
	}
	setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
	pid = fork();
	if (pid == 0) {
		setsid();
		signal(SIGPIPE, SIG_DFL);
		for (int i = 0; i < 3; i++)
			dup2(fd, i);
		setenv("PATH", "/bin", 0);
		setenv("HOME", "/root", 1);
		if (chdir("/root") < 0 && chdir("/") < 0)
			_exit(127);
		execl("/bin/sh", "sh", NULL);
		_exit(127);
	}
	close(fd);
	if (pid > 0) {
		shells[slot].pid = pid;
		shells[slot].side = side;
	}
}

int main(int argc, char **argv)
{
	int fd[2] = { -1, -1 };
	int port;

	if (argc != 5 || (port = atoi(argv[1])) < 1 || port > 65535) {
		fprintf(stderr, "usage: netshell PORT ALWAYS_IF SWITCHED_IF FLAG_FILE\n");
		return 2;
	}
	signal(SIGPIPE, SIG_IGN);
	signal(SIGHUP, SIG_IGN);

	for (;;) {
		struct pollfd fds[2];
		int allowed = access(argv[4], F_OK) == 0;
		pid_t pid;

		while ((pid = waitpid(-1, NULL, WNOHANG)) > 0)
			for (int i = 0; i < MAX_SHELLS; i++)
				if (shells[i].pid == pid)
					shells[i].pid = 0;

		if (!allowed) {
			if (fd[1] >= 0)
				close(fd[1]);
			fd[1] = -1;
			for (int i = 0; i < MAX_SHELLS; i++)
				if (shells[i].pid && shells[i].side == 1)
					kill(-shells[i].pid, SIGKILL);
		}
		if (fd[0] < 0)
			fd[0] = listen_on(argv[2], port);
		if (fd[1] < 0 && allowed)
			fd[1] = listen_on(argv[3], port);

		for (int i = 0; i < 2; i++)
			fds[i] = (struct pollfd){ .fd = fd[i], .events = POLLIN };
		if (poll(fds, 2, 500) <= 0)
			continue;
		for (int i = 0; i < 2; i++) {
			if (fds[i].revents & POLLIN) {
				open_shell(fd[i], i);
			} else if (fds[i].revents) {
				close(fd[i]);
				fd[i] = -1;
			}
		}
	}
}
