/* The window: introduction, installing, settings with a preview, updating, removing. Part of
 * main.c, as the preview is drawn by the very code that draws the keyboard. The AppImage opens
 * it (packaging/appimage.sh, which does the work), and so do the keyboard and the app menu. */
#include "xdg-decoration-unstable-v1.h"
#include "xdg-shell.h"

enum { WIN_W = 960, WIN_H = 650, EDGE = 24, INNER = WIN_W - 2 * EDGE, ASIDE_Y = WIN_H - 58 };
/* How it ended, for appimage.sh. Anything else means that the window could not be shown. */
enum { END_CLOSED = 0, END_REPLACED = 12 /* a newer AppImage is in place: run that */, END_NO_WINDOW = 3 };
enum page { INTRO, WAYS, BUSY, TROUBLE, SETTINGS, READY, MANAGE, UPDATE, REMOVE, GONE, FETCHED, THEMES, EDITOR } page;
enum act { NONE, NEXT, BACK, CLOSE_IT, INSTALL, SAVE, KEEP, KDE_PAGE, LOOK, TO_REMOVE, TO_SETTINGS, TO_INTRO, TO_HOME,
	   UPDATE_IT, REMOVE_IT, TAB_THEMES, TAB_SETTINGS, HAND = 40 /* both, left, right */, CARD = 50,
	   EDIT = 64, SWATCH = 70, TWO_COLORS = 80, ALL_COLORS, BASE_BACK, BASE_ON, UNDO, COPY_COLOR, COPY_THEME, PASTE_IT,
	   SQUARE, HUE, PREVIEW, DONE_IT, CHOICE = 100 };

static struct wl_surface *win;
static struct xdg_wm_base *wm_base;
static struct zxdg_decoration_manager_v1 *decorations;
static struct wl_callback *win_cb;
static int win_w = WIN_W, win_h = WIN_H;
static double win_zoom, win_x, win_y, mx = -1, my = -1;
static struct widget { double x, y, w, h; int act; } widgets[64];
static int nwidgets, held;	/* the action pressed and not let go yet */
static int win_end = -1;
static bool finger;	/* on the window: what the mouse pointer does meanwhile is no matter */
static int finger_id;
static bool managing, had_config, selected = true;
static bool packaged;		/* installed by the system: it updates and removes it, not this window */
static bool choosing;		/* opened by the keyboard, only to choose */
static bool for_steam;		/* opened in place of the keyboard, which stays away because of Steam */
/* With the D-pad, a stick or the arrow keys, as an alternative to pointing. */
static bool steer;		/* the highlight is shown, from the first press until something is pointed at */
static bool adjusting;		/* it is on the color square or bar, and changes the color */
static int chosen, main_act;	/* where the highlight is; the button that leads on */
static enum page drawn;		/* whose buttons the widgets are */
static bool win_active;
static int step_dir;
static int64_t step_due;
static bool installing, installed;	/* the work is or was installing, and it is in place */
static enum page home = MANAGE;	/* where "Back" leads once installed */
static char have[32], offer[32];	/* the version installed, and the one to change to */
static bool updated;		/* just now */
static bool offer_here;		/* it is this file, so nothing to download */
static const char *doing = "", *news = "";
static int before[NSETTINGS];	/* the settings as they were */
static struct colors custom_before[NCUSTOM];
static bool made_before[NCUSTOM];
static char report[4096];
static int report_fd = -1;
static size_t report_len;
static pid_t worker;
static enum page after_work;

static const char *const explain[NSETTINGS] = {
	[REST] = "Gamepads: for this long after you let go of a stick, its trigger still types. Then it is Shift or Enter again.",
	[BOTTOM_ROW] = "Desktop: real Ctrl, Super and Alt keys, and Fn in place of Paste. Hold the globe for emoji or settings.",
	[WITH_STEAM] = "Which keyboard opens while Steam runs. In games started by Steam it is always Steam's.",
};

/* Text over several lines; returns the height. */
static double para(cairo_t *c, const char *s, double px, double x, double y, double w, double alpha)
{
	PangoLayout *pl = pango_cairo_create_layout(c);
	PangoFontDescription *d = pango_font_description_from_string(FONT);
	pango_font_description_set_absolute_size(d, px * PANGO_SCALE);
	pango_layout_set_font_description(pl, d);
	pango_font_description_free(d);
	pango_layout_set_width(pl, w * PANGO_SCALE);
	pango_layout_set_text(pl, s, -1);
	/* The distance between lines is ours: what fonts ask for differs up to twofold. */
	int n = pango_layout_get_line_count(pl);
	double step = round(px * 1.65);
	color(c, COL_TEXT, alpha);
	for (int i = 0; i < n; i++) {
		cairo_move_to(c, x, y + round(px * 1.1) + i * step);
		pango_cairo_show_layout_line(c, pango_layout_get_line_readonly(pl, i));
	}
	cairo_new_path(c);
	g_object_unref(pl);
	return n * step;
}

static bool widget(double x, double y, double w, double h, int act)
{
	if (nwidgets < (int)(sizeof widgets / sizeof *widgets))
		widgets[nwidgets++] = (struct widget){x, y, w, h, act};
	return mx >= x && mx < x + w && my >= y && my < y + h;
}

static void button_at(cairo_t *c, const char *s, double x, double y, double w, int act, bool main)
{
	bool hot = widget(x, y, w, 38, act);
	if (main)
		main_act = act;
	bool down = held == act && hot;
	color(c, down ? look.hot : main ? COL_ACCENT : hot ? look.hover : COL_KEY, 1);
	rounded(c, x, y, w, 38, 4);
	cairo_fill(c);
	color(c, down ? COL_KEY : main ? look.on_accent : COL_TEXT, 1);
	text(c, s, 15, main ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL, x, w, .5, y + 19);
}

/* One of a few choices side by side. */
static void segment(cairo_t *c, const char *s, double x, double y, double w, double h, int act, bool on)
{
	bool hot = widget(x, y, w, h, act);
	color(c, on ? COL_ACCENT : hot ? look.hover : COL_KEY, 1);
	cairo_rectangle(c, x, y, w, h);
	cairo_fill(c);
	color(c, on ? look.on_accent : COL_TEXT, 1);
	text(c, s, 14, on ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL, x, w, .5, y + h / 2);
}

static double preview_x, preview_y; /* the pointer, on the keyboard in the preview */
/* The bottom half of a desktop with the keyboard on it, drawn as the keyboard draws itself. */
static void preview(cairo_t *c, double y, double h)
{
	double s = INNER / (double)PANEL_MAX_W;
	cairo_save(c);
	rounded(c, EDGE, y, INNER, h, 6);
	cairo_clip(c);
	cairo_pattern_t *p = cairo_pattern_create_linear(0, y, 0, y + h);
	cairo_pattern_add_color_stop_rgb(p, 0, .23, .43, .65);
	cairo_pattern_add_color_stop_rgb(p, 1, .16, .29, .45);
	cairo_set_source(c, p);
	cairo_paint(c);
	cairo_pattern_destroy(p);
	cairo_translate(c, EDGE, y + h - panel_h() * s);
	cairo_scale(c, s * zoom(), s * zoom());
	panel_x = 0;
	panel_w = PANEL_MAX_W / zoom();
	preview_x = (mx - EDGE) / (s * zoom());
	preview_y = (my - (y + h - panel_h() * s)) / (s * zoom());
	layout();
	cairo_rectangle(c, 0, 0, panel_w, PANEL_H);
	cairo_clip(c);
	/* one cursor for each hand, to show their colors */
	static const int at[2] = {KEY_W, KEY_L};
	for (int i = 0; i < 2; i++)
		for (int n = 0; n < NKEYS; n++)
			if (keys[n].type == CHAR && keys[n].code == at[i])
				slots[S_LEFT + i] = (struct slot){.active = true, .hover = &keys[n],
					.x = keys[n].x + keys[n].width / 2, .y = keys[n].y + CAP_H / 2.};
	int was = shift;
	shift = page == THEMES || page == EDITOR ? 2 : 0; /* for a look at the accent, on both sides */
	draw(c);
	shift = was;
	cairo_restore(c);
}

