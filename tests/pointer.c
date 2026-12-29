/* Test helper: a virtual mouse driven from stdin (m X Y, d, u). */
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <string.h>
#include <wayland-client.h>
#include "wlr-virtual-pointer-unstable-v1.h"
static struct zwlr_virtual_pointer_manager_v1 *mgr;
static void add(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v)
{
	(void)d, (void)v;
	if (!strcmp(i, "zwlr_virtual_pointer_manager_v1"))
		mgr = wl_registry_bind(r, n, &zwlr_virtual_pointer_manager_v1_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t n) { (void)d, (void)r, (void)n; }
int main(void)
{
	struct wl_display *d = wl_display_connect(NULL);
	static const struct wl_registry_listener l = {add, gone};
	wl_registry_add_listener(wl_display_get_registry(d), &l, NULL);
	wl_display_roundtrip(d);
	struct zwlr_virtual_pointer_v1 *p = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(mgr, NULL);
	wl_display_roundtrip(d);
	char s[64];
	for (int t = 0, x, y; fgets(s, sizeof s, stdin); t++) {
		if (sscanf(s, "m %d %d", &x, &y) == 2)
			zwlr_virtual_pointer_v1_motion_absolute(p, t, x, y, 1280, 800);
		else
			zwlr_virtual_pointer_v1_button(p, t, BTN_LEFT, *s == 'd');
		zwlr_virtual_pointer_v1_frame(p);
		wl_display_roundtrip(d);
	}
	return 0;
}
