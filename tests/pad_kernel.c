/* Gamepad test against a real Linux kernel; runs as the only program of a small
 * virtual machine, see tests/pad_kernel.sh. Uses src/pad.c as it is. */
#include "../src/pad.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

static int fails, reports, kde = -1, kde_users;
static uint64_t seen;
static void changed(void) { reports++; seen |= pads.buttons; }
static void check(const char *what, bool ok)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	fails += !ok;
}
static void ev(int fd, int t, int c, int v)
{
	struct input_event e[2] = {{.type = t, .code = c, .value = v}, {.type = EV_SYN}};
	if (write(fd, e, sizeof e) < 0)
		perror("write");
	usleep(20000);
}
static int make(const char *name, int vendor, const int *keys, const int (*axes)[3])
{
	int fd = open("/dev/uinput", O_WRONLY);
	ioctl(fd, UI_SET_EVBIT, EV_KEY);
	ioctl(fd, UI_SET_EVBIT, EV_ABS);
	for (; *keys; keys++)
		ioctl(fd, UI_SET_KEYBIT, *keys);
	for (; axes && (*axes)[2]; axes++) {
		struct uinput_abs_setup a = {.code = (*axes)[0], .absinfo = {.minimum = (*axes)[1], .maximum = (*axes)[2]}};
		ioctl(fd, UI_ABS_SETUP, &a);
	}
	struct uinput_setup s = {.id = {BUS_USB, vendor, 0x02ea, 1}};
	strcpy(s.name, name);
	ioctl(fd, UI_DEV_SETUP, &s);
	if (ioctl(fd, UI_DEV_CREATE) < 0)
		perror("create");
	usleep(300000);
	return fd;
}
static int node(const char *name) /* open the event device of this name, as another program would */
{
	for (int i = 0; i < 32; i++) {
		char p[64], n[80] = "";
		snprintf(p, sizeof p, "/sys/class/input/event%d/device/name", i);
		FILE *f = fopen(p, "r");
		if (!f)
			continue;
		if (fgets(n, sizeof n, f))
			n[strcspn(n, "\n")] = 0;
		fclose(f);
		if (!strcmp(n, name))
			return i;
	}
	return -1;
}
static int kde_look(void) /* counts like KWin: others that have the device open */
{
	char b[4096];
	ssize_t n = read(kde, b, sizeof b);
	for (char *p = b; n > 0 && p < b + n; p += sizeof(struct inotify_event) + ((struct inotify_event *)p)->len)
		kde_users += ((struct inotify_event *)p)->mask & IN_OPEN ? 1 : -1;
	return kde_users;
}
static void turn(enum pads_mode m)
{
	for (int i = 0; i < 3; i++) {
		pads_update(m);
		struct pollfd p[PAD_FDS];
		pads_poll(p);
		if (poll(p, PAD_FDS, 30) > 0)
			pads_read(changed);
	}
	pads_update(m);
}