static void card(cairo_t *c, double x, double y, double w, double h, const char *title, const char *s)
{
	color(c, COL_KEY, 1);
	rounded(c, x, y, w, h, 6);
	cairo_fill(c);
	color(c, COL_TEXT, 1);
	text(c, title, 17, PANGO_WEIGHT_BOLD, x + 16, w, 0, y + 26);
	para(c, s, 14, x + 16, y + 46, w - 32, .8);
}

static void heading(cairo_t *c, const char *s)
{
	color(c, COL_TEXT, 1);
	text(c, s, 26, PANGO_WEIGHT_BOLD, EDGE, INNER, 0, 36);
}

static bool older(const char *a, const char *b) /* version numbers */
{
	int x[3] = {0}, y[3] = {0};
	sscanf(a, "%d.%d.%d", x, x + 1, x + 2);
	sscanf(b, "%d.%d.%d", y, y + 1, y + 2);
	for (int i = 0; i < 3; i++)
		if (x[i] != y[i])
			return x[i] < y[i];
	return false;
}

/* The two pages of choices. The bumpers switch between them. */
static int win_deck = -1;	/* the Deck's own controls, while the window is in front */
static void tabs(cairo_t *c)
{
	static const struct { const char *s; enum page page; int act; } tab[] = {{"Theme", THEMES, TAB_THEMES}, {"Settings", SETTINGS, TAB_SETTINGS}};
	double right = WIN_W - EDGE;
	if (pads_count() || win_deck >= 0) {
		badge(c, button(N_R1), right - 23, 33, COL_GLYPH, COL_PANEL);
		right -= 31;
		badge(c, button(N_L1), right - 240 - 31, 33, COL_GLYPH, COL_PANEL);
	}
	for (int i = 0; i < 2; i++) {
		double x = right - 240 + i * 120;
		bool on = page == tab[i].page, hot = widget(x, 14, 120, 38, tab[i].act);
		color(c, COL_TEXT, on ? 1 : hot ? .9 : .6);
		text(c, tab[i].s, 16, on ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL, x, 120, .5, 32);
		color(c, on ? COL_ACCENT : look.hover, 1);
		cairo_rectangle(c, x, 49, 120, on ? 3 : 1);
		cairo_fill(c);
	}
}

/* A tiny keyboard in the colors of a theme. */
static void tiny(cairo_t *c, struct colors t, double x, double y, double w, double h)
{
	static const char *const rows[ROWS] = {"kkkkkkkkkkss", "skkkkkkkkkkk", "sskkhkkkkkss", "aakkkkkkkkaa", "sskkkkkkssss"};
	double kw = (w - 5) / 12, kh = (h - 5) / ROWS;
	color(c, t.panel, 1);
	rounded(c, x, y, w, h, 3);
	cairo_fill(c);
	for (int r = 0; r < ROWS; r++)
		for (int i = 0, n; rows[r][i]; i += n) {
			char k = rows[r][i];
			for (n = 1; (k != 'k' || (r == 4 && i > 1)) && rows[r][i + n] == k;)
				n++; /* wide keys */
			double kx = x + 3 + i * kw, ky = y + 3 + r * kh;
			color(c, k == 'k' ? t.key : k == 's' ? t.special : k == 'a' ? t.accent : light(t.key) < light(t.text) ? 0xffffff : t.text, 1);
			cairo_rectangle(c, kx, ky, n * kw - 1, kh - 1);
			cairo_fill(c);
			if (k == 'k' && n == 1) {
				color(c, t.text, .85);
				cairo_rectangle(c, kx + kw / 2 - 2, ky + kh / 2 - 1.5, 3, 2);
				cairo_fill(c);
			}
		}
}

static int hand; /* whose theme a card sets: 0 both, 1 left, 2 right */
static struct colors system_now; /* read once per visit, not with every frame */
/* The frame of a theme's card. */
static void theme_card(cairo_t *c, int i, double x, double y, double w, double h, int act)
{
	bool l = cfg.theme[0] == i, r = cfg.theme[1] == i, on = (l && hand != 2) || (r && hand != 1);
	color(c, widget(x, y, w, h, act) ? look.hover : COL_KEY, 1);
	rounded(c, x + 1, y + 1, w - 2, h - 2, 6);
	cairo_fill_preserve(c);
	color(c, on ? COL_ACCENT : look.hover, 1);
	cairo_set_line_width(c, on ? 2.5 : 1);
	cairo_stroke(c);
}

/* Which hand has it, if they differ. */
static void theme_hand(cairo_t *c, int i, double right, double cy)
{
	if (cfg.theme[0] == cfg.theme[1] || (cfg.theme[0] != i && cfg.theme[1] != i))
		return;
	color(c, COL_ACCENT, 1);
	text(c, cfg.theme[0] == i ? "Left" : "Right", 12, PANGO_WEIGHT_BOLD, right - 50, 50, 1, cy);
}

