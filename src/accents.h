/* Related characters for a key, taken from data the system already has. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <xkbcommon/xkbcommon.h>
struct accent {
	char text[16];
	xkb_keysym_t dead; /* accent key that makes it together with the letter, or 0 */
};
int accents(struct xkb_context *ctx, const char *base, struct accent *out, int max);
