/* The editor for the two custom themes, a page of the AppImage's window. Part of window.c. */

enum { PICK_Y = 334, PICK_H = 232, SQUARE_W = 220, HUE_X = EDGE + SQUARE_W + 12, HUE_W = 30, RIGHT_X = 306, RIGHT_W = WIN_W - EDGE - RIGHT_X };
enum part { LINES, LETTER_KEYS, OTHER_KEYS, LETTERS, HIGHLIGHT, ICONS, NPARTS };
static const char *const part_name[NPARTS] = {"Lines", "Letter keys", "Other keys", "Letters", "Highlight", "Button hints"};

static int editing;			/* which of the custom themes */
static enum part part = LETTER_KEYS;	/* the color being changed */
static bool all_colors;			/* or only two, and the rest is worked out */
static double hue, sat, val;		/* kept apart, as grey and black have no hue */
static int base;			/* the theme it started from, -1 = one's own colors */
static struct colors opened;		/* as it was, for Undo */
static const char *note = "";

static uint32_t *part_of(struct colors *c, enum part p)
{
	return p == LINES ? &c->panel : p == LETTER_KEYS ? &c->key : p == OTHER_KEYS ? &c->special
	     : p == LETTERS ? &c->text : p == HIGHLIGHT ? &c->accent : &c->glyph;
}

static uint32_t from_hsv(double h, double s, double v)
{
	double c[3];
	for (int i = 0; i < 3; i++) {
		double k = fmod(5 - 2 * i + h * 6, 6); /* red, green, blue */
		c[i] = v - v * s * fmax(0, fmin(1, fmin(k, 4 - k)));
	}
	return (uint32_t)lround(c[0] * 255) << 16 | (uint32_t)lround(c[1] * 255) << 8 | (uint32_t)lround(c[2] * 255);
}

static void to_hsv(uint32_t rgb)
{
	double r = (rgb >> 16 & 255) / 255., g = (rgb >> 8 & 255) / 255., b = (rgb & 255) / 255.;
	double hi = fmax(r, fmax(g, b)), d = hi - fmin(r, fmin(g, b));
	val = hi;
	sat = hi > 0 ? d / hi : 0;
	if (d > 0)
		hue = fmod((hi == r ? (g - b) / d + 6 : hi == g ? (b - r) / d + 2 : (r - g) / d + 4) / 6, 1);
}

static void custom_use(void)
{
	for (int i = 0; i < 2; i++)
		if (cfg.theme[i] == CUSTOM_LOOK + editing)
			theme_use(i, cfg.theme[i]);
	to_hsv(*part_of(&custom[editing], part));
}

static void part_choose(enum part p)
{
	if (!all_colors && p != HIGHLIGHT)
		p = LETTER_KEYS;
	part = p;
	to_hsv(*part_of(&custom[editing], part));
}

static void part_set(uint32_t rgb)
{
	struct colors *c = &custom[editing];
	*part_of(c, part) = rgb;
	if (!all_colors && part == LETTER_KEYS)
		*c = colors_from(rgb, c->accent);
	note = "";
}

static void editor_open(int which)
{
	editing = which;
	base = -1;
	if (!custom_made[which]) { /* begin with what is there */
		int from = cfg.theme[hand == 2];
		custom[which] = theme_colors(from);
		custom_made[which] = true;
		if (from < CUSTOM_LOOK)
			base = from;
	}
	for (int i = 0; i < 2; i++)
		if (!hand || hand == i + 1)
			cfg.theme[i] = CUSTOM_LOOK + which;
	opened = custom[which];
	note = "";
	page = EDITOR;
	part_choose(LETTER_KEYS);
	custom_use();
}

/* ---------- KDE's clipboard ---------- */

static bool clipboard(const char *put, char *get, size_t size)
{
	sd_bus *b = NULL;
	sd_bus_message *m = NULL;
	const char *s = NULL;
	bool ok = false;
	if (sd_bus_open_user(&b) >= 0) {
		sd_bus_set_method_call_timeout(b, 1000000);
		ok = sd_bus_call_method(b, "org.kde.klipper", "/klipper", "org.kde.klipper.klipper",
					put ? "setClipboardContents" : "getClipboardContents", NULL, &m, put ? "s" : "", put) >= 0;
		if (ok && get && (ok = sd_bus_message_read(m, "s", &s) > 0))
			snprintf(get, size, "%s", s);
	}
	sd_bus_message_unref(m);
	sd_bus_flush_close_unref(b);
	return ok;
}

static void paste(void)
{
	char s[256], *at;
	struct colors c;
	unsigned rgb;
	int end = 0;
	if (!clipboard(NULL, s, sizeof s)) {
		note = "KDE's clipboard does not answer.";
		return;
	}
	at = s + strspn(s, " \t\r\n");
	if (strchr(at, '='))
		at = strchr(at, '=') + 1; /* a line of the settings file */
	if (colors_read(at, &c)) {
		custom[editing] = c;
		base = -1;
		note = "Pasted the whole theme.";
		return;
	}
	at += *at == '#';
	if (strspn(at, "0123456789abcdefABCDEF") == 6 && sscanf(at, "%6x%n", &rgb, &end) == 1 && !at[end + strspn(at + end, " \t\r\n")]) {
		part_set(rgb);
		note = "Pasted.";
	} else {
		note = "There is no color like #1a9fff in the clipboard.";
	}
}

