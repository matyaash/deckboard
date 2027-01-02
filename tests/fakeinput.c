/* Test helper for KWin: simulated finger, mouse and key presses. Reads lines:
 * "td X Y" / "tm X Y" / "tu" / "tc" finger down/move/up/taken over by KDE, "m X Y" move mouse, "c" click, "k CODE" key tap. */
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <string.h>
#include <wayland-client.h>
#include "fake-input.h"

static struct org_kde_kwin_fake_input *fi;
static void add(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v)
{
	(void)d;
	if (!strcmp(i, "org_kde_kwin_fake_input"))
		fi = wl_registry_bind(r, n, &org_kde_kwin_fake_input_interface, v < 4 ? v : 4);
}
static void gone(void *d, struct wl_registry *r, uint32_t n) { (void)d, (void)r, (void)n; }
static const struct wl_registry_listener reg = {add, gone};

int main(void)
{
	struct wl_display *dp = wl_display_connect(NULL);
	if (!dp)
		return 1;
	wl_registry_add_listener(wl_display_get_registry(dp), &reg, NULL);
	wl_display_roundtrip(dp);
	if (!fi)
		return 1;
	org_kde_kwin_fake_input_authenticate(fi, "thumbdeck test", "test");
	char line[64];
	int x, y;
	while (fgets(line, sizeof line, stdin)) {
		if (sscanf(line, "td %d %d", &x, &y) == 2) {
			org_kde_kwin_fake_input_touch_down(fi, 1, wl_fixed_from_int(x), wl_fixed_from_int(y));
			org_kde_kwin_fake_input_touch_frame(fi);
		} else if (sscanf(line, "tm %d %d", &x, &y) == 2) {
			org_kde_kwin_fake_input_touch_motion(fi, 1, wl_fixed_from_int(x), wl_fixed_from_int(y));
			org_kde_kwin_fake_input_touch_frame(fi);
		} else if (!strncmp(line, "tc", 2)) {
			org_kde_kwin_fake_input_touch_cancel(fi);
		} else if (!strncmp(line, "tu", 2)) {
			org_kde_kwin_fake_input_touch_up(fi, 1);
			org_kde_kwin_fake_input_touch_frame(fi);
		} else if (sscanf(line, "m %d %d", &x, &y) == 2) {
			org_kde_kwin_fake_input_pointer_motion_absolute(fi, wl_fixed_from_int(x), wl_fixed_from_int(y));
		} else if (*line == 'c') {
			org_kde_kwin_fake_input_button(fi, BTN_LEFT, 1);
			org_kde_kwin_fake_input_button(fi, BTN_LEFT, 0);
		} else if (sscanf(line, "k %d", &x) == 1) {
			org_kde_kwin_fake_input_keyboard_key(fi, x, 1);
			org_kde_kwin_fake_input_keyboard_key(fi, x, 0);
		}
		wl_display_roundtrip(dp);
		puts("ok");
		fflush(stdout);
	}
	return 0;
}