/* From the top: for which hand, and one's own; Steam's look and Thumbdeck's; the palettes of others. */
static void draw_themes(cairo_t *c)
{
	enum { ACROSS = 5, GAP = 8, TOP = 326, TOP_H = 54, H = 92 };
	static const struct { const char *s; int hand; } hands[] = {{"Left hand", 1}, {"Both hands", 0}, {"Right hand", 2}};
	double w = (INNER - (ACROSS - 1) * GAP) / (double)ACROSS;
	heading(c, "Make it yours");
	tabs(c);
	preview(c, 62, 256);
	color(c, COL_TEXT, .75);
	text(c, "Theme for", 14, PANGO_WEIGHT_NORMAL, EDGE, 90, 0, TOP + TOP_H / 2.);
	for (int i = 0; i < 3; i++)
		segment(c, hands[i].s, EDGE + 82 + i * 154, TOP + 8, 152, TOP_H - 16, HAND + hands[i].hand, hand == hands[i].hand);

	for (int i = 0; i < NCUSTOM; i++) {
		double x = EDGE + (ACROSS - NCUSTOM + i) * (w + GAP), y = TOP, tx = x + 84;
		bool made = custom_made[i], edit = made && widget(tx - 4, y + 27, 54, 24, EDIT + i);
		theme_card(c, CUSTOM_LOOK + i, x, y, w, TOP_H, made ? CARD + CUSTOM_LOOK + i : EDIT + i);
		if (made) {
			tiny(c, custom[i], x + 8, y + 8, 68, TOP_H - 16);
			color(c, edit ? COL_ACCENT : look.hover, 1);
			rounded(c, tx, y + 29, 46, 19, 4);
			cairo_fill(c);
			color(c, edit ? look.on_accent : COL_TEXT, 1);
			text(c, "Edit", 12, PANGO_WEIGHT_NORMAL, tx, 46, .5, y + 38.5);
			theme_hand(c, CUSTOM_LOOK + i, x + w - 10, y + 38.5);
		} else {
			color(c, COL_TEXT, .6);
			text(c, "+", 32, PANGO_WEIGHT_NORMAL, x + 8, 68, .5, y + TOP_H / 2.);
			color(c, COL_TEXT, .75);
			text(c, themes[CUSTOM_LOOK + i].about, 11.5, PANGO_WEIGHT_NORMAL, tx, w, 0, y + 37);
		}
		color(c, COL_TEXT, 1);
		text(c, themes[CUSTOM_LOOK + i].title, 14, PANGO_WEIGHT_BOLD, tx, w, 0, y + 18);
	}
	for (int i = 0; i < CUSTOM_LOOK; i++) {
		double x = EDGE + i % ACROSS * (w + GAP), y = TOP + TOP_H + GAP + i / ACROSS * (H + GAP);
		theme_card(c, i, x, y, w, H, CARD + i);
		tiny(c, i == SYSTEM_LOOK ? system_now : themes[i].c, x + 9, y + 8, w - 18, 43);
		color(c, COL_TEXT, 1);
		text(c, themes[i].title, 14, PANGO_WEIGHT_BOLD, x + 10, w - 20, 0, y + 63);
		theme_hand(c, i, x + w - 10, y + 63);
		color(c, COL_TEXT, .75);
		text(c, themes[i].about, 11.5, PANGO_WEIGHT_NORMAL, x + 10, w - 20, 0, y + 80);
	}
}

/* The buttons below both pages. */
static void choices_end(cairo_t *c, bool more)
{
	button_at(c, had_config ? "Keep my settings" : "Keep defaults", WIN_W - EDGE - 340, ASIDE_Y, 190, KEEP, false);
	button_at(c, more ? "Next" : for_steam && !stay_away() ? "Save and open" : "Save", WIN_W - EDGE - 140, ASIDE_Y, 140, more ? TAB_SETTINGS : SAVE, true);
}

static void draw_settings(cairo_t *c)
{
	static const enum setting order[] = {SIZE, VIBRATION, BOTTOM_ROW, REST, WITH_STEAM};
	heading(c, "Make it yours");
	tabs(c);
	preview(c, 62, 256); /* as on the other page */
	int steam = setting_now(WITH_STEAM);
	if (for_steam || steam) { /* what to expect next to Steam */
		static const char *const note[][2] = {
			{"Steam is running, so Thumbdeck stays closed",
			 "Press STEAM + X for Steam's own keyboard. Or choose below how to use Thumbdeck with Steam: it opens when you save."},
			{"While Steam runs: side by side",
			 "X or STEAM + X opens Steam's own keyboard. A tap on a text field, or the app menu, opens Thumbdeck, with all "
			 "its controls. Games started by Steam only get Steam's."},
			{"While Steam runs: Thumbdeck only",
			 "X, STEAM + X and a tap on a text field all open Thumbdeck, with all its controls. Games started by Steam keep "
			 "theirs: there STEAM + X opens Steam's keyboard."},
			{"A Steam game is running, so Thumbdeck stays closed",
			 "The game keeps its controls, and STEAM + X opens Steam's own keyboard. Thumbdeck is back after the game."},
		};
		int n = for_steam && steam_game ? 3 : steam;
		color(c, COL_PANEL, 1); /* over the top of the preview; the bottom row stays in view */
		cairo_rectangle(c, EDGE, 62, INNER, 98);
		cairo_fill(c);
		card(c, EDGE, 62, INNER, 94, note[n][0], note[n][1]);
		color(c, COL_ACCENT, 1);
		cairo_rectangle(c, EDGE, 68, 4, 82);
		cairo_fill(c);
		rounded(c, EDGE - 10, 518.5, INNER + 20, 63, 6); /* the row it is about */
		cairo_set_line_width(c, 2);
		cairo_stroke(c);
	}
	for (int r = 0; r < (int)(sizeof order / sizeof *order); r++) {
		enum setting s = order[r];
		double y = r < 2 ? 332 + r * 39 : 427 + (r - 2) * 56, x = EDGE + 250;
		int n = 0;
		while (settings[s].choice[n])
			n++;
		color(c, COL_TEXT, .7);
		if (explain[s]) /* the others speak for themselves */
			text(c, explain[s], 12.5, PANGO_WEIGHT_NORMAL, x, WIN_W - EDGE - x, 0, y - 9); /* nearer to its own row */
		color(c, COL_TEXT, 1);
		text(c, settings[s].title, 15, PANGO_WEIGHT_NORMAL, EDGE, 250, 0, y + 16);
		double w = (WIN_W - EDGE - x + 3) / n;
		for (int i = 0; i < n; i++) {
			bool on = setting_now(s) == i, hot = widget(x + i * w, y, w - 3, 33, CHOICE + s * 16 + i);
			color(c, on ? COL_ACCENT : hot ? look.hover : COL_KEY, 1);
			cairo_rectangle(c, x + i * w, y, w - 3, 33);
			cairo_fill(c);
			color(c, on ? look.on_accent : COL_TEXT, 1);
			text(c, settings[s].choice[i], 14, on ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL,
			     x + i * w, w - 3, .5, y + 16.5);
		}
	}
	choices_end(c, false);
}

#include "editor.c"

static struct widget *find_widget(int act)
{
	for (int i = 0; i < nwidgets; i++)
		if (widgets[i].act == act)
			return &widgets[i];
	return NULL;
}

/* Where the highlight is. On a page that lacks it: on what is chosen there, or the main button. */
static struct widget *highlighted(void)
{
	struct widget *w = find_widget(chosen);
	if (!w) {
		chosen = page == THEMES ? CARD + cfg.theme[hand == 2] : page == SETTINGS ? CHOICE + SIZE * 16 + setting_now(SIZE)
		       : page == EDITOR ? SWATCH + (int)part : main_act;
		w = find_widget(chosen);
	}
	if (!w && nwidgets)
		chosen = (w = &widgets[0])->act;
	return w;
}