/* ---------- what happens ---------- */

/* While the finger or the mouse is down on the square or the bar. */
static void pick(int a)
{
	double x = fmax(0, fmin(1, (mx - EDGE) / SQUARE_W)), y = fmax(0, fmin(1, (my - PICK_Y) / PICK_H));
	if (a == SQUARE) {
		sat = x;
		val = 1 - y;
	} else {
		hue = fmin(y, .9999);
	}
	double h = hue, s = sat, v = val;
	part_set(from_hsv(h, s, v));
	custom_use();
	hue = h, sat = s, val = v; /* black and grey would forget them */
}

static void editor_act(int a)
{
	struct colors *c = &custom[editing];
	char s[80];
	if (a >= SWATCH && a < SWATCH + NPARTS) {
		part_choose(a - SWATCH);
		return;
	}
	switch (a) {
	case EDIT: case EDIT + 1:
		editor_open(a - EDIT);
		return;
	case SQUARE: case HUE: /* done by pick() */
		return;
	case TWO_COLORS: case ALL_COLORS:
		all_colors = a == ALL_COLORS;
		part_choose(part);
		return;
	case BASE_BACK: case BASE_ON:
		base = base < 0 ? (a == BASE_ON ? 0 : CUSTOM_LOOK - 1) : (base + (a == BASE_ON ? 1 : CUSTOM_LOOK - 1)) % CUSTOM_LOOK;
		*c = theme_colors(base);
		note = "";
		break;
	case UNDO:
		*c = opened;
		base = -1;
		note = "";
		break;
	case COPY_COLOR: case COPY_THEME:
		if (a == COPY_COLOR)
			snprintf(s, sizeof s, "#%06x", *part_of(c, part));
		else
			colors_write(c, s, sizeof s);
		note = !clipboard(s, NULL, 0) ? "KDE's clipboard does not answer."
		     : a == COPY_COLOR ? "Copied this color." : "Copied the whole theme. Paste it into the other one, or send it to someone.";
		return;
	case PASTE_IT:
		paste();
		break;
	case PREVIEW: {
		struct key *k = key_at(preview_x, preview_y);
		if (!k)
			return;
		bool cap = preview_x >= k->x + 2 && preview_x < k->x + k->width - 1 && preview_y >= k->y + 1 && preview_y < k->y + 1 + CAP_H;
		part_choose(!cap ? LINES : k->type == CAPS ? HIGHLIGHT : k->type == CHAR || k->type == SPACE ? LETTER_KEYS : OTHER_KEYS);
		return;
	}
	case DONE_IT:
		page = THEMES;
		return;
	}
	custom_use();
}

/* ---------- drawing ---------- */

static void segment(cairo_t *c, const char *s, double x, double y, double w, double h, int act, bool on)
{
	bool hot = widget(x, y, w, h, act);
	color(c, on ? COL_ACCENT : hot ? look.hover : COL_KEY, 1);
	cairo_rectangle(c, x, y, w, h);
	cairo_fill(c);
	color(c, on ? look.on_accent : COL_TEXT, 1);
	text(c, s, 14, on ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL, x, w, .5, y + h / 2);
}

static void arrow(cairo_t *c, double x, double y, int act, bool right)
{
	bool hot = widget(x, y, 30, 30, act);
	color(c, hot ? look.hover : COL_KEY, 1);
	cairo_rectangle(c, x, y, 30, 30);
	cairo_fill(c);
	color(c, COL_TEXT, 1);
	icon_arrow(c, x + 15, y + 15, right ? 0 : M_PI, 6);
}

static void draw_picker(cairo_t *c)
{
	widget(EDGE, PICK_Y, SQUARE_W, PICK_H, SQUARE);
	color(c, from_hsv(hue, 1, 1), 1);
	cairo_rectangle(c, EDGE, PICK_Y, SQUARE_W, PICK_H);
	cairo_fill(c);
	for (int i = 0; i < 2; i++) { /* white from the left, black from the bottom */
		cairo_pattern_t *p = i ? cairo_pattern_create_linear(0, PICK_Y, 0, PICK_Y + PICK_H)
				       : cairo_pattern_create_linear(EDGE, 0, EDGE + SQUARE_W, 0);
		cairo_pattern_add_color_stop_rgba(p, 0, !i, !i, !i, !i);
		cairo_pattern_add_color_stop_rgba(p, 1, !i, !i, !i, i);
		cairo_set_source(c, p);
		cairo_rectangle(c, EDGE, PICK_Y, SQUARE_W, PICK_H);
		cairo_fill(c);
		cairo_pattern_destroy(p);
	}
	widget(HUE_X, PICK_Y, HUE_W, PICK_H, HUE);
	cairo_pattern_t *p = cairo_pattern_create_linear(0, PICK_Y, 0, PICK_Y + PICK_H);
	for (int i = 0; i <= 6; i++) {
		uint32_t k = from_hsv(i / 6. - (i == 6), 1, 1);
		cairo_pattern_add_color_stop_rgb(p, i / 6., (k >> 16) / 255., (k >> 8 & 255) / 255., (k & 255) / 255.);
	}
	cairo_set_source(c, p);
	cairo_rectangle(c, HUE_X, PICK_Y, HUE_W, PICK_H);
	cairo_fill(c);
	cairo_pattern_destroy(p);
	/* where it is now */
	for (int i = 0; i < 2; i++) {
		color(c, i ? 0xffffff : 0, 1);
		cairo_set_line_width(c, i ? 2 : 4);
		cairo_arc(c, EDGE + sat * SQUARE_W, PICK_Y + (1 - val) * PICK_H, 8, 0, 2 * M_PI);
		cairo_stroke(c);
		cairo_rectangle(c, HUE_X - 3, PICK_Y + hue * PICK_H - 3, HUE_W + 6, 6);
		cairo_stroke(c);
	}
}

