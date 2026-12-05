/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/* usage: gauguin_fftest <input device name> <ms> */
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	if (argc != 3) {
		fprintf(stderr, "usage: %s <name> <ms>\n", argv[0]);
		return 2;
	}
	DIR *d = opendir("/dev/input");
	struct dirent *e;
	int fd = -1;
	char path[300], name[64];
	while (d && (e = readdir(d))) {
		if (strncmp(e->d_name, "event", 5))
			continue;
		snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
		fd = open(path, O_RDWR);
		if (fd < 0)
			continue;
		memset(name, 0, sizeof(name));
		ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
		if (!strcmp(name, argv[1]))
			break;
		close(fd);
		fd = -1;
	}
	if (fd < 0) {
		fprintf(stderr, "no input device named %s\n", argv[1]);
		return 1;
	}
	struct ff_effect ef = { .type = FF_RUMBLE, .id = -1 };
	ef.u.rumble.strong_magnitude = 0xffff;
	ef.replay.length = atoi(argv[2]);
	if (ioctl(fd, EVIOCSFF, &ef) < 0) {
		perror("EVIOCSFF");
		return 1;
	}
	struct input_event ev = { .type = EV_FF, .code = ef.id, .value = 1 };
	if (write(fd, &ev, sizeof(ev)) != sizeof(ev)) {
		perror("play");
		return 1;
	}
	printf("%s: playing %d ms (effect %d)\n", path, ef.replay.length, ef.id);
	usleep((ef.replay.length + 300) * 1000);
	close(fd);
	return 0;
}
