/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

// BRINGUP: copy the kernel log to a file with synchronous (O_DSYNC) writes:
// everything available is drained from /dev/kmsg and written in one go, so
// the log on disk is at most one write (a few ms) behind the kernel even
// during the boot burst, and the last lines before a sudden reset survive.
// usage: kmsglog <file> <seconds> <max-bytes>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define BUF_SIZE (256 * 1024)
#define REC_SIZE 8192

static char buf[BUF_SIZE];

int main(int argc, char **argv)
{
	struct timespec start, now;
	long secs, max, total = 0;
	char rec[REC_SIZE];
	size_t used = 0;
	int in, out;

	if (argc != 4)
		return 2;
	secs = atol(argv[2]);
	max = atol(argv[3]);
	in = open("/dev/kmsg", O_RDONLY | O_NONBLOCK);
	out = open(argv[1], O_WRONLY | O_CREAT | O_TRUNC | O_DSYNC | O_CLOEXEC, 0600);
	if (in < 0 || out < 0)
		return 1;
	clock_gettime(CLOCK_MONOTONIC, &start);
	while (total < max) {
		ssize_t n = read(in, rec, sizeof(rec) - 1);

		if (n > 0) {
			/* "prio,seq,usec,flags;text\n" -> "[sec.usec] text\n" */
			unsigned long long usec = 0;
			char *text;
			int len;

			rec[n] = 0;
			text = strchr(rec, ';');
			text = text ? text + 1 : rec;
			sscanf(rec, "%*u,%*u,%llu", &usec);
			len = snprintf(buf + used, BUF_SIZE - used, "[%5llu.%06llu] %s",
				       usec / 1000000, usec % 1000000, text);
			if (len > 0)
				used += (size_t)len < BUF_SIZE - used ? (size_t)len : BUF_SIZE - used - 1;
			if (BUF_SIZE - used > REC_SIZE + 64)
				continue;
		} else if (n < 0 && errno == EPIPE) {
			continue;	/* records overwritten: skip ahead */
		} else if (n < 0 && errno != EAGAIN) {
			break;
		}
		/* nothing more available (or buffer full): one synchronous write */
		if (used) {
			if (write(out, buf, used) == (ssize_t)used)
				total += used;
			used = 0;
		}
		clock_gettime(CLOCK_MONOTONIC, &now);
		if (now.tv_sec - start.tv_sec >= secs)
			break;
		if (n < 0)
			usleep(10000);
	}
	return 0;
}
