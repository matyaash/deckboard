#include "deck.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

enum {
	CMD_CLEAR_MAPPINGS = 0x81,
	CMD_DEFAULT_MAPPINGS = 0x85,
	CMD_SET_SETTINGS = 0x87,
	CMD_DEFAULT_SETTINGS = 0x8E,
	CMD_HAPTIC_PULSE = 0x8F,
	SETTING_LIZARD_MODE = 9,
	SETTING_STEAM_WATCHDOG = 71,
	MSG_DECK_STATE = 9,
};

static void send_report(int fd, const uint8_t *data, size_t n)
{
	uint8_t buf[65] = {0}; /* byte 0 is the report number */
	memcpy(buf + 1, data, n);
	const char *log = getenv("DECKBOARD_TEST_REPORTS");
	if (log) {
		FILE *f = fopen(log, "a");
		if (f) {
			for (size_t i = 0; i < n; i++)
				fprintf(f, "%02x", data[i]);
			fputc('\n', f);
			fclose(f);
		}
		return;
	}
	if (ioctl(fd, HIDIOCSFEATURE(sizeof buf), buf) < 0 && errno != ENODEV)
		perror("deckboard: controller command");
}

/* The Deck exposes several hidraw nodes; the real controller is the one with
 * a vendor-defined usage page (report descriptor starts 06 xx ff). */
static bool is_controller(int n)
{
	char path[96], text[512];
	snprintf(path, sizeof path, "/sys/class/hidraw/hidraw%d/device/uevent", n);
	FILE *f = fopen(path, "r");
	if (!f)
		return false;
	size_t len = fread(text, 1, sizeof text - 1, f);
	fclose(f);
	text[len] = 0;
	if (!strstr(text, "000028DE:00001205"))
		return false;
	snprintf(path, sizeof path, "/sys/class/hidraw/hidraw%d/device/report_descriptor", n);
	f = fopen(path, "r");
	if (!f)
		return false;
	uint8_t d[3] = {0};
	len = fread(d, 1, 3, f);
	fclose(f);
	return len == 3 && d[0] == 0x06 && d[2] == 0xff;
}

int deck_open(void)
{
	const char *test = getenv("DECKBOARD_TEST_HID");
	if (test)
		return open(test, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	for (int i = 0; i < 64; i++) {
		if (!is_controller(i))
			continue;
		char path[32];
		snprintf(path, sizeof path, "/dev/hidraw%d", i);
		int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (fd >= 0)
			return fd;
		static bool told;
		if (!told)
			fprintf(stderr, "deckboard: cannot open %s: %s\n", path, strerror(errno));
		told = true;
	}
	return -1;
}

static double axis(const uint8_t *p)
{
	return (int16_t)(p[0] | p[1] << 8) / 32767.0;
}

int deck_read(int fd, struct deck_state *st)
{
	uint8_t d[64];
	for (;;) {
		ssize_t n = read(fd, d, sizeof d);
		if (n < 0)
			return errno == EAGAIN || errno == EINTR ? 0 : -1;
		if (n == 0)
			return -1;
		if (n != 64 || d[0] != 1 || d[1] != 0 || d[2] != MSG_DECK_STATE)
			continue;
		st->buttons = 0;
		for (int i = 0; i < 8; i++)
			st->buttons |= (uint64_t)d[8 + i] << (8 * i);
		st->lx = axis(d + 16);
		st->ly = axis(d + 18);
		st->rx = axis(d + 20);
		st->ry = axis(d + 22);
		st->sx = axis(d + 48);
		st->sy = axis(d + 50);
		return 1;
	}
}

void deck_grab(int fd)
{
	send_report(fd, (uint8_t[]){CMD_CLEAR_MAPPINGS, 0}, 2);
	send_report(fd, (uint8_t[]){CMD_SET_SETTINGS, 6, SETTING_LIZARD_MODE, 0, 0,
				    SETTING_STEAM_WATCHDOG, 0, 0}, 8);
}

void deck_release(int fd)
{
	send_report(fd, (uint8_t[]){CMD_DEFAULT_MAPPINGS, 0}, 2);
	send_report(fd, (uint8_t[]){CMD_DEFAULT_SETTINGS, 0}, 2);
}

void deck_haptic(int fd, bool right, int us)
{
	/* Left and right are swapped in this command. */
	send_report(fd, (uint8_t[]){CMD_HAPTIC_PULSE, 8, right ? 0 : 1, us & 0xff, us >> 8,
				    0, 0, 1, 0, 0}, 10);
}
