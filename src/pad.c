#include "pad.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/joystick.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <unistd.h>

struct deck_state pads;
enum pad_kind pads_kind;

static struct pad {
	bool used, taken, no_js_told;
	bool to_grab;			/* as soon as nothing is held */
	int event;			/* N in /dev/input/eventN */
	int fd;
	enum pad_kind kind;
	bool digital_triggers, gas;	/* where L2/R2 are found */
	bool right_z;			/* the right stick is Z/RZ, not RX/RY */
	struct input_absinfo abs[ABS_CNT];
	uint8_t js_axis[ABS_CNT];
	uint16_t js_button[KEY_MAX - BTN_MISC + 1];
	struct deck_state st;
} list[MAX_PADS];
static enum pads_mode mode;
static int watch_fd = -1;
static bool rescan;

#define BIT(a, n) ((a)[(n) / 8] >> ((n) % 8) & 1)

static void set(struct pad *p, int bit, bool on)
{
	p->st.buttons = on ? p->st.buttons | B(bit) : p->st.buttons & ~B(bit);
}

static void feed_key(struct pad *p, int code, bool on)
{
	/* Most drivers name the upper and left button by place. Xbox drivers go by the
	 * printed letter, where X is the left one. We go by place, as on the Deck. */
	bool xbox = p->kind == KIND_XBOX;
	switch (code) {
	case BTN_SOUTH: set(p, BI_A, on); break;
	case BTN_EAST: set(p, BI_B, on); break;
	case BTN_NORTH: set(p, xbox ? BI_X : BI_Y, on); break;
	case BTN_WEST: set(p, xbox ? BI_Y : BI_X, on); break;
	case BTN_TL: set(p, BI_L1, on); break;
	case BTN_TR: set(p, BI_R1, on); break;
	case BTN_TL2: set(p, BI_L2, on); break;
	case BTN_TR2: set(p, BI_R2, on); break;
	case BTN_MODE: set(p, BI_STEAM, on); break;
	case BTN_START: set(p, BI_MENU, on); break;
	case BTN_THUMBL: set(p, BI_L3, on); break;
	case BTN_DPAD_UP: set(p, BI_UP, on); break;
	case BTN_DPAD_DOWN: set(p, BI_DOWN, on); break;
	case BTN_DPAD_LEFT: set(p, BI_LEFT, on); break;
	case BTN_DPAD_RIGHT: set(p, BI_RIGHT, on); break;
	}
}

static void trigger(struct pad *p, int bit, double v)
{
	bool was = p->st.buttons & B(bit);
	set(p, bit, (v + 1) / 2 > (was ? .3 : .5));
}

/* v is -1..1 over the whole range of the axis */
static void feed_abs(struct pad *p, int code, double v)
{
	if (code == (p->right_z ? ABS_Z : ABS_RX)) {
		p->st.rx = v;
		return;
	}
	if (code == (p->right_z ? ABS_RZ : ABS_RY)) {
		p->st.ry = -v;
		return;
	}
	switch (code) {
	case ABS_X: p->st.sx = v; break;
	case ABS_Y: p->st.sy = -v; break;
	case ABS_HAT0X: set(p, BI_LEFT, v < -.5); set(p, BI_RIGHT, v > .5); break;
	case ABS_HAT0Y: set(p, BI_UP, v < -.5); set(p, BI_DOWN, v > .5); break;
	case ABS_Z: case ABS_BRAKE:
		if (!p->digital_triggers && p->gas == (code == ABS_BRAKE))
			trigger(p, BI_L2, v);
		break;
	case ABS_RZ: case ABS_GAS:
		if (!p->digital_triggers && p->gas == (code == ABS_GAS))
			trigger(p, BI_R2, v);
		break;
	}
}

static double scaled(const struct pad *p, int code, int value)
{
	const struct input_absinfo *a = &p->abs[code];
	if (a->maximum <= a->minimum)
		return code == ABS_Z || code == ABS_RZ ? -1 : 0;
	return 2. * (value - a->minimum) / ((double)a->maximum - a->minimum) - 1;
}

/* The state of a gamepad whose event device we have just opened or lost track of. */
static void read_state(struct pad *p)
{
	uint8_t keys[KEY_CNT / 8] = {0}, axes[ABS_CNT / 8] = {0};
	ioctl(p->fd, EVIOCGKEY(sizeof keys), keys);
	ioctl(p->fd, EVIOCGBIT(EV_ABS, sizeof axes), axes);
	memset(&p->st, 0, sizeof p->st);
	for (int i = BTN_MISC; i < KEY_CNT; i++)
		if (BIT(keys, i))
			feed_key(p, i, true);
	for (int i = 0; i < ABS_CNT; i++)
		if (BIT(axes, i) && ioctl(p->fd, EVIOCGABS(i), &p->abs[i]) >= 0)
			feed_abs(p, i, scaled(p, i, p->abs[i].value));
}

