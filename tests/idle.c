/* Test helper: prints "idle" after 2.5 s without user activity and "active" when it returns. */
#include <stdio.h>
#include <string.h>
#include <wayland-client.h>
#include "ext-idle-notify-v1.h"
static struct ext_idle_notifier_v1 *mgr;
static struct wl_seat *seat;
static void add(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v)
{
	(void)d, (void)v;
	if (!strcmp(i, "ext_idle_notifier_v1"))
		mgr = wl_registry_bind(r, n, &ext_idle_notifier_v1_interface, 1);
	if (!strcmp(i, "wl_seat"))
		seat = wl_registry_bind(r, n, &wl_seat_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t n) { (void)d, (void)r, (void)n; }
static const struct wl_registry_listener reg = {add, gone};
static void caps(void *d, struct wl_seat *s, uint32_t c) { (void)d, (void)s, (void)c; }
static const struct wl_seat_listener sl = {.capabilities = caps};
static void idled(void *d, struct ext_idle_notification_v1 *n) { (void)d, (void)n; puts("idle"); fflush(stdout); }
static void resumed(void *d, struct ext_idle_notification_v1 *n) { (void)d, (void)n; puts("active"); fflush(stdout); }
static const struct ext_idle_notification_v1_listener nl = {idled, resumed};
int main(void)
{
	struct wl_display *dp = wl_display_connect(NULL);
	if (!dp)
		return 1;
	wl_registry_add_listener(wl_display_get_registry(dp), &reg, NULL);
	wl_display_roundtrip(dp);
	if (!mgr || !seat)
		return 1;
	wl_seat_add_listener(seat, &sl, NULL);
	ext_idle_notification_v1_add_listener(ext_idle_notifier_v1_get_idle_notification(mgr, 2500, seat), &nl, NULL);
	while (wl_display_dispatch(dp) >= 0)
		;
	return 0;
}
