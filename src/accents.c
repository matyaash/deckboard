#include "accents.h"
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-compose.h>

/* ---- the list from KDE's own keyboard, if it is installed ---- */

/* Reads the JSON string at *p (which points at the quote) and moves past it. */
static bool json_string(const char **p, char *out, size_t n)
{
	size_t len = 0;
	const char *s = *p;
	if (*s++ != '"')
		return false;
	while (*s && *s != '"') {
		char u[6];
		int ul = 1;
		u[0] = *s++;
		if (u[0] == '\\' && *s == 'u') {
			char hex[5] = "";
			strncpy(hex, s + 1, 4);
			if (strlen(hex) < 4)
				return false;
			ul = g_unichar_to_utf8(strtoul(hex, NULL, 16), u);
			s += 5;
		} else if (u[0] == '\\' && *s) {
			u[0] = *s++;
		}
		if (len + ul >= n)
			return false;
		memcpy(out + len, u, ul);
		len += ul;
	}
	out[len] = 0;
	*p = s + 1;
	return *s == '"';
}

static const char *skip(const char *s, const char *set) { return s + strspn(s, set); }

static int from_json(const char *json, const char *base, struct accent *out, int max)
{
	const char *p = strstr(json, "\"map\"");
	if (!p || !(p = strchr(p, '{')))
		return 0;
	p++;
	for (;;) {
		char key[64], val[64];
		p = skip(p, " \t\r\n,");
		if (!json_string(&p, key, sizeof key))
			return 0;
		p = skip(p, " \t\r\n:");
		if (*p++ != '[')
			return 0;
		int n = 0;
		while (*(p = skip(p, " \t\r\n,")) == '"') {
			if (!json_string(&p, val, sizeof val))
				return 0;
			if (n < max && strlen(val) < sizeof out->text) {
				out[n] = (struct accent){0};
				strcpy(out[n++].text, val);
			}
		}
		if (*p++ != ']')
			return 0;
		if (!strcmp(key, base))
			return n;
	}
}

static int from_kde(const char *base, struct accent *out, int max)
{
	const char *home = getenv("XDG_DATA_HOME"), *dirs = getenv("XDG_DATA_DIRS");
	char all[4096];
	if (home && *home)
		snprintf(all, sizeof all, "%s:", home);
	else
		snprintf(all, sizeof all, "%s/.local/share:", getenv("HOME") ? getenv("HOME") : "");
	strncat(all, dirs && *dirs ? dirs : "/usr/local/share:/usr/share", sizeof all - strlen(all) - 1);
	char *save, *json = NULL;
	for (char *d = strtok_r(all, ":", &save); d && !json; d = strtok_r(NULL, ":", &save)) {
		char path[4200];
		snprintf(path, sizeof path, "%s/plasma/keyboard/diacritics/base.json", d);
		g_file_get_contents(path, &json, NULL, NULL);
	}
	if (!json)
		return 0;
	int n = from_json(json, base, out, max);
	gunichar c = g_utf8_get_char(base);
	if (!n && g_unichar_tolower(c) != c) { /* the list only has small letters */
		char low[8] = "";
		g_unichar_to_utf8(g_unichar_tolower(c), low);
		int all_n = from_json(json, low, out, max);
		for (int i = 0; i < all_n; i++) {
			gunichar a = g_utf8_get_char(out[i].text), b = g_unichar_toupper(a);
			if (a == b) /* no capital form */
				continue;
			char rest[16], *r = g_utf8_next_char(out[i].text);
			strcpy(rest, r);
			char up[8] = "";
			g_unichar_to_utf8(b, up);
			struct accent v = {0};
			snprintf(v.text, sizeof v.text, "%s%.8s", up, rest);
			out[n++] = v;
		}
	}
	g_free(json);
	return n;
}

/* ---- the system's compose table: accent key + letter = character ---- */

static const xkb_keysym_t dead_keys[] = {
	XKB_KEY_dead_acute, XKB_KEY_dead_grave, XKB_KEY_dead_circumflex, XKB_KEY_dead_diaeresis,
	XKB_KEY_dead_tilde, XKB_KEY_dead_abovering, XKB_KEY_dead_caron, XKB_KEY_dead_cedilla,
	XKB_KEY_dead_stroke, XKB_KEY_dead_ogonek, XKB_KEY_dead_macron, XKB_KEY_dead_breve,
	XKB_KEY_dead_doubleacute, XKB_KEY_dead_abovedot, XKB_KEY_dead_belowcomma, XKB_KEY_dead_horn,
	XKB_KEY_dead_hook, XKB_KEY_dead_belowdot,
};
enum { NDEAD = sizeof dead_keys / sizeof *dead_keys };

static bool compose(struct xkb_compose_state *st, const xkb_keysym_t *syms, int n, char *out, size_t size)
{
	xkb_compose_state_reset(st);
	for (int i = 0; i < n; i++)
		xkb_compose_state_feed(st, syms[i]);
	return xkb_compose_state_get_status(st) == XKB_COMPOSE_COMPOSED &&
	       xkb_compose_state_get_utf8(st, out, size) > 0 && strlen(out) < size;
}

static void add(struct accent *out, int *n, int max, const char *text, xkb_keysym_t dead)
{
	for (int i = 0; i < *n; i++)
		if (!strcmp(out[i].text, text)) {
			if (!out[i].dead)
				out[i].dead = dead;
			return;
		}
	if (*n >= max)
		return;
	out[*n] = (struct accent){.dead = dead};
	strcpy(out[(*n)++].text, text);
}

int accents(struct xkb_context *ctx, const char *base, struct accent *out, int max)
{
	static struct xkb_compose_state *st;
	static bool tried;
	if (!*base || *g_utf8_next_char(base))
		return 0; /* not a single character */
	int n = from_kde(base, out, max);
	if (!tried) {
		tried = true;
		struct xkb_compose_table *t =
			xkb_compose_table_new_from_locale(ctx, "en_US.UTF-8", XKB_COMPOSE_COMPILE_NO_FLAGS);
		if (t)
			st = xkb_compose_state_new(t, XKB_COMPOSE_STATE_NO_FLAGS);
		xkb_compose_table_unref(t);
	}
	if (!st)
		return n;
	int limit = n ? n : max; /* KDE's list is complete; then only learn the accent keys */
	xkb_keysym_t sym = xkb_utf32_to_keysym(g_utf8_get_char(base));
	char text[16];
	/* ae, oe, ss, ?? and the like; placed after the common accents */
	const xkb_keysym_t second[] = {sym, XKB_KEY_e, XKB_KEY_E};
	for (int i = 0; i < NDEAD; i++) {
		for (int k = 0; i == 6 && k < 3; k++)
			if ((k == 0 || strchr("aoAO", *base)) &&
			    compose(st, (xkb_keysym_t[]){XKB_KEY_Multi_key, sym, second[k]}, 3, text, sizeof text))
				add(out, &n, limit, text, 0);
		if (compose(st, (xkb_keysym_t[]){dead_keys[i], sym}, 2, text, sizeof text))
			add(out, &n, limit, text, dead_keys[i]);
	}
	return n;
}