static void draw_window(cairo_t *c)
{
	static const double right = WIN_W - EDGE;
	nwidgets = main_act = 0;
	switch (page) {
	case INTRO:
		heading(c, "Welcome to Thumbdeck Keyboard");
		para(c, "An on-screen keyboard you type on with both thumbs, on a Steam Deck or with a gamepad. It looks and types "
			"like the keyboard you know from Steam, and works without it.", 16, EDGE, 66, INNER, .85);
		preview(c, 130, 290);
		para(c, "Close Steam and press STEAM + X to open or close it. On an ordinary gamepad: the Xbox, PS or Home "
			"button + X (square).\nWhile Steam runs, STEAM + X opens Steam's own keyboard, and Thumbdeck steps aside.", 15, EDGE, 438, INNER, .85);
		para(c, packaged ? "Your system's package manager updates and removes it."
			: "It is installed into your home folder only. Open this file again to update or remove it.",
		     15, EDGE, 490, INNER, .85);
		button_at(c, managing ? "Back" : "Cancel", right - 290, ASIDE_Y, 140, managing ? TO_HOME : CLOSE_IT, false);
		button_at(c, "Next", right - 140, ASIDE_Y, 140, NEXT, true);
		break;
	case WAYS: {
		double w = (INNER - 32) / 3., h = 168;
		heading(c, "Ways to use it");
		color(c, COL_TEXT, .6);
		text(c, "TYPE WITH", 13, PANGO_WEIGHT_BOLD, EDGE, INNER, 0, 78);
		card(c, EDGE, 92, w, h, "Trackpads", "A cursor for each thumb. Click the pad, or pull L2 or R2, to type. "
		     "With your thumbs off the pads, L2 is Shift and R2 is Enter.");
		card(c, EDGE + w + 16, 92, w, h, "Touch", "Tap the keys, or click them with a mouse. Hold a letter and slide "
		     "to an accent, like \xc3\xa9 or \xc3\xb1.");
		card(c, EDGE + 2 * (w + 16), 92, w, h, "Gamepad", "Xbox, PlayStation and others: each stick moves a cursor, its "
		     "trigger types. Or use the D-pad and A.");
		color(c, COL_TEXT, .6);
		text(c, "OPEN IT BY", 13, PANGO_WEIGHT_BOLD, EDGE, INNER, 0, 290);
		w = (INNER - 16) / 2.;
		card(c, EDGE, 304, w, 112, "STEAM + X", "Works everywhere. The keyboard lies over your windows, at the bottom or at the top.");
		card(c, EDGE + w + 16, 304, w, 112, "Tapping a text field", "The window makes room, so you always see what you type.");
		color(c, COL_TEXT, .6);
		text(c, "GOOD TO KNOW", 13, PANGO_WEIGHT_BOLD, EDGE, INNER, 0, 446);
		para(c, cfg.desktop ? "Hold Tab for Esc. Fn shows the F keys and arrows.\n"
			"Hold the globe for emoji, or slide to the cogwheel for the settings.\n"
			"A tap on it switches between the languages you set up in KDE."
			: "Hold the smiley, globe or Paste key for Ctrl, Alt or Super, and Tab for Esc.\n"
			"Shift + Paste shows the F keys and arrows. Shift + globe opens the settings.\n"
			"The globe switches between the languages you set up in KDE.", 15, EDGE, 462, INNER, .85);
		button_at(c, "Back", right - 290, ASIDE_Y, 140, BACK, false);
		button_at(c, managing ? "Done" : "Install", right - 140, ASIDE_Y, 140, managing ? TO_HOME : INSTALL, true);
		break;
	}
	case BUSY:
		color(c, COL_TEXT, 1);
		text(c, doing, 22, PANGO_WEIGHT_NORMAL, 0, WIN_W, .5, WIN_H / 2.);
		break;
	case TROUBLE:
		heading(c, installed ? "Installed, but something is missing" : "That did not work");
		para(c, report, 13, EDGE, 66, INNER, .85);
		if (installed)
			para(c, "To copy text from here, run this file in Konsole with  --setup check  after its name.",
			     13, EDGE, ASIDE_Y + 1, 620, .7);
		button_at(c, installed ? "Next" : managing ? "Back" : "Close", right - 140, ASIDE_Y, 140,
			  managing ? TO_HOME : installed ? TO_SETTINGS : CLOSE_IT, true);
		break;
	case SETTINGS:
		draw_settings(c);
		break;
	case THEMES:
		draw_themes(c);
		choices_end(c, !managing); /* the first time, show that there is more */
		break;
	case EDITOR:
		draw_editor(c);
		break;
	case READY:
		heading(c, selected ? "Thumbdeck is ready" : "One last step");
		preview(c, 66, 290);
		para(c, selected ? "Close Steam and press STEAM + X, or tap a text field."
			: "KDE lets you pick one virtual keyboard. Pick Thumbdeck Keyboard there and click Apply.\n"
			  "Then close Steam and press STEAM + X, or tap a text field.", 17, EDGE, 378, INNER, .95);
		para(c, "You can change the theme and settings at any time with Shift + globe on the keyboard. Keep this file: open it "
			"again to update or remove Thumbdeck.", 15, EDGE, 460, INNER, .75);
		button_at(c, "Close", right - (selected ? 140 : 340), ASIDE_Y, 140, CLOSE_IT, selected);
		if (!selected)
			button_at(c, "Open KDE's page", right - 190, ASIDE_Y, 190, KDE_PAGE, true);
		break;
	case MANAGE:
		heading(c, "Thumbdeck Keyboard " VERSION);
		preview(c, 66, 290);
		if (packaged) {
			button_at(c, "Theme and settings", EDGE, 380, INNER / 2. - 8, TO_SETTINGS, !updated);
			button_at(c, "Introduction", EDGE + INNER / 2. + 8, 380, INNER / 2. - 8, TO_INTRO, updated);
		} else {
			button_at(c, "Check for updates", EDGE, 380, INNER / 2. - 8, LOOK, !updated);
			button_at(c, "Theme and settings", EDGE + INNER / 2. + 8, 380, INNER / 2. - 8, TO_SETTINGS, false);
			button_at(c, "Introduction", EDGE, 430, INNER / 2. - 8, TO_INTRO, updated);
			button_at(c, "Remove\xe2\x80\xa6", EDGE + INNER / 2. + 8, 430, INNER / 2. - 8, TO_REMOVE, false);
		}
		if (selected) {
			para(c, news, 16, EDGE, 490, INNER, .95);
		} else {
			para(c, "Thumbdeck is not picked as KDE's virtual keyboard yet. It stays off until you pick it there "
				"and click Apply.", 16, EDGE, 486, INNER, .95);
			button_at(c, "Open KDE's page", EDGE, 540, 190, KDE_PAGE, false);
		}
		button_at(c, "Close", right - 140, ASIDE_Y, 140, CLOSE_IT, false);
		break;
	case UPDATE: {
		bool back = older(offer, have);
		char s[300];
		snprintf(s, sizeof s, back ? "Go back to Thumbdeck %s?" : "Update to Thumbdeck %s", offer);
		heading(c, s);
		preview(c, 66, 290);
		snprintf(s, sizeof s, "You have version %s. Your settings stay as they are.\n%s", have,
			 back ? "This file is an older version than the one installed."
			 : offer_here ? "Afterwards you can look at the introduction and change the settings."
			 : "It is about 1 MB, from GitHub, and takes the place of this file.");
		para(c, s, 17, EDGE, 378, INNER, .95);
		if (home == UPDATE)
			button_at(c, "Remove\xe2\x80\xa6", EDGE, ASIDE_Y, 140, TO_REMOVE, false);
		button_at(c, "Not now", right - 290, ASIDE_Y, 140, home == UPDATE ? CLOSE_IT : TO_HOME, false);
		button_at(c, back ? "Go back" : "Update", right - 140, ASIDE_Y, 140, UPDATE_IT, true);
		break;
	}
	case REMOVE:
		heading(c, "Remove Thumbdeck?");
		para(c, "This deletes the keyboard and its settings from your home folder. If Thumbdeck is picked as KDE's "
			"virtual keyboard, that is set to \"None\".\nThis file stays. You can install from it again, or delete it.",
		     17, EDGE, 70, INNER, .95);
		button_at(c, "Cancel", right - 290, ASIDE_Y, 140, TO_HOME, false);
		button_at(c, "Remove", right - 140, ASIDE_Y, 140, REMOVE_IT, true);
		break;
	case GONE: {
		const char *more = strstr(report, "The permission");
		heading(c, "Thumbdeck is removed");
		para(c, "You can delete this file too.", 17, EDGE, 70, INNER, .95);
		if (more)
			para(c, more, 13, EDGE, 120, INNER, .85);
		button_at(c, "Close", right - 140, ASIDE_Y, 140, CLOSE_IT, true);
		break;
	}
	case FETCHED:
		break;
	}
	drawn = page;
	struct widget *at = steer ? highlighted() : NULL;
	if (at) {
		rounded(c, at->x - 2, at->y - 2, at->w + 4, at->h + 4, 6);
		color(c, 0, 1);
		cairo_set_line_width(c, 6);
		cairo_stroke_preserve(c);
		color(c, adjusting ? COL_ACCENT : 0xffffff, 1);
		cairo_set_line_width(c, 3);
		cairo_stroke(c);
	}
	const char *t = getenv("THUMBDECK_TEST_WINDOW"); /* where the buttons are */
	FILE *f = t ? fopen(t, "w") : NULL;
	if (f) {
		fprintf(f, "page %d %d\n", page, at ? at->act : 0);
		for (int i = 0; i < nwidgets; i++)
			fprintf(f, "%d %.0f %.0f\n", widgets[i].act, win_x + (widgets[i].x + widgets[i].w / 2) * win_zoom,
				win_y + (widgets[i].y + widgets[i].h / 2) * win_zoom);
		fclose(f);
	}
}

