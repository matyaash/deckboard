/* Color themes. Six colors each; the rest is worked out, so that everything stays readable.
 * Part of main.c. The palettes of others are named in THEME-LICENSES.txt. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { STEAM_LOOK, SYSTEM_LOOK, CUSTOM_LOOK = 10, NCUSTOM = 2, NTHEMES = CUSTOM_LOOK + NCUSTOM };
struct colors { uint32_t panel, key, special, text, accent, glyph; };
/* In the order of the user: what stands next to each other also goes well together. */
static const struct theme { const char *title, *name, *about; struct colors c; } themes[NTHEMES] = {
	{"Steam", "steam", "The original look", {0x23262e, 0x0e141b, 0x000000, 0xffffff, 0x1a9fff, 0xb8bcbf}},
	{"System", "system", "Your KDE colors", {0}},
	{"Black", "black", "For OLED screens", {0x1c1f23, 0x000000, 0x000000, 0xd8dadc, 0x1a9fff, 0x9a9ea2}},
	{"Abyss", "abyss", "Deep blue and teal", {0x10202e, 0x0a1420, 0x050b13, 0xe6f4f7, 0x1fd1c1, 0x8fb0bd}},
	{"Ember", "ember", "Dark and warm", {0x2e2422, 0x1c1513, 0x100b0a, 0xfbeee6, 0xff8a4c, 0xbfa79b}},
	{"Catppuccin", "catppuccin", "by Catppuccin", {0x313244, 0x1e1e2e, 0x11111b, 0xcdd6f4, 0xcba6f7, 0xa6adc8}},
	{"Solarized", "solarized", "by Ethan Schoonover", {0x0b4350, 0x002b36, 0x001f27, 0xeee8d5, 0x268bd2, 0x93a1a1}},
	{"Gruvbox", "gruvbox", "by Pavel Pertsev", {0x3c3836, 0x282828, 0x1d2021, 0xebdbb2, 0xfabd2f, 0xa89984}},
	{"Dracula", "dracula", "by Dracula Theme", {0x44475a, 0x282a36, 0x1d1e27, 0xf8f8f2, 0xbd93f9, 0xb9bdd3}},
	{"Everforest", "everforest", "by sainnhe", {0x3d484d, 0x2d353b, 0x232a2e, 0xd3c6aa, 0xa7c080, 0x9da9a0}},
	{"Custom 1", "custom_1", "Make your own", {0}},
	{"Custom 2", "custom_2", "Make your own", {0}},
};
static struct colors custom[NCUSTOM];
static bool custom_made[NCUSTOM];

static struct look {
	uint32_t panel, key, special, text, accent, glyph;
	uint32_t hot, on_accent, hover;	/* the key pointed at; text on the accent; buttons in the window */
	double faint;			/* how strong the small hints are */
} look, looks[2];			/* being drawn with; of the left and the right hand */

static double light(uint32_t c)
{
	double v[3];
	for (int i = 0; i < 3; i++) {
		double x = (c >> (16 - 8 * i) & 255) / 255.;
		v[i] = x <= .03928 ? x / 12.92 : pow((x + .055) / 1.055, 2.4);
	}
	return .2126 * v[0] + .7152 * v[1] + .0722 * v[2];
}
static double contrast(uint32_t a, uint32_t b) /* 1 to 21, as in the web's rules for readability */
{
	double x = light(a), y = light(b);
	return (fmax(x, y) + .05) / (fmin(x, y) + .05);
}
static uint32_t mix(uint32_t a, uint32_t b, double t)
{
	uint32_t r = 0;
	for (int s = 0; s <= 16; s += 8)
		r |= (uint32_t)lround((a >> s & 255) * (1 - t) + (b >> s & 255) * t) << s;
	return r;
}

/* ---------- KDE's colors ---------- */
enum { K_WINDOW, K_VIEW, K_TEXT, K_SELECTION, K_ACCENT, NKDE };
struct kde { uint32_t v[NKDE]; bool got[NKDE]; };

/* What an earlier file said counts. */
static void kde_file(const char *path, struct kde *k, char *scheme, size_t size)
{
	static const struct { const char *group, *key; } want[NKDE] = {
		{"Colors:Window", "BackgroundNormal"}, {"Colors:View", "BackgroundNormal"},
		{"Colors:Window", "ForegroundNormal"}, {"Colors:Selection", "BackgroundNormal"}, {"General", "AccentColor"}};
	char line[512], group[64] = "";
	FILE *f = fopen(path, "r");
	while (f && fgets(line, sizeof line, f)) {
		line[strcspn(line, "\r\n")] = 0;
		if (*line == '[') {
			/* "[a][b]" is another group than "[a]" */
			snprintf(group, sizeof group, "%.63s", line + 1);
			size_t n = strlen(group);
			if (n && group[n - 1] == ']')
				group[n - 1] = 0;
			continue;
		}
		char *val = strchr(line, '=');
		if (!val)
			continue;
		*val++ = 0;
		if (scheme && !*scheme && !strcmp(group, "General") && !strcmp(line, "ColorScheme") && !strchr(val, '/'))
			snprintf(scheme, size, "%s", val);
		for (int i = 0; i < NKDE; i++) {
			unsigned r, g, b;
			if (k->got[i] || strcmp(group, want[i].group) || strcmp(line, want[i].key))
				continue;
			if (sscanf(val, "%u,%u,%u", &r, &g, &b) != 3 && sscanf(val, "#%2x%2x%2x", &r, &g, &b) != 3)
				continue;
			k->v[i] = (r & 255) << 16 | (g & 255) << 8 | (b & 255);
			k->got[i] = true;
		}
	}
	if (f)
		fclose(f);
}

