#include "deck.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <sys/stat.h>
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
	const char *log = getenv("THUMBDECK_TEST_REPORTS");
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
		perror("thumbdeck: controller command");
}

/* The Deck exposes several hidraw nodes; the real controller is the one with
 * a vendor-defined usage page (report descriptor starts 06 xx ff). Another is the
 * mouse it pretends to be (05 01 09 02). */
static bool is_node(int n, bool mouse)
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
	uint8_t d[4] = {0};
	len = fread(d, 1, 4, f);
	fclose(f);
	return len == 4 && (mouse ? !memcmp(d, "\x05\x01\x09\x02", 4) : d[0] == 0x06 && d[2] == 0xff);
}

int deck_open(void)
{
	const char *test = getenv("THUMBDECK_TEST_HID");
	if (test)
		return open(test, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	for (int i = 0; i < 64; i++) {
		if (!is_node(i, false))
			continue;
		char path[32];
		snprintf(path, sizeof path, "/dev/hidraw%d", i);
		int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (fd >= 0)
			return fd;
		static bool told;
		if (!told)
			fprintf(stderr, "thumbdeck: cannot open %s: %s\n", path, strerror(errno));
		told = true;
	}
	return -1;
}

int deck_open_mouse(void)
{
	const char *test = getenv("THUMBDECK_TEST_MOUSE");
	if (test || getenv("THUMBDECK_TEST_HID"))
		return test ? open(test, O_RDONLY | O_NONBLOCK | O_CLOEXEC) : -1;
	for (int i = 0; i < 64; i++) {
		char path[32];
		snprintf(path, sizeof path, "/dev/hidraw%d", i);
		if (is_node(i, true))
			return open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	}
	return -1;
}

bool deck_in_use(int fd, char *who, size_t n)
{
	const char *test = getenv("THUMBDECK_TEST_IGNORE");
	int ignore = test ? atoi(test) : 0;
	struct stat us, st;
	bool used = false;
	DIR *proc = fstat(fd, &us) == 0 ? opendir("/proc") : NULL;
	who[0] = 0;
	for (struct dirent *e; proc && !used && (e = readdir(proc));) {
		int pid = atoi(e->d_name);
		if (pid <= 0 || pid == getpid() || pid == ignore)
			continue;
		char path[320], name[32] = "";
		snprintf(path, sizeof path, "/proc/%d/comm", pid);
		FILE *f = fopen(path, "r");
		if (f) {
			if (fgets(name, sizeof name, f))
				name[strcspn(name, "\n")] = 0;
			fclose(f);
		}
		snprintf(path, sizeof path, "/proc/%d/fd", pid);
		DIR *fds = opendir(path);
		for (struct dirent *d; fds && (d = readdir(fds));) {
			snprintf(path, sizeof path, "/proc/%d/fd/%s", pid, d->d_name);
			if (stat(path, &st) < 0 || st.st_dev != us.st_dev || st.st_ino != us.st_ino)
				continue;
			/* who only reads cannot have switched anything off */
			unsigned flags = 0;
			snprintf(path, sizeof path, "/proc/%d/fdinfo/%s", pid, d->d_name);
			if ((f = fopen(path, "r"))) {
				if (fscanf(f, "pos: %*s flags: %o", &flags) != 1)
					flags = O_RDWR;
				fclose(f);
			}
			if ((flags & O_ACCMODE) == O_RDONLY)
				continue;
			snprintf(who, n, "%s", name);
			/* System Settings only wants to know whether there is a controller. */
			used = strcmp(name, "systemsettings") && strcmp(name, "kcmshell6");
			break;
		}
		if (fds)
			closedir(fds);
	}
	if (proc)
		closedir(proc);
	return used;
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
		st->lp = d[56] | d[57] << 8;
		st->rp = d[58] | d[59] << 8;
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