/* ---------- work, done by appimage.sh meanwhile ---------- */

static void work(const char *what, enum page then, const char *busy)
{
	int p[2];
	const char *script = getenv("THUMBDECK_SCRIPT");
	report_len = 0;
	*report = 0;
	after_work = then;
	doing = busy;
	installing = !strcmp(what, "--install-only");
	installed = false;
	news = "";
	page = BUSY;
	if (!script || pipe2(p, O_CLOEXEC) < 0) {
		page = TROUBLE;
		return;
	}
	worker = fork();
	if (worker == 0) {
		sigset_t none;
		sigemptyset(&none);
		sigprocmask(SIG_SETMASK, &none, NULL);
		dup2(p[1], 1);
		dup2(p[1], 2);
		execl(script, script, what, NULL);
		_exit(127);
	}
	close(p[1]);
	report_fd = p[0];
}

static void settings_begin(void);
static void work_done(void)
{
	int st = 0;
	close(report_fd);
	report_fd = -1;
	waitpid(worker, &st, 0);
	dirty = true;
	if (!WIFEXITED(st) || WEXITSTATUS(st)) {
		page = TROUBLE;
		return;
	}
	page = after_work;
	if (page == FETCHED)
		win_end = END_REPLACED;
	if (page == UPDATE) { /* the answer is the newest version, or nothing */
		report[strcspn(report, "\n")] = 0;
		snprintf(offer, sizeof offer, "%.31s", report);
		offer_here = false;
		if (!*offer) {
			page = home;
			news = "You have the newest version.";
		}
	}
	if (!installing)
		return;
	installed = true;
	home = MANAGE;
	updated = managing && *have && older(have, VERSION);
	if (managing && *have && strcmp(have, VERSION))
		news = older(VERSION, have) ? "You are back at this version. Your settings are kept."
		     : "Thumbdeck is updated. Your settings are kept.";
	snprintf(have, sizeof have, "%s", VERSION);
	selected = !strstr(report, "Last step:");
	/* Only what needs attention: from the first problem to the hints that follow. */
	char *bad = strstr(report, "PROBLEM:"), *end = bad ? strstr(bad, "\nLast step:") : NULL;
	if (bad && !end)
		end = strstr(bad, "\nThen close Steam");
	if (end)
		*end = 0;
	if (bad) {
		memmove(report, bad, strlen(bad) + 1);
		page = TROUBLE;
	} else if (page == SETTINGS) {
		settings_begin();
	}
}

static void settings_begin(void)
{
	load_config();
	for (int i = 0; i < NSETTINGS; i++)
		before[i] = setting_now(i);
	memcpy(custom_before, custom, sizeof custom);
	memcpy(made_before, custom_made, sizeof custom_made);
	system_now = system_colors();
	hand = cfg.theme[0] != cfg.theme[1];
	page = THEMES;
}

static void feel_vibration(void)
{
	int fd = cfg.haptics ? deck_open() : -1;
	if (fd < 0)
		return;
	deck_haptic(fd, false, 300 * cfg.haptics);
	deck_haptic(fd, true, 300 * cfg.haptics);
	close(fd);
}

/* The keyboard in the background reads the settings again. */
static void tell_keyboard(void)
{
	pid_t other = 0;
	int lock = single_instance(&other);
	if (lock >= 0)
		close(lock);
	else if (other > 0)
		kill(other, SIGHUP);
}

/* Is it picked in System Settings? setup.sh finds out the same way. */
static bool picked_in_kde(void)
{
	char path[512], line[512];
	const char *x = getenv("XDG_CONFIG_HOME"), *user = getenv("HOME"), *desktop = getenv("XDG_CURRENT_DESKTOP");
	if (!desktop || !strstr(desktop, "KDE"))
		return true;
	snprintf(path, sizeof path, "%s%s/kwinrc", x && *x ? x : user ? user : "", x && *x ? "" : "/.config");
	FILE *f = fopen(path, "r");
	bool wayland = false, yes = false;
	while (f && fgets(line, sizeof line, f)) {
		if (*line == '[')
			wayland = !strncmp(line, "[Wayland]", 9);
		else if (wayland && !strncmp(line, "InputMethod", 11))
			yes = strstr(line, "/thumbdeck-virtual-keyboard.desktop");
	}
	if (f)
		fclose(f);
	return yes;
}

static bool custom_changed(int i)
{
	return custom_made[i] && (!made_before[i] || memcmp(&custom[i], &custom_before[i], sizeof *custom));
}
static bool choices_changed(void)
{
	bool yes = false;
	for (int i = 0; i < NCUSTOM; i++)
		yes |= custom_changed(i);
	for (int i = 0; i < NSETTINGS; i++)
		yes |= setting_now(i) != before[i];
	return yes;
}
static void choices_done(void)
{
	page = managing ? MANAGE : READY;
	if (choosing)
		win_end = END_CLOSED;
}