int main(void)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	mount("proc", "/proc", "proc", 0, "");
	mount("sys", "/sys", "sysfs", 0, "");
	mount("dev", "/dev", "devtmpfs", 0, "");
	int con = open("/dev/console", O_RDWR);
	dup2(con, 1);
	dup2(con, 2);
	int ko = open("/joydev.ko", O_RDONLY);
	check("joystick driver loads", syscall(SYS_finit_module, ko, "", 0) == 0);

	static const int xb[] = {BTN_A, BTN_B, BTN_X, BTN_Y, BTN_TL, BTN_TR, BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR, 0};
	static const int xa[][3] = {{ABS_X, -32768, 32767}, {ABS_Y, -32768, 32767}, {ABS_RX, -32768, 32767}, {ABS_RY, -32768, 32767},
				    {ABS_Z, 0, 1023}, {ABS_RZ, 0, 1023}, {ABS_HAT0X, -1, 1}, {ABS_HAT0Y, -1, 1}, {0}};
	int x = make("xbox", 0x045e, xb, xa);
	static const int kb[] = {KEY_A, KEY_B, 0};
	int other = make("keyboard", 0x1234, kb, NULL);
	static const int dk[] = {BTN_A, BTN_B, BTN_MODE, 0};
	static const int da[][3] = {{ABS_X, -100, 100}, {ABS_Y, -100, 100}, {0}};
	int deck = make("Steam Deck", 0x28de, dk, da);

	char path[64];
	snprintf(path, sizeof path, "/dev/input/event%d", node("xbox"));
	int app = open(path, O_RDONLY | O_NONBLOCK);
	kde = inotify_init1(IN_NONBLOCK);
	inotify_add_watch(kde, path, IN_OPEN | IN_CLOSE);

	turn(PADS_WATCHED);
	check("finds the gamepad, not the keyboard or the Deck itself", pads_count() == 1 && pads_kind == KIND_XBOX);
	check("at rest nothing is pressed", !pads.buttons && fabs(pads.sx) < .01 && fabs(pads.sy) < .01);
	ev(x, EV_KEY, BTN_MODE, 1); ev(x, EV_KEY, BTN_X, 1);
	turn(PADS_WATCHED);
	check("Xbox + X is seen while hidden", pads.buttons == (B(BI_STEAM) | B(BI_X)));
	check("KDE does not notice while hidden", kde_look() == 0);
	struct input_event e[64];
	ssize_t n;
	bool got = false;
	while ((n = read(app, e, sizeof e)) > 0)
		got = true;
	check("other programs get the buttons while hidden", got);

	turn(PADS_TAKEN);
	check("held buttons are known after taking", pads.buttons == (B(BI_STEAM) | B(BI_X)));
	check("KDE sees it is in use while open", kde_look() == 1);
	ev(x, EV_KEY, BTN_X, 0); ev(x, EV_KEY, BTN_MODE, 0);
	turn(PADS_TAKEN);
	check("released", !pads.buttons);
	int held = 0;
	while ((n = read(app, e, sizeof e)) > 0)
		for (size_t i = 0; i < n / sizeof *e; i++)
			held += e[i].type == EV_KEY ? (e[i].value ? 1 : -1) : 0;
	check("other programs see them let go as well", held == -2); /* they got the presses before */
	static const struct { int type, code, value, back, bit; const char *name; } m[] = {
		{EV_KEY, BTN_A, 1, 0, BI_A, "A"}, {EV_KEY, BTN_B, 1, 0, BI_B, "B"}, {EV_KEY, BTN_X, 1, 0, BI_X, "X"},
		{EV_KEY, BTN_Y, 1, 0, BI_Y, "Y"}, {EV_KEY, BTN_START, 1, 0, BI_MENU, "Menu"}, {EV_KEY, BTN_THUMBL, 1, 0, BI_L3, "LS"},
		{EV_ABS, ABS_Z, 1023, 0, BI_L2, "LT"}, {EV_ABS, ABS_RZ, 1023, 0, BI_R2, "RT"},
		{EV_ABS, ABS_HAT0X, -1, 0, BI_LEFT, "d-pad left"}, {EV_ABS, ABS_HAT0X, 1, 0, BI_RIGHT, "d-pad right"},
		{EV_ABS, ABS_HAT0Y, -1, 0, BI_UP, "d-pad up"}, {EV_ABS, ABS_HAT0Y, 1, 0, BI_DOWN, "d-pad down"}};
	for (int mode = PADS_WATCHED; mode <= PADS_TAKEN; mode++) {
		turn(mode);
		for (size_t i = 0; i < sizeof m / sizeof *m; i++) {
			char what[80];
			ev(x, m[i].type, m[i].code, m[i].value); turn(mode);
			bool on = pads.buttons == B(m[i].bit);
			ev(x, m[i].type, m[i].code, m[i].back); turn(mode);
			snprintf(what, sizeof what, "%s: %s", mode == PADS_TAKEN ? "open" : "hidden", m[i].name);
			check(what, on && !pads.buttons);
		}
		ev(x, EV_ABS, ABS_Y, -32768); turn(mode);
		check("stick up", pads.sy > .95 && fabs(pads.sx) < .05);
		ev(x, EV_ABS, ABS_Y, 0); ev(x, EV_ABS, ABS_RX, 32767); turn(mode);
		check("right stick is only the right stick", pads.rx > .95 && fabs(pads.ry) < .05 && fabs(pads.sy) < .05 && fabs(pads.sx) < .05 && !pads.buttons);
		ev(x, EV_ABS, ABS_RX, 0);
	}
	while (read(app, e, sizeof e) > 0)
		;
	turn(PADS_TAKEN);
	seen = 0; reports = 0;
	ev(x, EV_KEY, BTN_A, 1); ev(x, EV_KEY, BTN_A, 0);
	turn(PADS_TAKEN);
	check("a quick tap is not lost", seen == B(BI_A) && reports == 2);
	check("nothing else gets the buttons while open", read(app, e, sizeof e) < 0 && errno == EAGAIN);
	turn(PADS_WATCHED);
	kde_look();
	check("KDE gets it back after closing", kde_users == 0);
	ev(x, EV_KEY, BTN_B, 1); ev(x, EV_KEY, BTN_B, 0);
	check("other programs too", read(app, e, sizeof e) > 0);

	turn(PADS_TAKEN);
	int s = make("playstation", 0x054c, (int[]){BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_TL2, BTN_TR2, BTN_START, BTN_MODE, BTN_THUMBL, 0},
		     (const int[][3]){{ABS_X, 0, 255}, {ABS_Y, 0, 255}, {ABS_Z, 0, 255}, {ABS_RZ, 0, 255}, {ABS_HAT0X, -1, 1}, {ABS_HAT0Y, -1, 1}, {0}});
	turn(PADS_TAKEN);
	check("a second gamepad joins while open", pads_count() == 2);
	ev(s, EV_ABS, ABS_X, 127); ev(s, EV_ABS, ABS_Y, 127);
	ev(s, EV_KEY, BTN_WEST, 1); turn(PADS_TAKEN);
	check("PlayStation square is the Deck's X", pads.buttons == B(BI_X) && pads_kind == KIND_SONY);
	ev(s, EV_KEY, BTN_WEST, 0); ev(s, EV_KEY, BTN_TR2, 1); turn(PADS_TAKEN);
	check("PlayStation R2", pads.buttons == B(BI_R2));
	ioctl(s, UI_DEV_DESTROY);
	usleep(200000);
	turn(PADS_TAKEN);
	check("switching it off lets go of its buttons", pads_count() == 1 && !pads.buttons);
	/* Model 1708 over Bluetooth: it claims 15 buttons in a row, but never sends C, Z, TL2 and TR2. */
	static const int bt[] = {BTN_A, BTN_B, BTN_C, BTN_X, BTN_Y, BTN_Z, BTN_TL, BTN_TR, BTN_TL2, BTN_TR2,
				 BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR, 0};
	int b = make("xbox bluetooth", 0x045e, bt, (const int[][3]){{ABS_X, 0, 65535}, {ABS_Y, 0, 65535}, {ABS_Z, 0, 65535}, {ABS_RZ, 0, 65535},
								    {ABS_BRAKE, 0, 1023}, {ABS_GAS, 0, 1023}, {0}});
	ev(b, EV_ABS, ABS_X, 32768); ev(b, EV_ABS, ABS_Y, 32768);
	ev(b, EV_ABS, ABS_Z, 65535); turn(PADS_TAKEN);
	ev(b, EV_ABS, ABS_RZ, 0); turn(PADS_TAKEN);
	check("Xbox over Bluetooth: right stick, not the triggers", pads.rx > .95 && pads.ry > .95 && !pads.buttons);
	ev(b, EV_ABS, ABS_GAS, 1023); turn(PADS_TAKEN);
	check("Xbox over Bluetooth: RT", pads.buttons == B(BI_R2));
	ev(b, EV_ABS, ABS_GAS, 0); ev(b, EV_ABS, ABS_BRAKE, 1023); turn(PADS_TAKEN);
	check("Xbox over Bluetooth: LT", pads.buttons == B(BI_L2));
	ev(b, EV_ABS, ABS_BRAKE, 0); turn(PADS_TAKEN);
	check("and let go", !pads.buttons);
	pads_update(PADS_OFF);
	check("off lets go of everything", pads_count() == 0);
	(void)other, (void)deck;
	printf(fails ? "KERNEL TEST FAILED: %d\n" : "KERNEL TEST PASSED\n", fails);
	sync();
	reboot(RB_POWER_OFF);
}