static bool js_step(struct pad *p)
{
	struct js_event e;
	if (read(p->fd, &e, sizeof e) != sizeof e)
		return false;
	int type = e.type & ~JS_EVENT_INIT;
	if (type == JS_EVENT_BUTTON)
		feed_key(p, p->js_button[e.number], e.value);
	else if (type == JS_EVENT_AXIS && e.number < ABS_CNT)
		feed_abs(p, p->js_axis[e.number], e.value / 32767.);
	return true;
}

static void pad_close(struct pad *p)
{
	if (p->fd >= 0)
		close(p->fd); /* this also ends the grab */
	p->fd = -1;
	p->to_grab = false;
	memset(&p->st, 0, sizeof p->st);
}

static bool sys_read(int event, const char *what, char *out, size_t size)
{
	char path[128];
	snprintf(path, sizeof path, "/sys/class/input/event%d/device/%s", event, what);
	FILE *f = fopen(path, "r");
	if (!f)
		return false;
	bool ok = fgets(out, size, f);
	fclose(f);
	return ok;
}

/* From sysfs, because opening an event device just to look would disturb KDE. */
static bool sys_has(int event, const char *what, int bit)
{
	char text[512];
	unsigned long word[16] = {0};
	int n = 0;
	if (!sys_read(event, what, text, sizeof text))
		return false;
	for (char *t = strtok(text, " \n"); t && n < 16; t = strtok(NULL, " \n"))
		word[n++] = strtoul(t, NULL, 16);
	int at = n - 1 - bit / 64; /* highest word first */
	return at >= 0 && word[at] >> (bit % 64) & 1;
}

static int find_js(int event)
{
	char path[64];
	snprintf(path, sizeof path, "/sys/class/input/event%d/device", event);
	DIR *d = opendir(path);
	int n = -1;
	for (struct dirent *e; d && n < 0 && (e = readdir(d));)
		if (sscanf(e->d_name, "js%d", &n) != 1)
			n = -1;
	if (d)
		closedir(d);
	return n;
}

static const char *test_pad(void) { return getenv("THUMBDECK_TEST_PAD"); }

/* Only once everything is let go. Other programs get nothing after this, so they would
 * believe for ever that the buttons that opened the keyboard are held. */
static void pad_grab(struct pad *p)
{
	if (!p->to_grab || p->st.buttons || hypot(p->st.sx, p->st.sy) > .3 || hypot(p->st.rx, p->st.ry) > .3)
		return;
	p->to_grab = false;
	if (ioctl(p->fd, EVIOCGRAB, 1) < 0)
		fprintf(stderr, "thumbdeck: another program holds the gamepad: %s\n", strerror(errno));
}