static void act(int a)
{
	dirty = true;
	if (a >= CHOICE) {
		int s = (a - CHOICE) / 16;
		setting_set(s, (a - CHOICE) % 16);
		if (s == VIBRATION)
			feel_vibration();
		return;
	}
	if (a >= EDIT) {
		editor_act(a);
		return;
	}
	if (a >= CARD) {
		for (int i = 0; i < 2; i++)
			if (!hand || hand == i + 1)
				theme_use(i, a - CARD);
		return;
	}
	if (a >= HAND) {
		hand = a - HAND;
		return;
	}
	switch (a) {
	case NEXT: page = WAYS; break;
	case BACK: case TO_INTRO: page = INTRO; break;
	case CLOSE_IT: win_end = END_CLOSED; break;
	case INSTALL: work("--install-only", SETTINGS, "Installing\xe2\x80\xa6"); break;
	case TO_SETTINGS: settings_begin(); break;
	case TAB_THEMES: page = THEMES; break;
	case TAB_SETTINGS: page = SETTINGS; break;
	case TO_HOME: page = home; break;
	case KEEP:
		memcpy(custom, custom_before, sizeof custom);
		memcpy(custom_made, made_before, sizeof custom_made);
		for (int i = 0; i < NSETTINGS; i++)
			setting_set(i, before[i]);
		choices_done();
		break;
	case SAVE: {
		bool changed = choices_changed();
		for (int i = 0; i < NCUSTOM; i++)
			if (custom_changed(i)) {
				char line[64];
				colors_write(&custom[i], line, sizeof line);
				config_store(themes[CUSTOM_LOOK + i].name, line);
			}
		for (int i = 0; i < NSETTINGS; i++)
			if (setting_now(i) != before[i])
				config_store(settings[i].name, setting_value(i, setting_now(i)));
		choices_done();
		if (changed) {
			tell_keyboard();
			news = "Your settings are saved.";
		}
		break;
	}
	case KDE_PAGE:
		if (fork() == 0) {
			setsid();
			execlp("systemsettings", "systemsettings", "kcm_virtualkeyboard", NULL);
			_exit(127);
		}
		win_end = END_CLOSED;
		break;
	case LOOK: work("--look", UPDATE, "Looking for updates\xe2\x80\xa6"); break;
	case UPDATE_IT:
		if (offer_here)
			work("--install-only", MANAGE, "Installing\xe2\x80\xa6");
		else
			work("--fetch", FETCHED, "Downloading\xe2\x80\xa6");
		break;
	case TO_REMOVE: page = REMOVE; break;
	case REMOVE_IT: work("--remove", GONE, "Removing\xe2\x80\xa6"); break;
	}
}

/* ---------- D-pad, sticks and arrow keys ---------- */

static void win_step(int dir)
{
	int dx = dir == BI_RIGHT ? 1 : dir == BI_LEFT ? -1 : 0, dy = dir == BI_DOWN ? 1 : dir == BI_UP ? -1 : 0;
	dirty = true;
	if (!steer) { /* the first press only shows where it is */
		steer = true;
		mx = my = -1;
		return;
	}
	if (drawn != page)
		return;
	if (adjusting) {
		if (chosen == SQUARE) {
			sat = fmax(0, fmin(1, sat + dx * .02));
			val = fmax(0, fmin(1, val - dy * .02));
		} else {
			hue = fmax(0, fmin(.9999, hue + dy * .01));
		}
		picked();
		return;
	}
	struct widget *at = highlighted(), *to = NULL;
	double best = 1e9;
	for (int i = 0; at && i < nwidgets; i++) {
		struct widget *w = &widgets[i];
		double x = w->x + w->w / 2 - at->x - at->w / 2, y = w->y + w->h / 2 - at->y - at->h / 2;
		double ahead = dx ? x * dx : y * dy;
		double beside = dx ? fmax(w->y - at->y - at->h, at->y - w->y - w->h) : fmax(w->x - at->x - at->w, at->x - w->x - w->w);
		if (w->act == PREVIEW || ahead <= 2 || (dx && beside >= 0))
			continue;
		double far = ahead + 3 * fmax(0, beside) + .2 * fabs(dx ? y : x);
		if (far < best) {
			best = far;
			to = w;
		}
	}
	if (to)
		chosen = to->act;
}
static void win_dir(int dir)
{
	if (dir == step_dir)
		return;
	step_dir = dir;
	step_due = now_ms() + NAV_DELAY;
	if (dir)
		win_step(dir);
}
static void win_choose(void)
{
	dirty = true;
	if (!steer) {
		steer = true;
		mx = my = -1;
	} else if (drawn == page && highlighted()) {
		if (chosen == SQUARE || chosen == HUE)
			adjusting = !adjusting;
		else
			act(chosen);
	}
}
static void win_back(void)
{
	dirty = true;
	if (adjusting) {
		adjusting = false;
		return;
	}
	switch (page) {
	case BUSY: case FETCHED: break;
	case EDITOR: act(DONE_IT); break;
	case THEMES: case SETTINGS:
		if (choices_changed()) { /* do not lose them: to "Save" */
			steer = true;
			mx = my = -1;
			chosen = main_act;
		} else {
			act(KEEP);
		}
		break;
	case WAYS: act(BACK); break;
	case TROUBLE: act(main_act); break;
	case INTRO: case REMOVE: act(managing ? TO_HOME : CLOSE_IT); break;
	case UPDATE: act(home == UPDATE ? CLOSE_IT : TO_HOME); break;
	case READY: case MANAGE: case GONE: act(CLOSE_IT); break;
	}
}
static void win_bumpers(uint64_t pressed)
{
	enum page to = pressed & B(BI_L1) ? THEMES : pressed & B(BI_R1) ? SETTINGS : page;
	if (to == page || (page != THEMES && page != SETTINGS))
		return;
	page = to;
	dirty = true;
}
static uint64_t pads_before, deck_before;
/* The Deck sends its D-pad, A and B as keys, but not L1 and R1. */
static void win_deck_read(void)
{
	struct deck_state st;
	int r;
	while ((r = deck_read(win_deck, &st)) > 0) {
		win_bumpers(st.buttons & ~deck_before);
		deck_before = st.buttons;
	}
	if (r < 0) {
		close(win_deck);
		win_deck = -1;
		dirty = true;
	}
}
static void win_deck_update(bool want)
{
	const char *test = getenv("THUMBDECK_TEST_WINDOW_HID");
	if (want == (win_deck >= 0))
		return;
	dirty = true;
	deck_before = ~0ull; /* what is held already does not count */
	if (!want) {
		close(win_deck);
		win_deck = -1;
	} else if (test) {
		win_deck = open(test, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	} else if (!getenv("THUMBDECK_TEST_HID")) { /* that one is the keyboard's alone */
		win_deck = deck_open();
	}
}
static void win_pads(void)
{
	uint64_t pressed = pads.buttons & ~pads_before;
	int dir = 0;
	pads_before = pads.buttons;
	if (pad_kind != pads_kind)
		dirty = true;
	pad_kind = pads_kind; /* the button names in the preview */
	for (int b = BI_UP; b <= BI_DOWN; b++)
		if (pads.buttons & B(b))
			dir = b;
	if (!dir && fmax(fabs(pads.sx), fabs(pads.sy)) > .5)
		dir = fabs(pads.sx) > fabs(pads.sy) ? (pads.sx > 0 ? BI_RIGHT : BI_LEFT) : (pads.sy > 0 ? BI_UP : BI_DOWN);
	win_dir(dir);
	win_bumpers(pressed);
	if (pressed & B(BI_A))
		win_choose();
	else if (pressed & B(BI_B))
		win_back();
}
/* Gamepads count while the window is in front. The Deck's own controls, and all of them while
 * Steam runs, come as arrow keys, Enter and Esc. */
static void win_gamepads(bool anew)
{
	static bool steam;
	if (anew)
		steam = win_active && find_steam();
	if (anew)
		win_deck_update(win_active && !steam);
	if (pads_update(win_active && !steam ? PADS_SHARED : PADS_OFF)) {
		pads_before = pads.buttons; /* held since before */
		step_dir = 0;
		if (pads_count() && pad_kind != pads_kind) {
			pad_kind = pads_kind;
			dirty = true;
		}
	}
}
static void wk_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *f)
{ (void)d, (void)k, (void)s, (void)f; win_dir(0); }
static void wk_key(void *d, struct wl_keyboard *k, uint32_t s, uint32_t t, uint32_t code, uint32_t down)
{
	(void)d, (void)k, (void)s, (void)t;
	int dir = code == KEY_LEFT ? BI_LEFT : code == KEY_RIGHT ? BI_RIGHT : code == KEY_UP ? BI_UP : code == KEY_DOWN ? BI_DOWN : 0;
	if (dir && (down || dir == step_dir))
		win_dir(down ? dir : 0);
	else if (down && (code == KEY_ENTER || code == KEY_KPENTER || code == KEY_SPACE))
		win_choose();
	else if (down && code == KEY_ESC)
		win_back();
}
static const struct wl_keyboard_listener win_keys = {k_keymap, k_enter, wk_leave, wk_key, k_mods, k_repeat};

