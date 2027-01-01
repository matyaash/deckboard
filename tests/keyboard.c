/* Test helper: plugs in a keyboard with the given layouts until stdin closes. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#include "virtual-keyboard-unstable-v1.h"
static struct zwp_virtual_keyboard_manager_v1 *mgr;
static struct wl_seat *seat;
static void add(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v)
{
	(void)d, (void)v;
	if (!strcmp(i, "zwp_virtual_keyboard_manager_v1"))
		mgr = wl_registry_bind(r, n, &zwp_virtual_keyboard_manager_v1_interface, 1);
	else if (!strcmp(i, "wl_seat"))
		seat = wl_registry_bind(r, n, &wl_seat_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t n) { (void)d, (void)r, (void)n; }
int main(int argc, char **argv)
{
	struct wl_display *d = wl_display_connect(NULL);
	static const struct wl_registry_listener l = {add, gone};
	wl_registry_add_listener(wl_display_get_registry(d), &l, NULL);
	wl_display_roundtrip(d);
	struct xkb_rule_names names = {.layout = argc > 1 ? argv[1] : "us"};
	struct xkb_keymap *m = xkb_keymap_new_from_names(xkb_context_new(0), &names, 0);
	char *s = xkb_keymap_get_as_string(m, XKB_KEYMAP_FORMAT_TEXT_V1);
	int fd = memfd_create("keymap", 0);
	size_t n = strlen(s) + 1;
	if (write(fd, s, n) != (ssize_t)n)
		return 1;
	struct zwp_virtual_keyboard_v1 *k = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(mgr, seat);
	zwp_virtual_keyboard_v1_keymap(k, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, n);
	wl_display_roundtrip(d);
	zwp_virtual_keyboard_v1_key(k, 0, 183, 1); /* F13: a key press makes it the current keyboard */
	zwp_virtual_keyboard_v1_key(k, 1, 183, 0);
	wl_display_roundtrip(d);
	puts("ready");
	fflush(stdout);
	int code; /* then a key to tap per line */
	for (uint32_t t = 2; scanf("%d", &code) == 1; t += 2) {
		zwp_virtual_keyboard_v1_key(k, t, code, 1);
		zwp_virtual_keyboard_v1_key(k, t + 1, code, 0);
		wl_display_roundtrip(d);
	}
	return 0;
}