static void pad_open(struct pad *p)
{
	char path[64];
	p->taken = mode >= PADS_SHARED; /* the event device */
	if (test_pad()) {
		p->fd = open(test_pad(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
		return;
	}
	if (p->taken) {
		snprintf(path, sizeof path, "/dev/input/event%d", p->event);
		p->fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (p->fd < 0)
			p->fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (p->fd < 0)
			return;
		read_state(p);
		p->to_grab = mode == PADS_TAKEN;
		pad_grab(p);
		return;
	}
	int js = find_js(p->event);
	if (js < 0) {
		if (!p->no_js_told && !rescan)
			fprintf(stderr, "thumbdeck: no joystick device for this gamepad (joydev), "
					"its buttons cannot open the keyboard\n");
		p->no_js_told |= !rescan;
		return;
	}
	snprintf(path, sizeof path, "/dev/input/js%d", js);
	p->fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (p->fd < 0)
		return;
	ioctl(p->fd, JSIOCGAXMAP, p->js_axis);
	ioctl(p->fd, JSIOCGBTNMAP, p->js_button);
	while (js_step(p)) /* it starts with the current state */
		;
}

static void scan(void)
{
	bool seen[MAX_PADS] = {false};
	struct dirent *e;
	int n;
	DIR *d = test_pad() ? NULL : opendir("/sys/class/input");
	while (d && (e = readdir(d))) {
		if (sscanf(e->d_name, "event%d", &n) != 1)
			continue;
		int i = 0, free_slot = -1;
		for (; i < MAX_PADS && !(list[i].used && list[i].event == n); i++)
			if (!list[i].used && free_slot < 0)
				free_slot = i;
		if (i < MAX_PADS) {
			seen[i] = true;
			continue;
		}
		char id[16] = "";
		if (free_slot < 0 || !sys_has(n, "capabilities/key", BTN_GAMEPAD) ||
		    !sys_read(n, "id/vendor", id, sizeof id))
			continue;
		int vendor = strtol(id, NULL, 16);
		if (vendor == 0x28de) /* the Deck's own controls, see deck.c */
			continue;
		struct pad *p = &list[free_slot];
		*p = (struct pad){.used = true, .event = n, .fd = -1,
			.kind = vendor == 0x054c ? KIND_SONY : vendor == 0x057e ? KIND_NINTENDO : KIND_XBOX,
			.gas = sys_has(n, "capabilities/abs", ABS_GAS)};
		/* Xbox over Bluetooth claims trigger buttons too, but never sends them. */
		p->digital_triggers = !p->gas && sys_has(n, "capabilities/key", BTN_TL2);
		p->right_z = (p->gas || p->digital_triggers) && !sys_has(n, "capabilities/abs", ABS_RX);
		seen[free_slot] = true;
	}
	if (d)
		closedir(d);
	if (test_pad()) {
		if (!list[0].used) {
			const char *v = getenv("THUMBDECK_TEST_PAD_KIND");
			list[0] = (struct pad){.used = true, .fd = -1, .kind = v ? atoi(v) : KIND_XBOX};
			for (int i = 0; i < ABS_CNT; i++)
				list[0].abs[i] = i == ABS_Z || i == ABS_RZ ? (struct input_absinfo){.maximum = 255}
					: i >= ABS_HAT0X && i <= ABS_HAT0Y ? (struct input_absinfo){.minimum = -1, .maximum = 1}
					: (struct input_absinfo){.minimum = -32768, .maximum = 32767};
		}
		seen[0] = true;
	}
	for (int i = 0; i < MAX_PADS; i++)
		if (list[i].used && !seen[i]) {
			pad_close(&list[i]);
			list[i].used = false;
		}
}

static void combine(void)
{
	memset(&pads, 0, sizeof pads);
	for (int i = 0; i < MAX_PADS; i++) {
		if (!list[i].used)
			continue;
		pads.buttons |= list[i].st.buttons;
		if (hypot(list[i].st.sx, list[i].st.sy) > hypot(pads.sx, pads.sy)) {
			pads.sx = list[i].st.sx;
			pads.sy = list[i].st.sy;
		}
		if (hypot(list[i].st.rx, list[i].st.ry) > hypot(pads.rx, pads.ry)) {
			pads.rx = list[i].st.rx;
			pads.ry = list[i].st.ry;
		}
	}
}

int pads_count(void)
{
	int n = 0;
	for (int i = 0; i < MAX_PADS; i++)
		n += list[i].used;
	return n;
}

bool pads_update(enum pads_mode want)
{
	bool changed = want != mode;
	if (want == PADS_OFF) {
		for (int i = 0; i < MAX_PADS; i++)
			if (list[i].used) {
				pad_close(&list[i]);
				list[i].used = false;
			}
		if (watch_fd >= 0)
			close(watch_fd);
		watch_fd = -1;
	} else {
		if (watch_fd < 0) {
			watch_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
			/* IN_ATTRIB: access is granted a moment after a device appears */
			inotify_add_watch(watch_fd, "/dev/input", IN_CREATE | IN_DELETE | IN_ATTRIB);
			rescan = true;
		}
		mode = want;
		if (rescan || changed) {
			scan();
			for (int i = 0; i < MAX_PADS; i++) {
				struct pad *p = &list[i];
				if (!p->used)
					continue;
				if (changed)
					pad_close(p);
				if (p->fd < 0)
					pad_open(p);
			}
			rescan = false;
			changed = true;
		}
	}
	mode = want;
	if (changed) {
		combine();
		for (int i = 0; i < MAX_PADS && pads_kind == KIND_DECK; i++)
			if (list[i].used)
				pads_kind = list[i].kind;
	}
	return changed;
}

void pads_poll(struct pollfd *p)
{
	for (int i = 0; i < MAX_PADS; i++)
		p[i] = (struct pollfd){list[i].used ? list[i].fd : -1, POLLIN, 0};
	p[MAX_PADS] = (struct pollfd){watch_fd, POLLIN, 0};
}

void pads_read(void (*report)(void))
{
	char junk[4096];
	while (watch_fd >= 0 && read(watch_fd, junk, sizeof junk) > 0)
		rescan = true;
	for (int i = 0; i < MAX_PADS; i++) {
		struct pad *p = &list[i];
		while (p->used && p->fd >= 0) {
			struct deck_state old = p->st;
			errno = 0;
			if (p->taken || test_pad()) {
				struct input_event e;
				if (read(p->fd, &e, sizeof e) != sizeof e)
					break;
				if (e.type == EV_SYN && e.code == SYN_DROPPED)
					read_state(p);
				else if (e.type == EV_KEY && e.value != 2)
					feed_key(p, e.code, e.value);
				else if (e.type == EV_ABS && e.code < ABS_CNT)
					feed_abs(p, e.code, scaled(p, e.code, e.value));
			} else if (!js_step(p)) {
				break;
			}
			if (!memcmp(&old, &p->st, sizeof old))
				continue;
			pad_grab(p);
			if (old.buttons != p->st.buttons)
				pads_kind = p->kind;
			combine();
			report();
		}
		if (p->used && p->fd >= 0 && errno == ENODEV) { /* unplugged or switched off */
			pad_close(p);
			p->used = false;
			combine();
			report();
		}
	}
}