/* ---------- Wayland ---------- */

static void win_frame(void *d, struct wl_callback *cb, uint32_t t)
{
	(void)d, (void)t;
	wl_callback_destroy(cb);
	win_cb = NULL;
}
static const struct wl_callback_listener win_frame_listener = {win_frame};

static void win_draw(void)
{
	int s = viewport ? scale120 : 120, w = (win_w * s + 60) / 120, h = (win_h * s + 60) / 120;
	struct buffer *b = configured && !win_cb && dirty ? buffer_get(w, h) : NULL;
	if (!b)
		return;
	dirty = false;
	win_zoom = fmin((double)win_w / WIN_W, (double)win_h / WIN_H);
	win_zoom = fmin(win_zoom, 1);
	win_x = (win_w - WIN_W * win_zoom) / 2;
	win_y = (win_h - WIN_H * win_zoom) / 2;
	cairo_surface_t *cs = cairo_image_surface_create_for_data(b->map, CAIRO_FORMAT_ARGB32, w, h, w * 4);
	cairo_t *c = cairo_create(cs);
	cairo_scale(c, (double)w / win_w, (double)h / win_h);
	color(c, COL_PANEL, 1);
	cairo_paint(c);
	cairo_translate(c, win_x, win_y);
	cairo_scale(c, win_zoom, win_zoom);
	draw_window(c);
	cairo_destroy(c);
	cairo_surface_destroy(cs);
	if (viewport)
		wp_viewport_set_destination(viewport, win_w, win_h);
	wl_surface_attach(win, b->wl, 0, 0);
	wl_surface_damage_buffer(win, 0, 0, w, h);
	win_cb = wl_surface_frame(win);
	wl_callback_add_listener(win_cb, &win_frame_listener, NULL);
	b->busy = true;
	wl_surface_commit(win);
}

static void wm_ping(void *d, struct xdg_wm_base *b, uint32_t serial) { (void)d; xdg_wm_base_pong(b, serial); }
static const struct xdg_wm_base_listener wm_listener = {wm_ping};
static void xs_configure(void *d, struct xdg_surface *s, uint32_t serial)
{
	(void)d;
	xdg_surface_ack_configure(s, serial);
	configured = dirty = true;
}
static const struct xdg_surface_listener xs_listener = {xs_configure};
static void tl_configure(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *states)
{
	(void)d, (void)t;
	uint32_t *st;
	win_active = false;
	wl_array_for_each(st, states)
		win_active |= *st == XDG_TOPLEVEL_STATE_ACTIVATED;
	win_w = w > 0 ? w : WIN_W;
	win_h = h > 0 ? h : WIN_H;
}
static void tl_close(void *d, struct xdg_toplevel *t)
{
	(void)d, (void)t;
	if (report_fd < 0) /* not in the middle of installing */
		win_end = END_CLOSED;
}
static const struct xdg_toplevel_listener tl_listener = {.configure = tl_configure, .close = tl_close};

static int under(void)
{
	for (int i = 0; i < nwidgets; i++)
		if (mx >= widgets[i].x && mx < widgets[i].x + widgets[i].w && my >= widgets[i].y && my < widgets[i].y + widgets[i].h)
			return widgets[i].act;
	return NONE;
}
static void moved(wl_fixed_t x, wl_fixed_t y)
{
	mx = (wl_fixed_to_double(x) - win_x) / win_zoom;
	my = (wl_fixed_to_double(y) - win_y) / win_zoom;
	steer = adjusting = false;
	if (held == SQUARE || held == HUE)
		pick(held);
	dirty = true;
}
static void pressed(bool down)
{
	int a = under();
	if (down) {
		held = a;
		if (a == SQUARE || a == HUE)
			pick(a);
	} else if (a && a == held) {
		act(a);
	}
	if (!down)
		held = NONE;
	dirty = true;
}
static void wp_enter(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *f, wl_fixed_t x, wl_fixed_t y)
{
	(void)d, (void)f;
	if (cursor_mgr && !cursor_dev)
		cursor_dev = wp_cursor_shape_manager_v1_get_pointer(cursor_mgr, p);
	if (cursor_dev)
		wp_cursor_shape_device_v1_set_shape(cursor_dev, s, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
	if (!finger)
		moved(x, y);
}
static void wp_leave(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *f)
{
	(void)d, (void)p, (void)s, (void)f;
	if (finger)
		return;
	mx = my = -1;
	held = NONE;
	dirty = true;
}
static void wp_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y)
{ (void)d, (void)p, (void)t; if (!finger) moved(x, y); }
static void wp_button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st)
{ (void)d, (void)p, (void)s, (void)t; if (b == BTN_LEFT && !finger) pressed(st); }
static const struct wl_pointer_listener win_pointer = {
	.enter = wp_enter, .leave = wp_leave, .motion = wp_motion, .button = wp_button, .axis = p_axis};
static void wt_down(void *d, struct wl_touch *w, uint32_t s, uint32_t t, struct wl_surface *f, int32_t id, wl_fixed_t x, wl_fixed_t y)
{
	(void)d, (void)w, (void)s, (void)t, (void)f;
	if (finger)
		return;
	finger = true;
	finger_id = id;
	moved(x, y);
	pressed(true);
}
static void wt_up(void *d, struct wl_touch *w, uint32_t s, uint32_t t, int32_t id)
{
	(void)d, (void)w, (void)s, (void)t;
	if (!finger || id != finger_id)
		return;
	pressed(false);
	finger = false;
	mx = my = -1;
}
static void wt_motion(void *d, struct wl_touch *w, uint32_t t, int32_t id, wl_fixed_t x, wl_fixed_t y)
{ (void)d, (void)w, (void)t; if (finger && id == finger_id) moved(x, y); }
static void wt_frame(void *d, struct wl_touch *w) { (void)d, (void)w; }
static void wt_cancel(void *d, struct wl_touch *w) { (void)d, (void)w; finger = false; held = NONE; mx = my = -1; dirty = true; }
static const struct wl_touch_listener win_touch = {
	.down = wt_down, .up = wt_up, .motion = wt_motion, .frame = wt_frame, .cancel = wt_cancel};