static void draw_editor(cairo_t *c)
{
	struct colors *t = &custom[editing];
	heading(c, themes[CUSTOM_LOOK + editing].title);
	preview(c, 62, 256);
	widget(EDGE, 62, INNER, 256, PREVIEW);
	draw_picker(c);

	segment(c, "Two colors", RIGHT_X, PICK_Y, 110, 30, TWO_COLORS, !all_colors);
	segment(c, "All colors", RIGHT_X + 112, PICK_Y, 110, 30, ALL_COLORS, all_colors);
	color(c, COL_TEXT, .75);
	text(c, "Start from", 14, PANGO_WEIGHT_NORMAL, RIGHT_X + 250, 150, 1, PICK_Y + 15);
	arrow(c, RIGHT_X + 414, PICK_Y, BASE_BACK, false);
	color(c, COL_TEXT, 1);
	text(c, base < 0 ? "my colors" : themes[base].title, 14, PANGO_WEIGHT_BOLD, RIGHT_X + 444, RIGHT_W - 474, .5, PICK_Y + 15);
	arrow(c, RIGHT_X + RIGHT_W - 30, PICK_Y, BASE_ON, true);

	double w = (RIGHT_W - 20) / 3.;
	for (int i = 0, n = 0; i < NPARTS; i++) {
		if (!all_colors && i != LETTER_KEYS && i != HIGHLIGHT)
			continue;
		double x = RIGHT_X + n % 3 * (w + 10), y = PICK_Y + 44 + n / 3 * 56;
		n++;
		bool on = part == (enum part)i, hot = widget(x, y, w, 48, SWATCH + i);
		uint32_t rgb = *part_of(t, i);
		char hex[16];
		snprintf(hex, sizeof hex, "#%06x", rgb);
		color(c, hot ? look.hover : COL_KEY, 1);
		rounded(c, x + 1, y + 1, w - 2, 46, 5);
		cairo_fill_preserve(c);
		color(c, on ? COL_ACCENT : look.hover, 1);
		cairo_set_line_width(c, on ? 2.5 : 1);
		cairo_stroke(c);
		rounded(c, x + 8, y + 8, 32, 32, 4);
		color(c, rgb, 1);
		cairo_fill_preserve(c);
		color(c, COL_TEXT, .5);
		cairo_set_line_width(c, 1);
		cairo_stroke(c);
		color(c, COL_TEXT, 1);
		text(c, all_colors || i == HIGHLIGHT ? part_name[i] : "Keys", 14, on ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL, x + 50, w - 56, 0, y + 16);
		color(c, COL_TEXT, .75);
		text(c, hex, 13, PANGO_WEIGHT_NORMAL, x + 50, w - 56, 0, y + 34);
	}
	static const struct { const char *s; int act; } more[] = {
		{"Copy color", COPY_COLOR}, {"Copy theme", COPY_THEME}, {"Paste", PASTE_IT}, {"Undo changes", UNDO}};
	w = (RIGHT_W - 30) / 4.;
	for (int i = 0; i < 4; i++)
		button_at(c, more[i].s, RIGHT_X + i * (w + 10), PICK_Y + 160, w, more[i].act, false);
	bool hard = contrast(t->text, t->key) < 4.5 || contrast(t->text, t->special) < 4.5;
	bool weak = contrast(t->accent, t->special) < 1.6;
	para(c, *note ? note : hard ? "The letters are hard to read on these keys." : weak ? "The highlight hardly stands out from the keys."
	     : all_colors ? "" : "The other colors are made to fit these two. \"All colors\" lets you choose each.",
	     14, RIGHT_X, PICK_Y + 212, RIGHT_W, hard || weak || *note ? 1 : .7);
	para(c, "Click a key in the preview to choose its color.", 13, EDGE, ASIDE_Y + 10, 500, .7);
	button_at(c, "Done", WIN_W - EDGE - 140, ASIDE_Y, 140, DONE_IT, true);
}