/* Each settings file in turn, and the color scheme it names. */
static void kde_dir(const char *dir, struct kde *k)
{
	char path[600], scheme[128] = "", dirs[1024];
	const char *home = getenv("HOME"), *data = getenv("XDG_DATA_HOME"), *more = getenv("XDG_DATA_DIRS");
	snprintf(path, sizeof path, "%s/kdeglobals", dir);
	kde_file(path, k, scheme, sizeof scheme);
	if (!*scheme)
		return;
	if (data && *data)
		snprintf(dirs, sizeof dirs, "%s:%s", data, more && *more ? more : "/usr/local/share:/usr/share");
	else
		snprintf(dirs, sizeof dirs, "%s/.local/share:%s", home ? home : "", more && *more ? more : "/usr/local/share:/usr/share");
	for (char *save, *d = strtok_r(dirs, ":", &save); d; d = strtok_r(NULL, ":", &save)) {
		snprintf(path, sizeof path, "%.400s/color-schemes/%s.colors", d, scheme);
		if (access(path, R_OK) == 0) {
			kde_file(path, k, NULL, 0);
			return;
		}
	}
}

static struct colors system_colors(void)
{
	struct kde k = {.v = {0x202326, 0x141618, 0xfcfcfc, 0x3daee9}}; /* Breeze Dark */
	char dir[512], dirs[1024];
	const char *home = getenv("HOME"), *x = getenv("XDG_CONFIG_HOME"), *more = getenv("XDG_CONFIG_DIRS");
	if (x && *x)
		snprintf(dir, sizeof dir, "%s", x);
	else
		snprintf(dir, sizeof dir, "%s/.config", home ? home : "");
	kde_dir(dir, &k);
	strncat(dir, "/kdedefaults", sizeof dir - strlen(dir) - 1); /* what the desktop's global theme sets */
	kde_dir(dir, &k);
	snprintf(dirs, sizeof dirs, "%s", more && *more ? more : "/etc/xdg");
	for (char *save, *d = strtok_r(dirs, ":", &save); d; d = strtok_r(NULL, ":", &save))
		kde_dir(d, &k);
	if (k.got[K_WINDOW] != k.got[K_TEXT] || contrast(k.v[K_WINDOW], k.v[K_TEXT]) < 4.5)
		k.v[K_TEXT] = light(k.v[K_WINDOW]) > .18 ? 0x101010 : 0xffffff;
	uint32_t key = k.v[K_WINDOW], text = k.v[K_TEXT];
	return (struct colors){mix(key, text, .13), key, k.got[K_VIEW] || !k.got[K_WINDOW] ? k.v[K_VIEW] : key, text,
			       k.v[k.got[K_ACCENT] ? K_ACCENT : K_SELECTION], mix(key, text, .65)};
}

static struct colors theme_colors(int i)
{
	return i == SYSTEM_LOOK ? system_colors() : i < CUSTOM_LOOK ? themes[i].c
	     : custom_made[i - CUSTOM_LOOK] ? custom[i - CUSTOM_LOOK] : themes[STEAM_LOOK].c;
}

/* A whole theme from the color of the keys and the highlight. */
static struct colors colors_from(uint32_t key, uint32_t accent)
{
	bool dark = contrast(0xffffff, key) > contrast(0x101010, key);
	uint32_t text = dark ? mix(0xffffff, key, .06) : mix(0x101010, key, .06);
	return (struct colors){mix(key, text, .13), key, dark ? mix(key, 0, .45) : mix(key, 0xffffff, .5), text, accent, mix(key, text, .7)};
}

/* As in the settings file: six colors, as 23262e,0e141b,... */
static bool colors_read(const char *s, struct colors *c)
{
	unsigned v[6];
	int end = 0;
	if (sscanf(s, " %6x,%6x,%6x,%6x,%6x,%6x%n", v, v + 1, v + 2, v + 3, v + 4, v + 5, &end) != 6 || s[end + strspn(s + end, " \t\r\n")])
		return false;
	*c = (struct colors){v[0], v[1], v[2], v[3], v[4], v[5]};
	return true;
}
static void colors_write(const struct colors *c, char *s, size_t size)
{
	snprintf(s, size, "%06x,%06x,%06x,%06x,%06x,%06x", c->panel, c->key, c->special, c->text, c->accent, c->glyph);
}

static struct look look_of(struct colors c)
{
	bool dark = light(c.key) < light(c.text);
	uint32_t ink = light(c.special) < light(c.text) ? c.special : c.text;
	struct look l = {.panel = c.panel, .key = c.key, .special = c.special, .text = c.text, .accent = c.accent, .glyph = c.glyph,
		.hot = dark ? 0xffffff : c.text, .on_accent = contrast(0xffffff, c.accent) >= 2.6 ? 0xffffff : ink,
		.hover = mix(c.key, c.text, .2), .faint = .45};
	while (l.faint < .8 && contrast(mix(c.key, c.text, l.faint), c.key) < 4.3)
		l.faint += .05;
	return l;
}