static void ws_caps(void *d, struct wl_seat *s, uint32_t have)
{
	(void)d;
	if (have & WL_SEAT_CAPABILITY_POINTER && !wl_ptr)
		wl_pointer_add_listener(wl_ptr = wl_seat_get_pointer(s), &win_pointer, NULL);
	if (!(have & WL_SEAT_CAPABILITY_POINTER) && wl_ptr) { /* it may come back */
		if (cursor_dev)
			wp_cursor_shape_device_v1_destroy(cursor_dev);
		cursor_dev = NULL;
		wl_pointer_destroy(wl_ptr);
		wl_ptr = NULL;
	}
	if (!(have & WL_SEAT_CAPABILITY_TOUCH) && wl_tch) {
		wl_touch_destroy(wl_tch);
		wl_tch = NULL;
		finger = false;
	}
	if (have & WL_SEAT_CAPABILITY_TOUCH && !wl_tch)
		wl_touch_add_listener(wl_tch = wl_seat_get_touch(s), &win_touch, NULL);
	if (have & WL_SEAT_CAPABILITY_KEYBOARD && !wl_kbd) /* the labels of the user's language */
		wl_keyboard_add_listener(wl_kbd = wl_seat_get_keyboard(s), &win_keys, NULL);
}
static void ws_name(void *d, struct wl_seat *s, const char *n) { (void)d, (void)s, (void)n; }
static const struct wl_seat_listener win_seat = {ws_caps, ws_name};

static void win_global(void *d, struct wl_registry *r, uint32_t name, const char *i, uint32_t v)
{
	(void)d;
	if (!strcmp(i, "wl_compositor"))
		compositor = wl_registry_bind(r, name, &wl_compositor_interface, v < 4 ? v : 4);
	else if (!strcmp(i, "wl_shm"))
		shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
	else if (!strcmp(i, "wl_seat") && !seat)
		wl_seat_add_listener(seat = wl_registry_bind(r, name, &wl_seat_interface, v < 4 ? v : 4), &win_seat, NULL);
	else if (!strcmp(i, "xdg_wm_base"))
		xdg_wm_base_add_listener(wm_base = wl_registry_bind(r, name, &xdg_wm_base_interface, 1), &wm_listener, NULL);
	else if (!strcmp(i, "zxdg_decoration_manager_v1"))
		decorations = wl_registry_bind(r, name, &zxdg_decoration_manager_v1_interface, 1);
	else if (!strcmp(i, "wp_viewporter"))
		viewporter = wl_registry_bind(r, name, &wp_viewporter_interface, 1);
	else if (!strcmp(i, "wp_fractional_scale_manager_v1"))
		scale_mgr = wl_registry_bind(r, name, &wp_fractional_scale_manager_v1_interface, 1);
	else if (!strcmp(i, "wp_cursor_shape_manager_v1"))
		cursor_mgr = wl_registry_bind(r, name, &wp_cursor_shape_manager_v1_interface, 1);
}
static void win_global_gone(void *d, struct wl_registry *r, uint32_t name) { (void)d, (void)r, (void)name; }
static const struct wl_registry_listener win_registry = {win_global, win_global_gone};

/* mode: "" for a first install; "choose" from the keyboard; "steam" in its place while Steam runs;
 * "settings" when a package installed it; "manage" when installed; "update" when another version
 * is; "now" to go and install without asking, as that was done already. */
static int window_main(const char *mode, const char *version)
{
	prctl(PR_SET_NAME, "thumbdeck-setup"); /* setup.sh looks whether "thumbdeck" runs */
	snprintf(have, sizeof have, "%s", version);
	snprintf(offer, sizeof offer, "%s", VERSION);
	managing = *mode;
	offer_here = true;
	if (!strcmp(mode, "update"))
		home = UPDATE;
	page = managing ? home : INTRO;
	had_config = access(config_path(), F_OK) == 0;
	packaged = !strcmp(mode, "settings");
	if (packaged) {
		updated = !had_config; /* suggest the introduction */
		selected = picked_in_kde();
	}
	for_steam = !strcmp(mode, "steam");
	choosing = for_steam || !strcmp(mode, "choose");
	load_config();
	if (choosing)
		settings_begin();
	if (for_steam) {
		page = SETTINGS;
		chosen = CHOICE + WITH_STEAM * 16 + 1; /* where the highlight will start */
	}
	look = look_of(themes[STEAM_LOOK].c); /* of the window itself, always the same */
	add_steam_fonts();
	xkb = xkb_context_new(0);
	set_keymap(xkb_keymap_new_from_names(xkb, NULL, 0));
	display = wl_display_connect(NULL);
	if (!display || !keymap)
		return END_NO_WINDOW;
	wl_registry_add_listener(wl_display_get_registry(display), &win_registry, NULL);
	wl_display_roundtrip(display);
	wl_display_roundtrip(display);
	if (!compositor || !shm || !wm_base)
		return END_NO_WINDOW;
	int fd = deck_open(); /* show the button names of what is there */
	if (fd >= 0)
		close(fd);
	else
		pad_kind = KIND_XBOX;

	surface = win = wl_compositor_create_surface(compositor);
	surface_scaling();
	struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm_base, win);
	xdg_surface_add_listener(xs, &xs_listener, NULL);
	struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
	xdg_toplevel_add_listener(top, &tl_listener, NULL);
	xdg_toplevel_set_title(top, "Thumbdeck Keyboard");
	xdg_toplevel_set_app_id(top, "thumbdeck");
	xdg_toplevel_set_min_size(top, WIN_W, WIN_H);
	xdg_toplevel_set_max_size(top, WIN_W, WIN_H);
	if (decorations)
		zxdg_toplevel_decoration_v1_set_mode(zxdg_decoration_manager_v1_get_toplevel_decoration(decorations, top),
						     ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	wl_surface_commit(win);
	if (!strcmp(mode, "now"))
		act(UPDATE_IT);
	while (win_end < 0) {
		while (wl_display_prepare_read(display) != 0)
			wl_display_dispatch_pending(display);
		static bool was_active;
		win_gamepads(win_active != was_active);
		was_active = win_active;
		int64_t now = now_ms();
		if (step_dir && now >= step_due) {
			step_due = now + (adjusting ? 40 : NAV_REPEAT);
			win_step(step_dir);
		}
		win_draw();
		wl_display_flush(display);
		struct pollfd p[3 + PAD_FDS] = {{wl_display_get_fd(display), POLLIN, 0}, {report_fd, POLLIN, 0}};
		pads_poll(p + 2);
		p[2 + PAD_FDS] = (struct pollfd){win_deck, POLLIN, 0};
		if (poll(p, 3 + PAD_FDS, step_dir ? until(step_due, -1, now) : -1) < 0 && errno != EINTR)
			break;
		if (win_deck >= 0 && p[2 + PAD_FDS].revents)
			win_deck_read();
		for (int i = 0; i < PAD_FDS; i++)
			if (p[2 + i].revents) {
				pads_read(win_pads);
				break;
			}
		if (p[0].revents & POLLIN)
			wl_display_read_events(display);
		else
			wl_display_cancel_read(display);
		if (wl_display_dispatch_pending(display) < 0 || p[0].revents & (POLLHUP | POLLERR))
			break;
		if (report_fd >= 0 && p[1].revents) {
			char more[512];
			ssize_t n = read(report_fd, more, sizeof more);
			size_t room = sizeof report - 1 - report_len;
			if (n > 0) {
				memcpy(report + report_len, more, (size_t)n < room ? (size_t)n : room);
				report_len += (size_t)n < room ? (size_t)n : room;
				report[report_len] = 0;
			} else if (n == 0 || errno != EINTR) {
				work_done();
			}
		}
	}
	return win_end < 0 ? END_CLOSED : win_end;
}
