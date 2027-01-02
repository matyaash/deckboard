/* Thumbdeck: an on-screen keyboard for KDE, typed on with the Steam Deck's trackpads or a
 * gamepad's sticks. It needs no Steam, and can take the place of Steam's keyboard. */
#define _GNU_SOURCE
#include "accents.h"
#include "deck.h"
#include "pad.h"
#include "typer.h"
#include <cairo.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fontconfig/fontconfig.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <pango/pangocairo.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <systemd/sd-bus.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#include "cursor-shape-v1.h"
#include "fractional-scale-v1.h"
#include "input-method-unstable-v1.h"
#include "pointer-warp-v1.h"
#include "viewporter.h"
#include "wlr-layer-shell-unstable-v1.h"
#include "xdg-output-unstable-v1.h"
#include "themes.h"

/* ---------- look (logical pixels) ---------- */
enum { PANEL_MAX_W = 1280, CAP_H = 44, ROW_H = 47, ROWS = 5, PANEL_H = ROWS * ROW_H + 4,
       EXT_W = 48, CURSOR = 30 };
/* of the theme in use */
#define COL_PANEL look.panel
#define COL_KEY look.key
#define COL_SPECIAL look.special
#define COL_TEXT look.text
#define COL_ACCENT look.accent
#define COL_GLYPH look.glyph
#define FONT "Motiva Sans, Noto Sans, sans-serif"

/* ---------- timing (ms) ---------- */
enum { QUIT_TIME = 1000, LONG_PRESS = 450, KEY_REPEAT = 200, NAV_DELAY = 400, NAV_REPEAT = 120, FLASH = 300,
       FIELD_CHANGE = 150, OVERVIEW_LOOK = 200, OVERVIEW_AFTER = 500, ACTIVITY = 2000, SAME_PRESS = 600 };

/* ---------- config ---------- */
/* Which keyboard while Steam runs: only Steam's; X and STEAM + X open Steam's, KDE opens ours; or
 * only ours. (2 was for touch only, up to 0.19.0.) */
enum { STEAM_ONLY, SIDE_BY_SIDE, OURS_ONLY = 3 };
static struct {
	double pad_scale;
	int haptics, trigger_click, chord, grips, top, cover_panel, with_steam, sticks;
	int rest;		/* ms a stick let go stays on the middle key */
	int standard;		/* as large as Steam's, else compact */
	int desktop;		/* the bottom row: with Ctrl, Super and Alt, else as in Steam */
	int theme[2];		/* of what the left and the right hand reach, in themes[] */
} cfg = {1.0, 2, 1, 1, 1, 0, 0, STEAM_ONLY, 1, 2000, 0, 0, {STEAM_LOOK, STEAM_LOOK}};

/* ---------- keys ---------- */
enum type { CHAR, TAB, CAPS, SHIFT_L, SHIFT_R, BACKSPACE, ENTER, SPACE, ALTGR,
	    EMOJI, MODIFIER, GLOBE, ARROW_LEFT, ARROW_RIGHT, PASTE, CLOSE };
struct key {
	enum type type;
	int code;
	double w;		/* percent of the row; 0 = share what is left */
	double x, y, width;	/* computed */
	int row, col;
	int64_t flash;
};
#define C(c) {CHAR, c}
static struct key keys[] = {
	{CHAR, KEY_GRAVE, 3.3}, C(KEY_1), C(KEY_2), C(KEY_3), C(KEY_4), C(KEY_5), C(KEY_6),
	C(KEY_7), C(KEY_8), C(KEY_9), C(KEY_0), C(KEY_MINUS), C(KEY_EQUAL),
	{BACKSPACE, KEY_BACKSPACE, 11.7},
	{TAB, KEY_TAB, 7}, C(KEY_Q), C(KEY_W), C(KEY_E), C(KEY_R), C(KEY_T), C(KEY_Y), C(KEY_U),
	C(KEY_I), C(KEY_O), C(KEY_P), C(KEY_LEFTBRACE), C(KEY_RIGHTBRACE), C(KEY_BACKSLASH),
	{CAPS, 0, 9.4}, C(KEY_A), C(KEY_S), C(KEY_D), C(KEY_F), C(KEY_G), C(KEY_H), C(KEY_J),
	C(KEY_K), C(KEY_L), C(KEY_SEMICOLON), C(KEY_APOSTROPHE), {ENTER, KEY_ENTER, 11.7},
	{SHIFT_L, 0, 14}, C(KEY_102ND), C(KEY_Z), C(KEY_X), C(KEY_C), C(KEY_V), C(KEY_B), C(KEY_N), C(KEY_M),
	C(KEY_COMMA), C(KEY_DOT), C(KEY_SLASH), C(KEY_RO), {SHIFT_R, 0, 14},
	{EMOJI, 0, 8.2}, {MODIFIER, KEY_LEFTCTRL, 8}, {MODIFIER, KEY_LEFTMETA, 9.4}, {MODIFIER, KEY_LEFTALT, 7.4},
	{GLOBE, 0, 8.2}, {SPACE, KEY_SPACE}, {ALTGR, 0, 8.2}, {ARROW_LEFT, KEY_LEFT, 8.2}, {ARROW_RIGHT, KEY_RIGHT, 8.2},
	{PASTE, 0, 8.2}, {CLOSE, 0, 8.2},
};
enum { NKEYS = sizeof keys / sizeof *keys };
static const int row_start[ROWS + 1] = {0, 14, 28, 41, 55, NKEYS};

/* What can be chosen in the window, see window.c: Shift + globe. */
enum setting { THEME_LEFT, THEME_RIGHT, REST, VIBRATION, WITH_STEAM, SIZE, BOTTOM_ROW, NSETTINGS };
static const struct {
	const char *title, *name;		/* name: in the settings file */
	const char *choice[5], *value[5]; /* the themes have their own list */
} settings[NSETTINGS] = {
	{"Left hand", "theme_left", {0}, {0}},
	{"Right hand", "theme_right", {0}, {0}},
	{"Stick cursor stays for", "stick_rest", {"Off", "0.5 s", "1 s", "2 s"}, {"0", "0.5", "1", "2"}},
	{"Vibration", "haptics", {"Off", "Light", "Normal", "Strong"}, {"0", "1", "2", "3"}},
	{"Use with Steam (experimental)", "with_steam", {"Steam only", "Side by side", "Thumbdeck only"}, {"0", "1", "3"}},
	{"Size", "size", {"Compact", "Standard"}, {"compact", "standard"}},
	{"Bottom row", "bottom_row", {"Like Steam", "Desktop"}, {"steam", "desktop"}},
};
static bool have_altgr;		/* the ALTGR key is only shown for layouts that use it */
static bool have_102nd, have_ro; /* the extra keys of European and Brazilian/Japanese keyboards */

/* Toggle states: bit 0 one-shot, bit 1 locked, bit 2 held by a finger. */
static int shift, caps, altgr;
static bool shift_used;
/* Ctrl, Alt and Super, which Steam's keyboard lacks: the same states, and the Deck's back buttons. */
enum { CTRL, ALT, SUPER, NMODS };
static const int mod_code[NMODS] = {KEY_LEFTCTRL, KEY_LEFTALT, KEY_LEFTMETA};
static const char *const mod_name[NMODS] = {"Ctrl", "Alt", "Super"};
static int mods[NMODS];
static bool mod_grip[NMODS], mod_pulse[NMODS], mod_sent[NMODS], esc_grip;
static bool mod_used[NMODS];	/* while it was held, so letting go ends it */
static bool fn;			/* the layer with the keys Steam's keyboard lacks */

/* ---------- input sources ---------- */
enum { S_PAD, S_LEFT, S_RIGHT, S_POINTER, S_TOUCH, NSLOTS = S_TOUCH + 10 };
enum { MAX_VAR = 12 };
/* How a character is typed: a key of the layout, an accent key first, or as text. */
struct variant { char text[16]; bool shift, altgr, as_text; xkb_keysym_t dead; };
struct slot {
	bool active;		/* finger/cursor present */
	double x, y;		/* panel coordinates */
	struct key *hover;
	struct key *down;	/* pressed and not yet typed, or repeating */
	bool toggle_held;	/* finger resting on Shift/AltGr */
	bool typed;		/* typed when pressed, so not again on release */
	int mod;		/* 1 + the modifier this long press switched on */
	int64_t due;		/* long press or repeat deadline, 0 = none */
	int nvar, sel;		/* open accent popup */
	double ext_x, ext_y, ext_w;	/* ext_w: of one choice */
	struct variant var[MAX_VAR];
	int touch_id;
};
static struct slot slots[NSLOTS];
static struct key *focus = &keys[33]; /* 'g', as in Steam */
/* The highlight of the D-pad and A is on from their first press until something else is used. */
static bool by_dpad;

/* ---------- state ---------- */
static bool visible, steam_running, steam_keyboard, dirty, running = true;
static int hid = -1, typer = -1;
static struct deck_state deck, prev_deck;	/* the Deck's controls and gamepads together */
static struct deck_state built_in;		/* the Deck's alone */
static enum pad_kind pad_kind;	/* whose button names to show */
static bool pads_taken;
static uint64_t ignore_buttons;	/* held since before the keyboard opened */
static bool grabbed, releasing;
static int64_t shown_at, grab_time, release_time, x_due, nav_due;
static int nav_dir;
static bool test_mode;

static struct wl_display *display;
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct wl_keyboard *wl_kbd;
static struct wl_pointer *wl_ptr;
static struct wl_touch *wl_tch;
static struct zwlr_layer_shell_v1 *layer_shell;
static struct wp_viewporter *viewporter;
static struct wp_fractional_scale_manager_v1 *scale_mgr;
static struct wl_surface *surface;
static struct zwlr_layer_surface_v1 *layer;
static struct wp_viewport *viewport;
static struct wp_fractional_scale_v1 *frac;
static struct wl_callback *frame_cb;
static int surf_w, scale120 = 120;
static double panel_x, panel_w;
/* Everything inside the panel is measured in units. Steam's keyboard has the same height in
 * units as ours, but on the Deck it is drawn one and a half times as large. */
static double zoom(void) { return cfg.standard ? 1.5 : 1; }
static int panel_h(void) { return ceil(PANEL_H * zoom()); }
static bool configured;
static struct wp_cursor_shape_manager_v1 *cursor_mgr;
static struct wp_cursor_shape_device_v1 *cursor_dev;
static uint32_t ptr_serial;
static bool ptr_moved;		/* a real mouse moved over the keyboard */
static double ptr_x, ptr_y;

/* When picked under System Settings > Virtual Keyboard, KWin starts us itself and
 * offers the input method protocol. It then tells us about text fields and decides
 * whether the keyboard appears (it does for a finger, not for a mouse). */
static struct zwp_input_method_v1 *im;
static struct zwp_input_panel_v1 *im_panel;
static struct zwp_input_method_context_v1 *im_ctx;	/* the text field in use */
static uint32_t im_serial;
/* Set while opened by a text field. KWin places this surface at the bottom and moves
 * windows out of its way. The keyboard is normally drawn on it; when the keyboard is
 * moved to the top it is parked: kept, but empty, so moving back down is the same mode. */
static struct zwp_input_panel_surface_v1 *panel;
static struct wl_surface *panel_surface;
static struct wl_callback *panel_cb;
static int64_t field_gone;	/* deadline for a next text field to take over */
static sd_bus *bus;
static uintptr_t panel_no;	/* tells answers about an earlier panel apart */
static struct zxdg_output_manager_v1 *output_mgr;
static struct output { uint32_t name; struct wl_output *wl; struct zxdg_output_v1 *xdg; int w; } outputs[8];

struct buffer { struct wl_buffer *wl; void *map; size_t size; int w, h; bool busy; };
static struct buffer buffers[3];

static struct xkb_context *xkb;
static struct xkb_keymap *keymap;
static struct xkb_state *xstate;
static int group, kde_group;
static char layout_names[8][48];	/* from KDE, in the user's language */

static void hide(void);
static void move_panel(void);
static void pointer_away(void);
static void show(void);

static int64_t now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000ll + t.tv_nsec / 1000000;
}

/* ================= keymap: what each key produces ================= */

static bool key_label(int code, bool sh, bool cp, bool ag, char *out, size_t n)
{
	static const struct { xkb_keysym_t sym; const char *text; } dead[] = {
		{XKB_KEY_dead_grave, "`"}, {XKB_KEY_dead_acute, "´"}, {XKB_KEY_dead_circumflex, "^"},
		{XKB_KEY_dead_tilde, "~"}, {XKB_KEY_dead_macron, "¯"}, {XKB_KEY_dead_breve, "˘"},
		{XKB_KEY_dead_abovedot, "˙"}, {XKB_KEY_dead_diaeresis, "¨"},
		{XKB_KEY_dead_abovering, "°"}, {XKB_KEY_dead_doubleacute, "˝"},
		{XKB_KEY_dead_caron, "ˇ"}, {XKB_KEY_dead_cedilla, "¸"}, {XKB_KEY_dead_ogonek, "˛"},
	};
	*out = 0;
	xkb_mod_mask_t m = 0;
	xkb_mod_index_t i;
	if (sh && (i = xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_SHIFT)) != XKB_MOD_INVALID)
		m |= 1u << i;
	if (cp && (i = xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_CAPS)) != XKB_MOD_INVALID)
		m |= 1u << i;
	if (ag && (i = xkb_keymap_mod_get_index(keymap, "Mod5")) != XKB_MOD_INVALID)
		m |= 1u << i;
	xkb_state_update_mask(xstate, m, 0, 0, 0, 0, group);
	xkb_keysym_t s = xkb_state_key_get_one_sym(xstate, code + 8);
	for (size_t k = 0; k < sizeof dead / sizeof *dead; k++)
		if (dead[k].sym == s) {
			snprintf(out, n, "%s", dead[k].text);
			return true;
		}
	xkb_keysym_to_utf8(s, out, n);
	if ((unsigned char)*out <= ' ' || *out == 127)
		*out = 0;
	return *out;
}

static bool is_letter(int code)
{
	char a[16], b[16];
	/* Caps Lock changes it the same way Shift does. */
	key_label(code, true, false, false, a, sizeof a);
	key_label(code, false, true, false, b, sizeof b);
	return !strcmp(a, b);
}

/* The key that produces a symbol in the current layout. */
static int find_sym(xkb_keysym_t want, bool *sh, bool *ag)
{
	char t[16];
	for (int m = 0; m < 4; m++)
		for (int i = 0; i < NKEYS; i++) {
			if (keys[i].type != CHAR)
				continue;
			key_label(keys[i].code, m & 1, false, m >> 1, t, sizeof t);
			if (xkb_state_key_get_one_sym(xstate, keys[i].code + 8) == want) {
				*sh = m & 1;
				*ag = m >> 1;
				return keys[i].code;
			}
		}
	return 0;
}

static int variants(const struct key *k, struct variant *v)
{
	bool sh = shift, ag = altgr;
	int n = 0;
	for (int i = 0; i < 4; i++) {
		struct variant c = {.shift = sh ^ (i & 1), .altgr = ag ^ (i >> 1)};
		if (!key_label(k->code, c.shift, caps, c.altgr, c.text, sizeof c.text))
			continue;
		bool dup = false;
		for (int j = 0; j < n; j++)
			dup |= !strcmp(v[j].text, c.text);
		if (!dup)
			v[n++] = c;
	}
	/* Then what the layout does not have on this key. */
	struct accent a[MAX_VAR];
	char base[16];
	key_label(k->code, sh, caps, ag, base, sizeof base);
	int na = n ? accents(xkb, base, a, MAX_VAR) : 0;
	for (int i = 0; i < na && n < MAX_VAR; i++) {
		struct variant c = {.shift = sh, .altgr = ag, .dead = a[i].dead};
		bool dup = false, x, y;
		for (int j = 0; j < n; j++)
			dup |= !strcmp(v[j].text, a[i].text);
		if (im_ctx)
			c.as_text = true; /* KDE can put any text into this field */
		else if (!c.dead || !find_sym(c.dead, &x, &y))
			continue;
		strcpy(c.text, a[i].text);
		if (!dup)
			v[n++] = c;
	}
	return n;
}

/* Does this key type something that otherwise needs AltGr or is missing? */
static bool key_needed(int code)
{
	for (int m = 0; m < 2; m++) {
		char want[16], t[16];
		bool found = !key_label(code, m, false, false, want, sizeof want);
		for (int i = 0; i < NKEYS && !found; i++)
			for (int n = 0; n < 2 && !found && keys[i].type == CHAR; n++)
				found = keys[i].code != KEY_102ND && keys[i].code != KEY_RO &&
					key_label(keys[i].code, n, false, false, t, sizeof t) && !strcmp(t, want);
		if (!found)
			return true;
	}
	return false;
}

static void keymap_changed(void)
{
	have_102nd = key_needed(KEY_102ND);
	have_ro = key_needed(KEY_RO);
	have_altgr = false;
	for (int i = 0; i < NKEYS; i++) {
		char t[16], u[16];
		if (keys[i].type != CHAR)
			continue;
		key_label(keys[i].code, false, false, false, t, sizeof t);
		if (key_label(keys[i].code, false, false, true, u, sizeof u) && strcmp(t, u))
			have_altgr = true;
	}
	dirty = true;
}

static void set_keymap(struct xkb_keymap *m)
{
	if (!m)
		return;
	xkb_state_unref(xstate);
	xkb_keymap_unref(keymap);
	keymap = m;
	xstate = xkb_state_new(m);
	group = kde_group < (int)xkb_keymap_num_layouts(m) ? kde_group : 0;
	keymap_changed();
}

/* KDE keeps the list of layouts and the active one on its session bus. */
#define KDE_LAYOUTS "org.kde.keyboard", "/Layouts", "org.kde.KeyboardLayouts"

static void set_group(unsigned g)
{
	kde_group = g;
	if ((int)g != group && g < xkb_keymap_num_layouts(keymap)) {
		group = g;
		keymap_changed();
	}
}

static int layout_reply(sd_bus_message *m, void *d, sd_bus_error *e)
{
	(void)d, (void)e;
	uint32_t g;
	if (!sd_bus_message_is_method_error(m, NULL) && sd_bus_message_read(m, "u", &g) > 0)
		set_group(g);
	return 0;
}

static int layout_names_reply(sd_bus_message *m, void *d, sd_bus_error *e)
{
	(void)d, (void)e;
	const char *id, *label, *name;
	if (sd_bus_message_is_method_error(m, NULL) || sd_bus_message_enter_container(m, 'a', "(sss)") < 0)
		return 0;
	memset(layout_names, 0, sizeof layout_names);
	for (size_t i = 0; i < sizeof layout_names / sizeof *layout_names &&
			   sd_bus_message_read(m, "(sss)", &id, &label, &name) > 0; i++)
		snprintf(layout_names[i], sizeof layout_names[i], "%s", name);
	dirty = true;
	return 0;
}

static void ask_layouts(void)
{
	if (!bus)
		return;
	sd_bus_call_method_async(bus, NULL, KDE_LAYOUTS, "getLayoutsList", layout_names_reply, NULL, "");
	sd_bus_call_method_async(bus, NULL, KDE_LAYOUTS, "getLayout", layout_reply, NULL, "");
}

static int layouts_changed(sd_bus_message *m, void *d, sd_bus_error *e)
{
	(void)m, (void)d, (void)e;
	ask_layouts();
	return 0;
}

static void layouts_start(void)
{
	const char *t = getenv("THUMBDECK_TEST_GROUP");
	if (t)
		set_group(atoi(t));
	if (!bus)
		return;
	static const char *const signals[] = {"layoutChanged", "layoutListChanged"};
	for (int i = 0; i < 2; i++)
		sd_bus_match_signal_async(bus, NULL, NULL, "/Layouts", "org.kde.KeyboardLayouts", signals[i],
					  layouts_changed, NULL, NULL);
	ask_layouts();
}

static const char *layout_name(void)
{
	if (xkb_keymap_num_layouts(keymap) < 2)
		return NULL; /* nothing to tell apart */
	if (group < (int)(sizeof layout_names / sizeof *layout_names) && *layout_names[group])
		return layout_names[group];
	return xkb_keymap_layout_get_name(keymap, group);
}

/* ================= layout ================= */

static bool shown(const struct key *k)
{
	switch (k->type) {
	case EMOJI: return !cfg.desktop;
	case MODIFIER: return cfg.desktop;
	case ALTGR: return have_altgr;
	default: return k->code == KEY_102ND ? have_102nd : k->code == KEY_RO ? have_ro : true;
	}
}

static void layout(void)
{
	for (int r = 0; r < ROWS; r++) {
		double fixed = 0, x = 1, avail = panel_w - 4;
		int flex = 0, col = 0;
		for (int i = row_start[r]; i < row_start[r + 1]; i++)
			if (shown(&keys[i])) {
				fixed += keys[i].w;
				flex += keys[i].w == 0;
			}
		for (int i = row_start[r]; i < row_start[r + 1]; i++) {
			struct key *k = &keys[i];
			k->row = r; /* also of hidden ones, for navigate() */
			if (!shown(k))
				continue;
			k->width = avail * (k->w ? k->w : (100 - fixed) / flex) / 100;
			k->x = x;
			k->y = 3 + r * ROW_H;
			k->col = col++;
			x += k->width;
		}
	}
}

static struct key *key_at(double x, double y)
{
	for (int i = 0; i < NKEYS; i++) {
		struct key *k = &keys[i];
		if (shown(k) && x >= k->x && x < k->x + k->width && y >= k->y && y < k->y + ROW_H)
			return k;
	}
	return NULL;
}

/* ================= typing ================= */

/* What the keys are in the Fn layer, by position. */
static const struct { int key, code; const char *name; } fn_keys[] = {
	{KEY_GRAVE, KEY_ESC, "Esc"},
	{KEY_1, KEY_F1, "F1"}, {KEY_2, KEY_F2, "F2"}, {KEY_3, KEY_F3, "F3"}, {KEY_4, KEY_F4, "F4"},
	{KEY_5, KEY_F5, "F5"}, {KEY_6, KEY_F6, "F6"}, {KEY_7, KEY_F7, "F7"}, {KEY_8, KEY_F8, "F8"},
	{KEY_9, KEY_F9, "F9"}, {KEY_0, KEY_F10, "F10"}, {KEY_MINUS, KEY_F11, "F11"}, {KEY_EQUAL, KEY_F12, "F12"},
	{KEY_Q, KEY_SYSRQ, "PrtSc"}, {KEY_W, KEY_INSERT, "Ins"}, {KEY_E, KEY_DELETE, "Del"},
	{KEY_U, KEY_HOME, "Home"}, {KEY_I, KEY_UP, "↑"}, {KEY_O, KEY_END, "End"}, {KEY_P, KEY_PAGEUP, "PgUp"},
	{KEY_J, KEY_LEFT, "←"}, {KEY_K, KEY_DOWN, "↓"}, {KEY_L, KEY_RIGHT, "→"}, {KEY_SEMICOLON, KEY_PAGEDOWN, "PgDn"},
};
static int fn_find(const struct key *k)
{
	for (int i = 0; i < (int)(sizeof fn_keys / sizeof *fn_keys); i++)
		if (k->type == CHAR && fn_keys[i].key == k->code)
			return i;
	return -1;
}

/* Which modifier a key stands for, or -1. The desktop row has real ones. In Steam's row other
 * keys are that in the layer; otherwise a long press makes them so while the modifier is on. */
static int mod_of(const struct key *k)
{
	if (cfg.desktop) {
		for (int i = 0; i < NMODS; i++)
			if (k->type == MODIFIER && k->code == mod_code[i])
				return i;
		return -1;
	}
	return k->type == EMOJI ? CTRL : k->type == GLOBE ? ALT
	     : k->type == (fn ? ARROW_LEFT : PASTE) ? SUPER : -1;
}
static bool is_mod(const struct key *k)
{
	int m = mod_of(k);
	return m >= 0 && (fn || cfg.desktop || (mods[m] && !(k->type == PASTE && shift)));
}
/* The key next to Close is Paste, and with Shift Fn. In the desktop row it is the other way round. */
static bool is_fn(void) { return fn || !shift == !!cfg.desktop; }
static bool any_mod(void)
{
	for (int i = 0; i < NMODS; i++)
		if (mods[i] || mod_grip[i])
			return true;
	return false;
}

/* Press or release the real keys. Locked ones stay down, for Alt+Tab or Ctrl+click. */
static void mods_sync(void)
{
	for (int i = 0; i < NMODS; i++) {
		bool want = mods[i] & 2 || mod_grip[i] || mod_pulse[i];
		if (want != mod_sent[i])
			typer_key(typer, mod_code[i], want);
		mod_sent[i] = want;
	}
}

static void tap(int code, bool sh, bool ag)
{
	for (int i = 0; i < NMODS; i++)
		mod_pulse[i] |= mods[i] != 0;
	mods_sync();
	if (sh)
		typer_key(typer, KEY_LEFTSHIFT, true);
	if (ag)
		typer_key(typer, KEY_RIGHTALT, true);
	typer_key(typer, code, true);
	typer_key(typer, code, false);
	if (ag)
		typer_key(typer, KEY_RIGHTALT, false);
	if (sh)
		typer_key(typer, KEY_LEFTSHIFT, false);
	memset(mod_pulse, 0, sizeof mod_pulse);
	mods_sync();
}

static void end_oneshots(void)
{
	/* A one-shot modifier is used up by the next key; locked and held ones stay. */
	if ((shift & 3) == 1)
		shift &= 4;
	if ((altgr & 3) == 1)
		altgr &= 4;
	for (int i = 0; i < NMODS; i++) {
		if ((mods[i] & 3) == 1)
			mods[i] &= 4;
		mod_used[i] = true;
	}
	shift_used = true;
}

/* Will the next key use up a modifier? Not one that a finger holds as well. */
static bool one_shot(void)
{
	bool on = (shift & 7) == 1 || (altgr & 7) == 1;
	for (int i = 0; i < NMODS; i++)
		on |= (mods[i] & 7) == 1;
	return on;
}

static int cycle(int s)
{
	return (s & 3) == 0 ? 1 : (s & 3) == 1 ? 2 : 0;
}

static void toggle_caps(void)
{
	/* The real Caps Lock is used, so it is right for every language. */
	caps = caps ? 0 : 2;
	typer_key(typer, KEY_CAPSLOCK, true);
	typer_key(typer, KEY_CAPSLOCK, false);
	dirty = true;
}

static void run(const char *cmd)
{
	if (fork() == 0) {
		sigset_t none;
		sigemptyset(&none);
		sigprocmask(SIG_SETMASK, &none, NULL);
		setsid();
		execl("/bin/sh", "sh", "-c", cmd, NULL);
		_exit(127);
	}
}

/* The window with the themes and settings. Through /proc, so it is there also after an update. */
static void settings_open(void)
{
	if (fork() == 0) {
		sigset_t none;
		sigemptyset(&none);
		sigprocmask(SIG_SETMASK, &none, NULL);
		signal(SIGCHLD, SIG_DFL);
		setsid();
		execl("/proc/self/exe", "thumbdeck", "settings", "now", NULL);
		_exit(127);
	}
}

static void type_key(struct key *k)
{
	dirty = true;
	if (is_mod(k)) {
		int m = mod_of(k);
		mods[m] = cycle(mods[m]);
		mods_sync();
		return;
	}
	switch (k->type) {
	case CHAR:
		if (fn && fn_find(k) < 0)
			return;
		tap(fn ? fn_keys[fn_find(k)].code : k->code, shift, altgr && !fn);
		break;
	case TAB: case ENTER: case SPACE: case BACKSPACE:
		tap(k->code, shift, false);
		break;
	case SHIFT_L: case SHIFT_R:
		shift = cycle(shift);
		return;
	case ALTGR:
		altgr = cycle(altgr);
		return;
	case CAPS:
		toggle_caps();
		return;
	case ARROW_LEFT:
		tap(shift ? KEY_UP : KEY_LEFT, false, false);
		break;
	case ARROW_RIGHT:
		if (fn) {
			tap(KEY_COMPOSE, shift, false);
			break;
		}
		tap(shift ? KEY_DOWN : KEY_RIGHT, false, false);
		break;
	case PASTE: {
		if (is_fn()) {
			fn = !fn;
			if (!cfg.desktop) { /* Shift was for getting here */
				shift &= 4;
				shift_used = true;
			}
			return;
		}
		bool sh = false, ag = false;
		int v = find_sym(XKB_KEY_v, &sh, &ag); /* elsewhere on Dvorak and others */
		mod_pulse[CTRL] = true;
		tap(v && !sh && !ag ? v : KEY_V, false, false);
		break;
	}
	case GLOBE:
		if (shift) {
			hide();
			settings_open();
			return;
		}
		if (bus) /* KDE answers with layoutChanged */
			sd_bus_call_method_async(bus, NULL, KDE_LAYOUTS, "switchToNextLayout", NULL, NULL, "");
		break;
	case EMOJI:
		run("exec plasma-emojier");
		break;
	case MODIFIER: /* see slot_down() */
		return;
	case CLOSE:
		if (shift) {
			end_oneshots();
			move_panel();
		} else {
			hide();
		}
		return;
	}
	/* Locked Shift must survive walking the text cursor or paging. */
	end_oneshots();
}

static void flash(struct key *k)
{
	k->flash = now_ms();
	dirty = true;
}

/* ================= settings ================= */

static int setting_now(enum setting s)
{
	switch (s) {
	case THEME_LEFT: case THEME_RIGHT: return cfg.theme[s - THEME_LEFT];
	case REST: return cfg.rest >= 1500 ? 3 : cfg.rest >= 750 ? 2 : cfg.rest >= 250 ? 1 : 0;
	case VIBRATION: return cfg.haptics;
	case SIZE: return cfg.standard;
	case BOTTOM_ROW: return cfg.desktop;
	case WITH_STEAM: return cfg.with_steam == OURS_ONLY ? 2 : cfg.with_steam;
	default: return 0;
	}
}

static const char *config_path(void)
{
	static char path[512];
	const char *x = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
	if (x && *x)
		snprintf(path, sizeof path, "%s/thumbdeck/config", x);
	else
		snprintf(path, sizeof path, "%s/.config/thumbdeck/config", home ? home : "");
	return path;
}

/* A package cannot make folders in the user's home, setup.sh can. */
static void make_folder_of(const char *file)
{
	char path[512];
	snprintf(path, sizeof path, "%s", file);
	for (char *p = path + 1; (p = strchr(p, '/')); p++) {
		*p = 0;
		mkdir(path, 0700);
		*p = '/';
	}
}

/* Changes the one line and leaves everything else in the file as it is. */
static void config_store(const char *name, const char *value)
{
	char line[256], have[64], tmp[600];
	make_folder_of(config_path());
	snprintf(tmp, sizeof tmp, "%s.new", config_path());
	FILE *in = fopen(config_path(), "r"), *out = fopen(tmp, "w");
	bool done = false, newline = true;
	while (in && out && fgets(line, sizeof line, in)) {
		if (newline && *line != '#' && sscanf(line, " %63[a-z0-9_] =", have) == 1 && !strcmp(have, name)) {
			if (!done)
				fprintf(out, "%s = %s\n", name, value);
			done = true;
			continue;
		}
		fputs(line, out);
		newline = strchr(line, '\n');
	}
	if (in)
		fclose(in);
	if (out && !done)
		fprintf(out, "%s%s = %s\n", newline ? "" : "\n", name, value);
	if (!out || fclose(out) || rename(tmp, config_path()))
		fprintf(stderr, "thumbdeck: could not save %s\n", config_path());
}

static void theme_use(int hand, int n)
{
	cfg.theme[hand] = n;
	looks[hand] = look_of(theme_colors(n));
}

static const char *setting_value(enum setting s, int n)
{
	return s <= THEME_RIGHT ? themes[n].name : settings[s].value[n];
}

static void setting_set(enum setting s, int n)
{
	static const int rest[] = {0, 500, 1000, 2000};
	switch (s) {
	case THEME_LEFT: case THEME_RIGHT: theme_use(s - THEME_LEFT, n); break;
	case REST: cfg.rest = rest[n]; break;
	case VIBRATION: cfg.haptics = n; break;
	case SIZE: cfg.standard = n; break;
	case BOTTOM_ROW: cfg.desktop = n; break;
	case WITH_STEAM: cfg.with_steam = atoi(settings[s].value[n]); break;
	default: break;
	}
	dirty = true;
}

/* ================= pressing keys, whatever the source ================= */

static int slot_id(const struct slot *s) { return s - slots; }

static int listener = -1;	/* the controller while Steam has it */
static int buzzer(void) { return hid >= 0 ? hid : listener; }

static void press_haptic(const struct slot *s)
{
	int i = slot_id(s);
	if (!cfg.haptics || buzzer() < 0 || i == S_POINTER)
		return;
	if (i != S_LEFT)
		deck_haptic(buzzer(), true, 300 * cfg.haptics);
	if (i != S_RIGHT)
		deck_haptic(buzzer(), false, 300 * cfg.haptics);
}

static void slot_clear(struct slot *s)
{
	s->down = NULL;
	s->due = 0;
	s->nvar = 0;
	s->typed = false;
	s->mod = 0;
	dirty = true;
}

/* It is gone in the middle of a press, as when KDE takes a finger's swipe over. */
static void slot_drop(struct slot *s)
{
	if (s->toggle_held)
		shift = 0;
	if (s->mod) {
		mods[s->mod - 1] = 0;
		mods_sync(); /* a locked one is really held down */
	}
	*s = (struct slot){0};
	dirty = true;
}

/* Has a second meaning when held, so the first one waits for the release. */
static bool holds(const struct key *k)
{
	if (k->type == GLOBE && cfg.desktop)
		return true;
	return !fn && !is_mod(k) && (k->type == CHAR || k->type == TAB || (mod_of(k) >= 0 && !(k->type == PASTE && shift)));
}

static void slot_commit(struct slot *s)
{
	struct key *k = s->down;
	if (k && k->type == CHAR && s->nvar) {
		struct variant *v = &s->var[s->sel];
		bool sh, ag;
		int code;
		if (v->as_text && im_ctx) {
			zwp_input_method_context_v1_commit_string(im_ctx, im_serial, v->text);
		} else if (!v->dead && !v->as_text) {
			tap(k->code, v->shift, v->altgr);
		} else if (v->dead && (code = find_sym(v->dead, &sh, &ag))) {
			tap(code, sh, ag);
			tap(k->code, v->shift, v->altgr);
		}
		end_oneshots();
	} else if (k && k->type == GLOBE && s->nvar) {
		if (s->sel) {
			hide();
			settings_open();
		} else {
			run("exec plasma-emojier");
		}
	} else if (k && s->mod) { /* used while held: off, otherwise still on for the next key */
		int m = s->mod - 1;
		mods[m] = k->type != MODIFIER ? mods[m] & 3 : mod_used[m] ? 0 : cycle(mods[m]);
		mods_sync();
	} else if (k && !s->typed) {
		type_key(k);
	}
	slot_clear(s);
}

static void slot_due(struct slot *s);
static void slot_down(struct slot *s, struct key *k)
{
	if (!k)
		return;
	/* Fast two-thumb typing: whatever another finger still holds comes first. */
	for (int i = 0; i < NSLOTS; i++)
		if (slots[i].down && !slots[i].typed && !slots[i].mod && !slots[i].nvar) {
			if (mod_of(slots[i].down) >= 0)
				slot_due(&slots[i]); /* held together with another key: a modifier */
			else
				slot_commit(&slots[i]);
		}
	flash(k);
	press_haptic(s);
	bool finger = slot_id(s) >= S_TOUCH;
	if (finger && (k->type == SHIFT_L || k->type == SHIFT_R)) {
		s->toggle_held = true;
		s->down = k;
		s->typed = true;
		shift |= 4;
		shift_used = false;
		return;
	}
	s->down = k;
	if (k->type == MODIFIER) { /* like Shift: for the next key, locked, off; or for as long as it is held */
		int m = mod_of(k);
		mods[m] |= 4;
		mod_used[m] = false;
		s->mod = 1 + m;
		s->typed = true;
		return;
	}
	/* With Ctrl, Alt or Super a letter is a command: typed at once, so that it does not
	 * matter which is let go first, and without accents. */
	if (holds(k) && !(any_mod() && (k->type == CHAR || k->type == TAB))) {
		s->due = now_ms() + LONG_PRESS;	/* typed on release */
		return;
	}
	s->typed = true;
	int f = fn ? fn_find(k) : -1;
	if (k->type == BACKSPACE || (!is_mod(k) && (k->type == ARROW_LEFT || (k->type == ARROW_RIGHT && !fn))) ||
	    (k->type == CHAR && (!fn || (f >= 0 && fn_keys[f].code >= KEY_HOME))))
		s->due = now_ms() + LONG_PRESS;
	if (one_shot())
		s->due = 0; /* it is for one key press: repeated without it, Ctrl+C would go on as c, c, c */
	type_key(k);
}

static void slot_up(struct slot *s)
{
	if (s->toggle_held) {
		s->toggle_held = false;
		shift &= 3;
		shift = shift_used ? 0 : cycle(shift);
	}
	slot_commit(s);
}

static void slot_due(struct slot *s)
{
	struct key *k = s->down;
	s->due = 0;
	if (!k)
		return;
	if (s->typed) {
		type_key(k);
		s->due = now_ms() + KEY_REPEAT;
		return;
	}
	if (k->type == TAB) {
		s->typed = true;
		tap(KEY_ESC, shift, false);
		end_oneshots();
		dirty = true;
		return;
	}
	if (k->type == GLOBE && cfg.desktop) { /* emoji right above it, and the settings beside that */
		s->nvar = 2;
		s->sel = 0;
		s->ext_w = k->width;
		s->ext_x = k->x;
		s->ext_y = k->y + 1 - CAP_H;
		dirty = true;
		return;
	}
	if (mod_of(k) >= 0) {
		s->mod = 1 + mod_of(k);
		mods[s->mod - 1] = 1 | 4;
		dirty = true;
		return;
	}
	s->nvar = variants(k, s->var);
	if (s->nvar < 2) {
		s->nvar = 0;
		return;
	}
	/* Left half of the keyboard opens to the right, right half to the left. */
	bool right = k->x + k->width / 2 < panel_w / 2;
	if (!right)
		for (int i = 0; i < s->nvar / 2; i++) {
			struct variant t = s->var[i];
			s->var[i] = s->var[s->nvar - 1 - i];
			s->var[s->nvar - 1 - i] = t;
		}
	s->sel = right ? 0 : s->nvar - 1;
	double w = s->nvar * EXT_W;
	s->ext_w = EXT_W;
	s->ext_x = right ? k->x + 2 : k->x + k->width - 1 - w;
	s->ext_x = fmax(0, fmin(s->ext_x, panel_w - w));
	s->ext_y = k->row ? k->y + 1 - CAP_H : k->y + 1 + CAP_H;
	dirty = true;
}

static void slot_move(struct slot *s, double x, double y)
{
	s->x = x;
	s->y = y;
	dirty = true;
	int id = slot_id(s);
	bool pad = id == S_LEFT || id == S_RIGHT;
	if (s->nvar) {
		int sel;
		if (pad && s->down->type != GLOBE) { /* the whole trackpad steers within the popup */
			double lo = id == S_LEFT ? 0 : panel_w * .45;
			sel = (x - lo) / (panel_w * .55) * s->nvar;
		} else {
			sel = floor((x - s->ext_x) / s->ext_w);
		}
		sel = sel < 0 ? 0 : sel >= s->nvar ? s->nvar - 1 : sel;
		if (sel != s->sel && pad && cfg.haptics && buzzer() >= 0)
			deck_haptic(buzzer(), id == S_RIGHT, 150 * cfg.haptics);
		s->sel = sel;
		return;
	}
	struct key *k = key_at(x, y);
	if (k != s->hover && pad && cfg.haptics && buzzer() >= 0)
		deck_haptic(buzzer(), id == S_RIGHT, 150 * cfg.haptics);
	if (k != s->hover && (id != S_POINTER || (s->hover && k))) /* the mouse may just happen to be there */
		by_dpad = false;
	s->hover = k;
}

/* ================= controller ================= */

/* The first press only shows where the highlight is. */
static bool was_shown(void)
{
	bool was = by_dpad;
	by_dpad = dirty = true;
	return was;
}

static void navigate(int dir)
{
	struct slot *s = &slots[S_PAD];
	int dx = dir == BI_RIGHT ? 1 : dir == BI_LEFT ? -1 : 0;
	int dy = dir == BI_DOWN ? 1 : dir == BI_UP ? -1 : 0;
	dirty = true;
	if (s->nvar) {
		s->sel = fmax(0, fmin(s->nvar - 1, s->sel + dx));
		return;
	}
	double cx = focus->x + focus->width / 2, best = 1e9;
	struct key *k = NULL;
	if (dx) {
		for (int i = focus - keys + dx; i >= 0 && i < NKEYS && keys[i].row == focus->row && !k; i += dx)
			if (shown(&keys[i]))
				k = &keys[i];
	} else { /* the one above or below, or next to that */
		for (int i = 0; i < NKEYS; i++) {
			struct key *b = &keys[i];
			double off = fmax(0, fmax(b->x - cx, cx - b->x - b->width));
			if (shown(b) && b->row == focus->row + dy && off < best) {
				best = off;
				k = b;
			}
		}
	}
	if (k)
		focus = k;
}

static struct key *find_key(enum type t)
{
	for (int i = 0; i < NKEYS; i++)
		if (keys[i].type == t)
			return &keys[i];
	return NULL;
}

/* The Deck's back buttons. */
static void grips(uint64_t down)
{
	static const int bits[NMODS] = {BI_L4, BI_R4, BI_L5};
	for (int i = 0; i < NMODS; i++) {
		dirty |= mod_grip[i] != !!(down & B(bits[i]));
		mod_grip[i] = down & B(bits[i]);
	}
	mods_sync();
	bool esc = down & B(BI_R5);
	if (esc != esc_grip) {
		typer_key(typer, KEY_ESC, esc);
		dirty = true;
	}
	esc_grip = esc;
}

/* A gamepad's sticks, see stick_update(). */
static struct stick {
	bool on, touch;		/* in use; and it is what moves the cursor */
	bool muted;		/* the D-pad took over, until the stick is moved again */
	bool rest;		/* about in the middle */
	double x, y;
	double mx, my;		/* where it was when muted */
	int64_t until, moved;
} sticks[2];
static int64_t sticks_due;

static bool left_hand(const struct key *k) { return k->x + k->width / 2 < panel_w * .485; }

/* A stick is less precise than a trackpad, so each key belongs to one stick only, except the
 * space bar. Nothing is beyond the keys at both ends of a row: there the stick is at its end
 * anyway, so they get little of its way and the others share the rest. */
static double stick_x(int id, double x, double py)
{
	bool left = id == S_LEFT;
	struct key *row[NKEYS];
	double from[NKEYS], width[NKEYS], share = 0, at = -1;
	int n = 0;
	for (int i = 0; i < NKEYS; i++) {
		struct key *k = &keys[i];
		if (!shown(k) || py < k->y - 1 || py >= k->y + ROW_H)
			continue;
		if (k->type != SPACE && left_hand(k) != left)
			continue;
		row[n] = k;
		from[n] = k->x;
		width[n] = k->width;
		if (k->type == SPACE) { /* half for each */
			from[n] = left ? k->x : panel_w / 2;
			width[n] = fabs((left ? k->x : k->x + k->width) - panel_w / 2);
		}
		n++;
	}
	if (n < 3)
		return panel_w * (left ? 1 + x : 3 + x) / 4;
	int outer = left ? 0 : n - 1, inner = left ? n - 1 : 0;
	double rest = 2 - .1 - (row[inner]->type == SPACE ? 0 : .25);
	for (int i = 0; i < n; i++)
		if (i != outer && (i != inner || row[i]->type == SPACE))
			share += width[i];
	for (int i = 0; i < n; i++) {
		double way = i == outer ? .1 : i == inner && row[i]->type != SPACE ? .25 : rest * width[i] / share;
		if (x < at + way || i == n - 1)
			return from[i] + width[i] * fmax(0, fmin((x - at) / way, .99));
		at += way;
	}
	return 0;
}

static void pad_update(int id, bool touch, double x, double y)
{
	struct slot *s = &slots[id];
	if (touch) {
		double w = panel_w * .55, lo = id == S_LEFT ? 0 : panel_w - w;
		x = fmax(-1, fmin(1, x * cfg.pad_scale));
		y = fmax(-1, fmin(1, y * cfg.pad_scale));
		s->active = true;
		/* stay a hair inside so the edges still hit the outer keys */
		double px = fmax(lo + 2, fmin(lo + w * (1 + x) / 2, lo + w - 4));
		double py = fmax(4, fmin(PANEL_H * (1 - y) / 2., PANEL_H - 2));
		if (sticks[id - S_LEFT].touch && !s->nvar)
			px = fmax(2, fmin(stick_x(id, x, py), panel_w - 4));
		if (px != s->x || py != s->y || !s->hover)
			slot_move(s, px, py);
	} else if (s->active) {
		s->active = false;
		s->hover = NULL;
		if (s->down)
			slot_up(s);
		dirty = true;
	}
}

static void click(struct slot *s, int pad, int trigger, uint64_t pressed, uint64_t released,
		  bool *trigger_is_click)
{
	if (pressed & B(pad))
		slot_down(s, s->hover);
	if (released & B(pad))
		slot_up(s);
	if (pressed & B(trigger)) {
		*trigger_is_click = s->active && cfg.trigger_click;
		if (*trigger_is_click && sticks[slot_id(s) - S_LEFT].touch && s->hover)
			focus = s->hover; /* the D-pad and A go on from here */
		if (*trigger_is_click)
			slot_down(s, s->hover);
	}
	if (released & B(trigger) && *trigger_is_click)
		slot_up(s);
}

static void controller_visible(void)
{
	static bool l2_click, r2_click;
	/* Buttons held since before opening only count once released. */
	ignore_buttons &= deck.buttons;
	uint64_t cur = deck.buttons & ~ignore_buttons;
	uint64_t old = prev_deck.buttons & ~ignore_buttons;
	uint64_t pressed = cur & ~old, released = old & ~cur;

	pad_update(S_LEFT, cur & B(BI_LPAD_TOUCH), deck.lx, deck.ly);
	pad_update(S_RIGHT, cur & B(BI_RPAD_TOUCH), deck.rx, deck.ry);
	if (cfg.grips)
		grips(cur);
	click(&slots[S_LEFT], BI_LPAD_CLICK, BI_L2, pressed, released, &l2_click);
	click(&slots[S_RIGHT], BI_RPAD_CLICK, BI_R2, pressed, released, &r2_click);
	if (!visible)
		return;
	/* Away from the trackpads, L2 is Shift (while held) and R2 is Enter. */
	if (pressed & B(BI_L2) && !l2_click) {
		shift = 2;
		dirty = true;
	}
	if (released & B(BI_L2) && !l2_click) {
		shift = 0;
		dirty = true;
	}
	if (pressed & B(BI_R2) && !r2_click) {
		flash(find_key(ENTER));
		type_key(find_key(ENTER));
	}
	if (pressed & B(BI_Y)) {
		flash(find_key(SPACE));
		type_key(find_key(SPACE));
	}
	if (pressed & B(BI_X)) {
		x_due = one_shot() ? 0 : now_ms() + LONG_PRESS; /* as in slot_down() */
		flash(find_key(BACKSPACE));
		type_key(find_key(BACKSPACE));
	}
	if (released & B(BI_X))
		x_due = 0;
	if (released & B(BI_L3))
		toggle_caps();
	/* With a stick also A presses the key it points at, and the D-pad goes on from there. */
	if (pressed & B(BI_A) && sticks[0].on && slots[S_LEFT].hover)
		slot_down(&slots[S_PAD], focus = slots[S_LEFT].hover);
	else if (pressed & B(BI_A) && was_shown())
		slot_down(&slots[S_PAD], focus);
	if (released & B(BI_A))
		slot_up(&slots[S_PAD]);
	if (!visible)
		return;
	int dir = 0;
	for (int b = BI_UP; b <= BI_DOWN; b++)
		if (cur & B(b))
			dir = b;
	if (!dir && fmax(fabs(deck.sx), fabs(deck.sy)) > .5)
		dir = fabs(deck.sx) > fabs(deck.sy) ? (deck.sx > 0 ? BI_RIGHT : BI_LEFT)
						    : (deck.sy > 0 ? BI_UP : BI_DOWN);
	if (dir != nav_dir) {
		nav_dir = dir;
		nav_due = 0;
		if (dir) {
			if (was_shown())
				navigate(dir);
			nav_due = now_ms() + NAV_DELAY;
		}
	}
	if (pressed & B(BI_MENU)) {
		move_panel();
	} else if (pressed & B(BI_B)) {
		hide();
	}
}

static void shield(bool thumb, int ms);
static void shield_open(void);
static void shield_close(void);
static bool mouse_used;	/* a real mouse brought the cursor back */

/* The desktop cannot see the controller while the keyboard is open. Tell it that
 * somebody is there, or it would dim the screen and go to sleep. */
static void report_activity(void)
{
	static struct deck_state last;
	static int64_t next;
	int64_t now = now_ms();
	/* ignore the noise of a stick or thumb at rest */
	if (deck.buttons == last.buttons &&
	    fmax(fmax(fabs(deck.lx - last.lx), fabs(deck.ly - last.ly)),
		 fmax(fmax(fabs(deck.rx - last.rx), fabs(deck.ry - last.ry)),
		      fmax(fabs(deck.sx - last.sx), fabs(deck.sy - last.sy)))) < .05)
		return;
	last = deck;
	if (ptr_moved)
		pointer_away();
	if (mouse_used && !steam_running) { /* the desktop looks under a cursor at rest only when a surface appears */
		shield_close();
		shield_open();
		shield(false, 300);
	}
	if (!bus || now < next)
		return;
	next = now + ACTIVITY;
	sd_bus_call_method_async(bus, NULL, "org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver",
				 "org.freedesktop.ScreenSaver", "SimulateUserActivity", NULL, NULL, "");
}

static int64_t closed_by_chord;
static void controller_event(void)
{
	if (visible)
		report_activity();
	bool chord = cfg.chord && deck.buttons & B(BI_STEAM) &&
		     deck.buttons & ~prev_deck.buttons & B(BI_X);
	/* KDE 6.6 and newer can open the virtual keyboard with X by itself. Do not
	 * close it again if it got there first. */
	if (chord && visible && panel && now_ms() < shown_at + SAME_PRESS)
		ignore_buttons |= deck.buttons;
	else if (chord && visible) {
		hide();
		closed_by_chord = now_ms();
	} else if (chord)
		show();
	else if (visible)
		controller_visible();
	prev_deck = deck;
}

/* While Steam runs Thumbdeck works as always. with_steam only says what opens it. A game that
 * Steam started needs its button layout, so there the only keyboard is Steam's. */
static bool steam_game;
static bool stay_away(void)
{
	return steam_running && (cfg.with_steam == STEAM_ONLY || steam_game);
}

/* Real buttons. The Deck also reports thumbs that merely rest on a trackpad or a stick. */
#define PRESSED ((B(BI_LPAD_TOUCH) - 1) | B(BI_L3) | B(BI_R3) | B(BI_L4) | B(BI_R4) | B(BI_QAM))

/* Steam can be told to use the layout of a certain app instead of its desktop layout. So while
 * we are open it gets that of its own interface, 769: the buttons are actions for that interface,
 * so nothing else gets keys or clicks. Seen on a Deck: no clicks, X does not open Steam's
 * keyboard, and it changes at once. The mouse may still move, see the shield.
 * A small process does the telling, one after the other, and gives Steam its desktop layout back
 * when we are gone, even after a crash. First 413080, the desktop layout itself: after 0 alone
 * Steam changes nothing until it notices another window, and on Wayland it notices only some. */
#define HUSH_TIME 300	/* ms; Steam's change is not instant, and the buttons are its own till then */
static bool hushed;		/* Steam has that layout, or is about to */
static int64_t hushed_at;
static int steam_line = -1;	/* to the small process; it ends with this */
static bool hush_wanted;	/* once STEAM is let go */
static uint64_t held_now;	/* all buttons, also those that are Steam's */
/* With OURS_ONLY STEAM + X is ours as well. Never change Steam's layout while STEAM is held: it then
 * forgets that X was pressed too, and takes STEAM for a tap, which opens its window. So its
 * own keyboard comes as well, as it does with X alone. That one we close, see
 * steam_keyboard_is(). */
static bool chord_with_steam(void) { return cfg.with_steam == OURS_ONLY && cfg.chord && !steam_game; }
enum { TELL_CLOSE = 2 };	/* besides 1 and 0: our layout or its own */
static void steam_tell(const char *what)
{
	char cmd[700];
	snprintf(cmd, sizeof cmd, "r=~/.steam/root/ubuntu12_32/steam-runtime/amd64/usr/bin/steam-runtime-steam-remote\n"
		 "for i in %s; do if [ -x \"$r\" ]; then \"$r\" steam://$i\n" /* never starts Steam */
		 "elif pgrep -u $(id -u) -x steam; then steam steam://$i; fi; done >/dev/null 2>&1", what);
	if (system(cmd)) {}
}

static void go_on(int sig) { (void)sig; }
static void steam_teller(int line)
{
	sigset_t none;
	sigemptyset(&none);
	setsid();
	dup2(line, 3);
	close_range(4, ~0u, 0); /* or the controls would stay taken after a crash */
	signal(SIGCHLD, SIG_DFL);
	signal(SIGTERM, go_on); /* ended together with us (pkill), it still has to give Steam its own back */
	signal(SIGINT, go_on);
	signal(SIGHUP, go_on);
	sigprocmask(SIG_SETMASK, &none, NULL);
	char c, want = 2, is = 2; /* 2: nobody has said yet */
	for (ssize_t n = 1; n > 0;) {
		struct pollfd more = {3, POLLIN, 0};
		bool close_it = false;
		do { /* only the last wish counts */
			n = read(3, &c, 1);
			if (n <= 0)
				want = want == 2 ? 2 : 0; /* we are gone: its own layout, if it ever got ours */
			else if (c == TELL_CLOSE)
				close_it = true; /* says nothing about the layout */
			else
				want = c;
		} while (n > 0 && poll(&more, 1, 0) > 0);
		if (close_it)
			steam_tell("close/keyboard");
		if (want != is)
			steam_tell(want ? "forceinputappid/769" : "forceinputappid/413080 forceinputappid/0");
		is = want;
	}
	_exit(0);
}

static void steam_wish(char what)
{
	int p[2];
	for (int i = 0; i < 2; i++) {
		if (steam_line >= 0) {
			if (send(steam_line, &what, 1, MSG_NOSIGNAL) == 1)
				return;
			close(steam_line); /* somebody ended it */
			steam_line = -1;
		}
		if (i || socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, p) < 0)
			return;
		if (fork() == 0)
			steam_teller(p[0]);
		close(p[0]);
		steam_line = p[1];
	}
}

static void hush(bool on)
{
	hushed = on;
	hush_wanted = false;
	if (on)
		hushed_at = now_ms();
	steam_wish(on);
}

/* With Steam we only listen, and give the controller nothing but vibration. Steam may move the
 * mouse with the trackpads all the same, see the shield. */
static void combine(void);
static void show_names_of(enum pad_kind k);
static bool thumbs;		/* a thumb is on a trackpad that Steam uses too */
static int64_t thumbs_until;	/* its mouse may roll on for a moment */
static bool mouse_is_thumb(void);
static struct wp_pointer_warp_v1 *warper;
static struct wl_surface *held_on;	/* the mouse is put back there meanwhile */
static double held_x, held_y;
static uint32_t shield_serial;
/* Steam makes the trackpads click only when pressed harder. So remember how hard a click
 * is without Steam, and look at the pressure ourselves. */
static struct { double press, release; bool changed; } force;

static const char *force_file(void)
{
	static char path[256];
	const char *home = getenv("HOME");
	snprintf(path, sizeof path, "%s/.local/share/thumbdeck/click-force", home ? home : "");
	return path;
}

static void force_learn(const struct deck_state *old, const struct deck_state *st)
{
	const int click[2] = {BI_LPAD_CLICK, BI_RPAD_CLICK}, p[2] = {st->lp, st->rp};
	for (int i = 0; i < 2; i++) {
		if (!((old->buttons ^ st->buttons) & B(click[i])) || p[i] <= 0)
			continue;
		/* the lightest click seen, slowly forgotten */
		if (st->buttons & B(click[i]))
			force.press = force.press ? fmin(force.press * 1.03, p[i]) : p[i];
		else
			force.release = fmax(force.release * .97, p[i]);
		force.changed = true;
	}
}

static void force_store(void)
{
	if (force.changed && force.press)
		make_folder_of(force_file());
	FILE *f = force.changed && force.press ? fopen(force_file(), "w") : NULL;
	if (f) {
		fprintf(f, "%.0f %.0f\n", force.press, force.release);
		fclose(f);
	}
	force.changed = false;
}

static void force_load(void)
{
	FILE *f = fopen(force_file(), "r");
	if (f) {
		if (fscanf(f, "%lf %lf", &force.press, &force.release) != 2)
			force.press = force.release = 0;
		fclose(f);
	}
}

static void beside_steam(const struct deck_state *st)
{
	static bool firm[2];
	static const int pad[2][2] = {{BI_LPAD_TOUCH, BI_LPAD_CLICK}, {BI_RPAD_TOUCH, BI_RPAD_CLICK}};
	const int p[2] = {st->lp, st->rp};
	bool theirs = st->buttons & B(BI_STEAM);
	built_in = *st;
	for (int i = 0; i < 2 && !theirs; i++) {
		firm[i] = force.press && p[i] >= (firm[i] ? fmin(force.release, force.press * .9) : force.press);
		if (firm[i])
			built_in.buttons |= B(pad[i][1]);
	}
	if (theirs || !hushed || now_ms() < hushed_at + HUSH_TIME)
		ignore_buttons |= built_in.buttons & PRESSED;	/* these are still Steam's */
	if (!hushed)
		built_in.sx = built_in.sy = 0;
	if (built_in.buttons & PRESSED)
		show_names_of(KIND_DECK);
	bool b = !theirs && built_in.buttons & (B(BI_LPAD_TOUCH) | B(BI_RPAD_TOUCH));
	if (b && !mouse_is_thumb())
		held_on = NULL;
	if (thumbs != b)
		shield(b, 100);
	if (b || thumbs)
		thumbs_until = now_ms() + 500;
	thumbs = b;
	combine();
	controller_event();
}
static bool mouse_is_thumb(void) { return thumbs || now_ms() < thumbs_until; }

static void listen_with_steam(bool on, int64_t now)
{
	static int64_t next;
	struct deck_state st;
	int r = 0;
	if (on && listener < 0 && now >= next) {
		next = now + 2000;
		listener = deck_open();
		if (listener >= 0)
			next = 0;
	}
	while (on && listener >= 0 && (r = deck_read(listener, &st)) == 1) {
		held_now = st.buttons;
		if (hush_wanted && !(held_now & B(BI_STEAM)))
			hush(true);
		if (visible || hushed) {
			beside_steam(&st);
		} else if (chord_with_steam()) {
			built_in = (struct deck_state){.buttons = st.buttons & (B(BI_STEAM) | B(BI_X))};
			combine();
			controller_event();
		} else {
			break;
		}
	}
	if (listener >= 0 && (r < 0 || !on || !(visible || hushed || chord_with_steam()))) {
		close(listener);
		listener = -1;
		held_now = 0;
		beside_steam(&(struct deck_state){0});
	}
}

/* Programs that look for game controllers (SDL, and with it System Settings as soon as it
 * opens, every 20 seconds) switch the trackpads' mouse off and leave it to the Deck to
 * switch it on again, which takes it 5 to 10 seconds. So while hidden: a thumb that moves
 * away without moving the mouse means that it is off. But only while System Settings is
 * open or was a moment ago: switching it on resets both trackpads, also in mid-scroll. */
static int64_t settings_seen;	/* when System Settings last ran */
static bool find_steam(void);
static int mouse = -1;		/* the mouse that the trackpads are */
static int revived;		/* how often we switched it on */
static int left_off;		/* how often we did not, as a game uses the controller */
static char taken_by[32] = "-";
static void watch_mouse(void)
{
	static struct { double x, y; int64_t since; bool touch; } pad[2]; /* since the mouse last moved */
	static int64_t next;
	uint8_t d[64];
	bool alive = false, dead = false;
	if (mouse < 0)
		return;
	while (read(mouse, d, sizeof d) > 0)
		alive = true;
	int64_t now = now_ms();
	for (int i = 0; i < 2; i++) {
		bool touch = built_in.buttons & B(i ? BI_RPAD_TOUCH : BI_LPAD_TOUCH);
		double px = i ? built_in.rx : built_in.lx, py = i ? built_in.ry : built_in.ly;
		if (alive || visible || releasing || !touch || !pad[i].touch) {
			pad[i].x = px;
			pad[i].y = py;
			pad[i].since = now;
		}
		pad[i].touch = touch;
		/* the left one scrolls, in steps, and for certain only up and down */
		dead |= now >= pad[i].since + 200 &&
			(i ? hypot(px - pad[i].x, py - pad[i].y) >= .15 : fabs(py - pad[i].y) >= .5);
	}
	if (!dead || now < next)
		return;
	next = now + 1000;
	find_steam(); /* looks for System Settings too */
	if (!settings_seen || now > settings_seen + 15000)
		return; /* nobody switched it off: hands off while hidden */
	char who[32];
	bool used = deck_in_use(hid, who, sizeof who);
	snprintf(taken_by, sizeof taken_by, "%s", *who ? who : "-");
	if (used) {
		left_off++;
		return;
	}
	deck_release(hid);
	revived++;
}

/* For tools/freeze-log.py: who has the trackpads. */
static void write_state(void)
{
	static int last = -1;
	int now = (visible ? 1 : releasing ? 2 : 0) + 4 * (steam_running + steam_keyboard) + 16 * (revived + left_off);
	if (now == last)
		return;
	last = now;
	const char *dir = getenv("XDG_RUNTIME_DIR");
	char path[256];
	snprintf(path, sizeof path, "%s/thumbdeck.state", dir ? dir : "/tmp");
	FILE *f = dir ? fopen(path, "w") : NULL;
	if (f) {
		fprintf(f, "%s %llx, revived %d, left off %d, last taken by %s%s%s\n", visible ? "open" : releasing ? "closing" : "hidden",
			(unsigned long long)(deck.buttons & PRESSED), revived, left_off, taken_by,
			steam_running ? ", Steam runs" : "", steam_keyboard ? " and shows its keyboard" : "");
		fclose(f);
	}
}

/* Hand the controls back only once everything is let go, otherwise the closing
 * B press would arrive in the app as Escape. */
static void try_release(void)
{
	if (!releasing || (deck.buttons & PRESSED && now_ms() <= release_time) || (hushed && held_now & B(BI_STEAM)))
		return;
	if (hid >= 0 && grabbed)
		deck_release(hid);
	if (hushed)
		hush(false);
	releasing = grabbed = false;
}

/* The sticks of a gamepad are used like the Deck's trackpads: where the stick points is
 * where the cursor is. Let go, a stick rests on the key in the middle, like a finger on the
 * home row. Only the triggers type there; any other button ends it, and so does some time. */
static void stick_mute(struct stick *s, double x, double y)
{
	*s = (struct stick){.muted = true, .mx = x, .my = y};
}

static void stick_update(struct stick *s, double x, double y)
{
	int64_t now = now_ms();
	double r = hypot(x, y), sx = 0, sy = 0;
	if (!visible) {
		*s = (struct stick){0};
		return;
	}
	if (s->muted) { /* it may have stopped beside the middle */
		if (r >= .1 && hypot(x - s->mx, y - s->my) < .25)
			return;
		s->muted = false;
	}
	if (!s->on) {
		if (r < .18)
			return;
		*s = (struct stick){.on = true, .x = x, .y = y, .moved = now};
	}
	if (r >= .1) { /* the stick moves in a circle, the keys fill a rectangle */
		double square = 1.04 * r / fmax(fabs(x), fabs(y));
		sx = x * square;
		sy = y * square;
	}
	/* like on a short string, so that a thumb's trembling does not change the key */
	double d = hypot(sx - s->x, sy - s->y), slack = .03;
	if (d > slack) {
		s->moved = now;
		s->x += (sx - s->x) * (d - slack) / d;
		s->y += (sy - s->y) * (d - slack) / d;
	}
	s->rest = r < .2;
	s->until = s->rest ? s->moved + (r < .1 ? cfg.rest : fmax(cfg.rest, 500)) : 0;
	if (s->until && now >= s->until)
		stick_mute(s, x, y);
}

static void combine(void)
{
	deck = built_in;
	deck.buttons |= pads.buttons;
	if (cfg.sticks) {
		stick_update(&sticks[0], pads.sx, pads.sy);
		stick_update(&sticks[1], pads.rx, pads.ry);
		static uint64_t before;
		uint64_t pressed = pads.buttons & ~before & ~(B(BI_L2) | B(BI_R2) | B(BI_L1) | B(BI_R1)); /* the bumpers do nothing here */
		bool dpad = pads.buttons & (B(BI_UP) | B(BI_DOWN) | B(BI_LEFT) | B(BI_RIGHT));
		before = pads.buttons;
		if (visible && (pressed || dpad)) {
			int last = sticks[1].on && !sticks[1].rest &&
				   (!sticks[0].on || sticks[0].rest || sticks[1].moved > sticks[0].moved);
			if (dpad && sticks[last].on && !sticks[last].rest && slots[S_LEFT + last].hover) {
				focus = slots[S_LEFT + last].hover;
				by_dpad = true; /* a key was lit, so move on from it at once */
			}
			if (dpad || sticks[0].rest)
				stick_mute(&sticks[0], pads.sx, pads.sy);
			if (dpad || sticks[1].rest)
				stick_mute(&sticks[1], pads.rx, pads.ry);
		}
		sticks[0].touch = sticks[1].touch = false;
		if (sticks[0].on && !(deck.buttons & B(BI_LPAD_TOUCH))) {
			deck.buttons |= B(BI_LPAD_TOUCH);
			sticks[0].touch = true;
			deck.lx = sticks[0].x / cfg.pad_scale;
			deck.ly = sticks[0].y / cfg.pad_scale;
		}
		if (sticks[1].on && !(deck.buttons & B(BI_RPAD_TOUCH))) {
			deck.buttons |= B(BI_RPAD_TOUCH);
			sticks[1].touch = true;
			deck.rx = sticks[1].x / cfg.pad_scale;
			deck.ry = sticks[1].y / cfg.pad_scale;
		}
		sticks_due = 0;
		for (int i = 0; i < 2; i++)
			if (sticks[i].until && (!sticks_due || sticks[i].until < sticks_due))
				sticks_due = sticks[i].until;
	} else if (hypot(pads.sx, pads.sy) > hypot(deck.sx, deck.sy)) {
		deck.sx = pads.sx;
		deck.sy = pads.sy;
	}
}

static void show_names_of(enum pad_kind k)
{
	if (k != pad_kind)
		dirty = true;
	pad_kind = k;
}

static void pads_changed(void)
{
	show_names_of(pads_kind);
	combine();
	controller_event();
}

static void hid_lost(void)
{
	if (hid >= 0)
		close(hid);
	if (mouse >= 0)
		close(mouse);
	hid = mouse = -1;
	grabbed = false;
	memset(&built_in, 0, sizeof built_in);
	combine();
	prev_deck = deck;
	for (int i = S_PAD; i <= S_RIGHT; i++)
		slot_drop(&slots[i]);
	grips(0);
	x_due = nav_due = 0;
	nav_dir = 0;
	if (!(shift & 1))
		shift = 0;
	dirty = true;
}

static void hid_drain(void)
{
	int r = 0;
	struct deck_state old = built_in;
	while (hid >= 0 && (r = deck_read(hid, &built_in)) == 1) {
		if (visible && grabbed)
			force_learn(&old, &built_in);
		old = built_in;
		combine();
		if (deck.buttons != prev_deck.buttons && built_in.buttons & ~prev_deck.buttons)
			show_names_of(KIND_DECK);
		controller_event();
		try_release();
	}
	if (r < 0)
		hid_lost();
}

/* ================= drawing ================= */

static void color(cairo_t *c, uint32_t rgb, double a)
{
	cairo_set_source_rgba(c, (rgb >> 16 & 255) / 255., (rgb >> 8 & 255) / 255.,
			      (rgb & 255) / 255., a);
}

/* halign 0..1 within [x, x+w]; cy is the vertical centre */
static void text(cairo_t *c, const char *s, double px, int weight, double x, double w,
		 double halign, double cy)
{
	static PangoLayout *pl;
	if (!pl)
		pl = pango_cairo_create_layout(c);
	pango_cairo_update_layout(c, pl);
	PangoFontDescription *d = pango_font_description_from_string(FONT);
	pango_font_description_set_absolute_size(d, px * PANGO_SCALE);
	pango_font_description_set_weight(d, weight);
	pango_layout_set_font_description(pl, d);
	pango_font_description_free(d);
	pango_layout_set_text(pl, s, -1);
	int tw, th;
	pango_layout_get_pixel_size(pl, &tw, &th);
	cairo_move_to(c, x + (w - tw) * halign, cy - th / 2.);
	pango_cairo_show_layout(c, pl);
	cairo_new_path(c); /* or the next arc would be joined to the text */
}

static void rounded(cairo_t *c, double x, double y, double w, double h, double r)
{
	cairo_new_sub_path(c);
	cairo_arc(c, x + w - r, y + r, r, -M_PI / 2, 0);
	cairo_arc(c, x + w - r, y + h - r, r, 0, M_PI / 2);
	cairo_arc(c, x + r, y + h - r, r, M_PI / 2, M_PI);
	cairo_arc(c, x + r, y + r, r, M_PI, 3 * M_PI / 2);
	cairo_close_path(c);
}

/* Button hint: filled badge with the letter cut out in the key's colour. */
static void badge(cairo_t *c, const char *s, double x, double cy, uint32_t fg, uint32_t bg)
{
	bool wide = g_utf8_strlen(s, -1) > 1;
	double w = wide ? 23 : 17, h = wide ? 15 : 17;
	color(c, fg, 1);
	rounded(c, x, cy - h / 2, w, h, wide ? 4 : h / 2);
	cairo_fill(c);
	color(c, bg, 1);
	text(c, s, 11, PANGO_WEIGHT_BOLD, x, w, .5, cy);
}

static void icon_arrow(cairo_t *c, double cx, double cy, double angle, double r)
{
	cairo_save(c);
	cairo_translate(c, cx, cy);
	cairo_rotate(c, angle);
	cairo_move_to(c, r, 0);
	cairo_line_to(c, -r * .7, -r * .9);
	cairo_line_to(c, -r * .7, r * .9);
	cairo_close_path(c);
	cairo_fill(c);
	cairo_restore(c);
}

static void icon_emoji(cairo_t *c, double cx, double cy)
{
	cairo_set_line_width(c, 2);
	cairo_arc(c, cx, cy, 9, 0, 2 * M_PI);
	cairo_stroke(c);
	cairo_arc(c, cx - 3.3, cy - 2.5, 1.5, 0, 2 * M_PI);
	cairo_arc(c, cx + 3.3, cy - 2.5, 1.5, 0, 2 * M_PI);
	cairo_fill(c);
	cairo_arc(c, cx, cy + .8, 4.6, .15 * M_PI, .85 * M_PI);
	cairo_stroke(c);
}

/* What holding the globe of the desktop row offers. */
static void icon_choice(cairo_t *c, int n, double cx, double cy, double scale)
{
	cairo_save(c);
	cairo_translate(c, cx, cy);
	cairo_scale(c, scale, scale);
	if (!n) {
		icon_emoji(c, 0, 0);
	} else { /* a cogwheel */
		cairo_set_line_width(c, 3.4);
		for (int i = 0; i < 8; i++) {
			cairo_move_to(c, 6 * cos(i * M_PI / 4), 6 * sin(i * M_PI / 4));
			cairo_line_to(c, 10 * cos(i * M_PI / 4), 10 * sin(i * M_PI / 4));
		}
		cairo_stroke(c);
		cairo_set_line_width(c, 3.6);
		cairo_arc(c, 0, 0, 5.4, 0, 2 * M_PI);
		cairo_stroke(c);
	}
	cairo_restore(c);
}

static void icon_globe(cairo_t *c, double cx, double cy)
{
	cairo_set_line_width(c, 1.6);
	cairo_arc(c, cx, cy, 9, 0, 2 * M_PI);
	cairo_stroke(c);
	cairo_save(c);
	cairo_translate(c, cx, cy);
	cairo_scale(c, .45, 1);
	cairo_arc(c, 0, 0, 9, 0, 2 * M_PI);
	cairo_restore(c);
	cairo_stroke(c);
	cairo_move_to(c, cx - 9, cy);
	cairo_line_to(c, cx + 9, cy);
	cairo_stroke(c);
}

static void icon_hide(cairo_t *c, double cx, double cy)
{
	cairo_set_line_width(c, 1.8);
	rounded(c, cx - 11, cy - 8, 22, 12, 2);
	cairo_stroke(c);
	for (int i = 0; i < 4; i++)
		cairo_rectangle(c, cx - 7.8 + i * 4.4, cy - 5, 2, 2);
	cairo_rectangle(c, cx - 5, cy - .5, 10, 2);
	cairo_fill(c);
	icon_arrow(c, cx, cy + 8, M_PI / 2, 3);
}

/* What is printed on the buttons of the controller in use. */
enum { N_L2, N_R2, N_L3, N_X, N_Y, N_L1, N_R1 };
static const char *button(int n)
{
	static const char *names[][7] = {
		[KIND_DECK] = {"L2", "R2", "L3", "X", "Y", "L1", "R1"},
		[KIND_XBOX] = {"LT", "RT", "LS", "X", "Y", "LB", "RB"},
		[KIND_SONY] = {"L2", "R2", "L3", "□", "△", "L1", "R1"},
		[KIND_NINTENDO] = {"ZL", "ZR", "LS", "Y", "X", "L", "R"},
	};
	return names[pad_kind][n];
}

static bool key_pressed(const struct key *k)
{
	for (int i = 0; i < NSLOTS; i++)
		if (slots[i].down == k)
			return true;
	return false;
}

static void draw_key(cairo_t *c, struct key *k, int64_t now)
{
	double x = k->x + 2, y = k->y + 1, w = k->width - 3, h = CAP_H, cx = x + w / 2, cy = y + h / 2;
	uint32_t bg = k->type == CHAR || k->type == SPACE ? COL_KEY : COL_SPECIAL;
	uint32_t fg = COL_TEXT, glyph = COL_GLYPH;
	int weight = PANGO_WEIGHT_NORMAL;
	int tog = k->type == SHIFT_L || k->type == SHIFT_R ? shift : k->type == CAPS ? caps
		: k->type == ALTGR ? altgr : k->type == PASTE && fn ? 2 : 0;
	int m = mod_of(k);
	bool grip_on = m >= 0 && mod_grip[m];
	if (m >= 0 && (is_mod(k) || grip_on))
		tog = mods[m] | (grip_on ? 2 : 0);
	bool esc = k->type == TAB && esc_grip;
	if (esc)
		tog = 2;
	bool hot = slots[S_LEFT].hover == k || slots[S_RIGHT].hover == k || slots[S_POINTER].hover == k ||
		   (k == focus && by_dpad);

	if (tog & 6) {
		bg = COL_ACCENT;
		fg = glyph = look.on_accent;
		weight = PANGO_WEIGHT_BOLD;
	} else if (tog & 1) {
		bg = COL_PANEL;
		fg = COL_ACCENT;
		weight = PANGO_WEIGHT_BOLD;
	}
	if (hot) {
		bg = look.hot;
		fg = glyph = COL_KEY;
	}
	if (key_pressed(k) || now - k->flash < 90) {
		bg = COL_ACCENT;
		fg = glyph = look.on_accent;
	}
	color(c, bg, 1);
	cairo_rectangle(c, x, y, w, h);
	cairo_fill(c);
	color(c, fg, 1);

	bool l_free = !slots[S_LEFT].active || !cfg.trigger_click;
	bool r_free = !slots[S_RIGHT].active || !cfg.trigger_click;
	double low = y + h - 14, bl = y + h - 12;
	/* What holding a key does, and the back button for the same: small, bottom right, where
	 * other keys have their AltGr character. The top of a key is for Shift, as in Steam. */
	const char *back = m == CTRL ? "L4" : m == ALT ? "R4" : m == SUPER ? "L5" : k->type == TAB ? "R5" : NULL;
	double z = 1 / zoom(); /* our small hints stay small, to leave Steam's labels their room */
	double hint = y + h - 8 * z, hint_w = w - 4 * z;
	bool has_back = back && cfg.grips && pad_kind == KIND_DECK;
	if (has_back && k->type != MODIFIER && !(k->type == PASTE && is_fn())) {
		color(c, tog || hot ? fg : glyph, 1);
		rounded(c, x + w - 18 * z, hint - 5.5 * z, 15 * z, 11 * z, 3 * z);
		cairo_fill(c);
		color(c, bg, 1);
		text(c, back, 8 * z, PANGO_WEIGHT_BOLD, x + w - 18 * z, 15 * z, .5, hint);
		hint_w = w - 21 * z;
	}
	color(c, fg, 1);
	if (k->type != MODIFIER && (esc || (m >= 0 && (is_mod(k) || grip_on)))) {
		text(c, esc ? "Esc" : mod_name[m], 12, weight, x, w, .5, cy);
		return;
	}
	if ((m >= 0 && k->type != MODIFIER && !(k->type == PASTE && is_fn())) || (k->type == TAB && !fn)) { /* when held */
		color(c, fg, look.faint);
		text(c, m >= 0 ? mod_name[m] : "Esc", 9 * z, weight, x, hint_w, 1, hint);
		color(c, fg, 1);
	}
	switch (k->type) {
	case CHAR: {
		if (fn) {
			int f = fn_find(k);
			if (f >= 0)
				text(c, fn_keys[f].name, 12, weight, x, w, .5, cy);
			break;
		}
		char main[16], alt[16], ag[16];
		key_label(k->code, shift, caps, altgr, main, sizeof main);
		if (is_letter(k->code) || altgr || shift) {
			text(c, main, 18, weight, x, w, .5, cy);
		} else {
			text(c, main, 18, weight, x, w, .5, cy + 7);
			key_label(k->code, true, caps, false, alt, sizeof alt);
			color(c, fg, look.faint);
			text(c, alt, 14, weight, x, w, .5, y + 11);
		}
		if (have_altgr && !altgr && key_label(k->code, shift, caps, true, ag, sizeof ag) &&
		    strcmp(ag, main)) {
			color(c, fg, look.faint);
			text(c, ag, 9, weight, x, w - 4, 1, y + h - 9);
		}
		break;
	}
	case TAB:
		text(c, "Tab", 12, weight, x + 8, w - 16, 0, low);
		break;
	case CAPS:
		text(c, "Caps", 12, weight, x + 8, w - 16, 0, low);
		badge(c, button(N_L3), x + w - 29, bl, tog || hot ? fg : glyph, bg);
		break;
	case SHIFT_L:
		text(c, "Shift", 12, weight, x + 8, w - 16, 0, low);
		if (l_free)
			badge(c, button(N_L2), x + w - 29, bl, tog || hot ? fg : glyph, bg);
		break;
	case SHIFT_R:
		text(c, "Shift", 12, weight, x + 8, w - 16, 1, low);
		if (l_free)
			badge(c, button(N_L2), x + 6, bl, tog || hot ? fg : glyph, bg);
		break;
	case BACKSPACE:
		text(c, "Backspace", 12, weight, x + 8, w - 16, 1, low);
		badge(c, button(N_X), x + 6, bl, glyph, bg);
		break;
	case ENTER:
		text(c, "Enter", 12, PANGO_WEIGHT_MEDIUM, x + 8, w - 16, 1, low);
		if (r_free)
			badge(c, button(N_R2), x + 6, bl, glyph, bg);
		break;
	case SPACE:
		badge(c, button(N_Y), x + 6, bl, glyph, bg);
		if (layout_name()) {
			color(c, fg, look.faint);
			text(c, layout_name(), 12, weight, x + 40, w - 80, .5, cy);
		}
		break;
	case ALTGR:
		text(c, "AltGr", 12, weight, x, w, .5, cy);
		break;
	case PASTE:
		text(c, is_fn() ? "Fn" : "Paste", 12, weight, x, w, .5, fn || shift ? cy : cy + 5);
		if (!fn && !shift) {
			color(c, fg, look.faint);
			text(c, cfg.desktop ? "Paste" : "Fn", 11, weight, x, w, .5, y + 8);
		}
		break;
	case EMOJI:
		icon_emoji(c, cx, cy);
		break;
	case MODIFIER:
		text(c, mod_name[m], 12, weight, x + 8, w - 16, 0, low);
		if (has_back)
			badge(c, back, x + w - 29, bl, tog || hot ? fg : glyph, bg);
		break;
	case GLOBE:
		if (shift) {
			text(c, "Settings", 12, weight, x, w, .5, cy);
			break;
		}
		icon_globe(c, cx, cy);
		color(c, fg, look.faint);
		if (cfg.desktop) {
			icon_choice(c, 0, x + w - 21 * z, hint, .55 * z);
			icon_choice(c, 1, x + w - 8 * z, hint, .55 * z);
			break;
		}
		text(c, "Settings", 9 * z, weight, x, w, .5, y + 6);
		break;
	case ARROW_LEFT: case ARROW_RIGHT: {
		if (fn && k->type == ARROW_RIGHT) {
			text(c, "Menu", 12, weight, x, w, .5, cy);
			break;
		}
		double side = k->type == ARROW_LEFT ? M_PI : 0;
		double vert = k->type == ARROW_LEFT ? -M_PI / 2 : M_PI / 2;
		icon_arrow(c, cx, shift ? cy : cy + 7, shift ? vert : side, 7);
		if (!shift) {
			color(c, fg, look.faint);
			icon_arrow(c, cx, y + 10, vert, 5);
		}
		break;
	}
	case CLOSE:
		if (shift) {
			text(c, "Move", 12, weight, x, w, .5, cy);
		} else {
			icon_hide(c, cx, cy + 6);
			color(c, fg, look.faint);
			text(c, "Move", 11, weight, x, w, .5, y + 8);
		}
		break;
	}
}

/* The keys, in the colors of "look". */
static void draw_board(cairo_t *c, int64_t now)
{
	color(c, COL_PANEL, 1);
	cairo_paint(c);

	for (int i = 0; i < NKEYS; i++)
		if (shown(&keys[i]))
			draw_key(c, &keys[i], now);

	/* The white pulse that spreads out from a key as it is pressed. */
	for (int i = 0; i < NKEYS; i++) {
		struct key *k = &keys[i];
		double t = (now - k->flash) / (double)FLASH;
		if (!shown(k) || !k->flash || t >= 1)
			continue;
		double s = 1 + t / 2, w = (k->width - 3) * s, h = CAP_H * s;
		color(c, look.hot, .3 * (1 - t));
		rounded(c, k->x + 2 + (k->width - 3 - w) / 2, k->y + 1 + (CAP_H - h) / 2, w, h, 6);
		cairo_fill(c);
		dirty = true;
	}
}

/* The right hand's theme over the left one's. Each key belongs to one stick, so there the
 * border is clear. The trackpads overlap in the middle, where the themes fade into each other. */
static void draw_right(cairo_t *c, int64_t now)
{
	bool fade_all = pad_kind == KIND_DECK || !cfg.sticks;
	double near = panel_w * .42; /* nothing of the right hand begins before */
	cairo_save(c);
	cairo_rectangle(c, near, 0, panel_w - near, PANEL_H + 1);
	cairo_clip(c);
	cairo_push_group(c);
	look = looks[1];
	draw_board(c, now);
	cairo_pattern_t *right = cairo_pop_group(c);
	cairo_pattern_t *fade = cairo_pattern_create_linear(panel_w * .45, 0, panel_w * .55, 0);
	cairo_pattern_add_color_stop_rgba(fade, 0, 0, 0, 0, 0);
	cairo_pattern_add_color_stop_rgba(fade, 1, 0, 0, 0, 1);
	cairo_set_antialias(c, CAIRO_ANTIALIAS_NONE); /* no seams between the rows */
	for (int r = 0; r < ROWS; r++) {
		bool soft = fade_all || r == ROWS - 1; /* the space bar is for both */
		double from = soft ? near : panel_w, y = r ? 2 + r * ROW_H : 0;
		double end = r == ROWS - 1 ? PANEL_H + 1 : 2 + (r + 1) * ROW_H;
		for (int i = row_start[r]; i < row_start[r + 1]; i++)
			if (shown(&keys[i]) && !soft && !left_hand(&keys[i]))
				from = fmin(from, keys[i].x);
		cairo_save(c);
		cairo_rectangle(c, from, y, panel_w - from, end - y);
		cairo_clip(c);
		cairo_set_source(c, right);
		if (soft)
			cairo_mask(c, fade);
		else
			cairo_paint(c);
		cairo_restore(c);
	}
	cairo_pattern_destroy(right);
	cairo_pattern_destroy(fade);
	cairo_restore(c);
}

static void draw(cairo_t *c)
{
	int64_t now = now_ms();
	struct look was = look;
	cairo_set_operator(c, CAIRO_OPERATOR_SOURCE);
	cairo_set_source_rgba(c, 0, 0, 0, 0);
	cairo_paint(c);
	cairo_set_operator(c, CAIRO_OPERATOR_OVER);
	cairo_translate(c, panel_x, 0);
	cairo_rectangle(c, 0, 0, panel_w, PANEL_H + 1); /* the last pixel row may be half a unit */
	cairo_clip(c);
	look = looks[0];
	if (cfg.theme[0] == cfg.theme[1]) {
		draw_board(c, now);
	} else {
		cairo_save(c);
		cairo_rectangle(c, 0, 0, panel_w * .58, PANEL_H + 1);
		cairo_clip(c);
		draw_board(c, now);
		cairo_restore(c);
		draw_right(c, now);
	}

	for (int i = 0; i < NSLOTS; i++) {
		struct slot *s = &slots[i];
		look = looks[s->ext_x + s->nvar * s->ext_w / 2. > panel_w / 2];
		for (int v = 0; v < s->nvar; v++) {
			bool sel = v == s->sel;
			color(c, sel ? look.hot : COL_ACCENT, 1);
			cairo_rectangle(c, s->ext_x + v * s->ext_w, s->ext_y, s->ext_w, CAP_H);
			cairo_fill(c);
			color(c, sel ? COL_KEY : look.on_accent, 1);
			if (s->down && s->down->type == GLOBE) {
				icon_choice(c, v, s->ext_x + (v + .5) * s->ext_w, s->ext_y + CAP_H / 2., 1);
				continue;
			}
			text(c, s->var[v].text, 18, PANGO_WEIGHT_NORMAL, s->ext_x + v * EXT_W, EXT_W,
			     .5, s->ext_y + CAP_H / 2.);
		}
	}

	for (int i = S_LEFT; i <= S_RIGHT; i++) {
		struct slot *s = &slots[i];
		if (!s->active)
			continue;
		double lo = i == S_LEFT ? 0 : panel_w * .45, hi = lo + panel_w * .55;
		double r = CURSOR / 2., f = s->down ? .8 : 1;
		double x = fmax(lo + r, fmin(s->x, hi - r)), y = fmax(r, fmin(s->y, PANEL_H - r));
		cairo_push_group(c);
		cairo_arc(c, x, y, 10 * f, 0, 2 * M_PI);
		color(c, looks[i == S_RIGHT].accent, 1);
		cairo_fill_preserve(c);
		color(c, 0, 1);
		cairo_set_line_width(c, 3 * f);
		cairo_stroke(c);
		cairo_pop_group_to_source(c);
		cairo_paint_with_alpha(c, .5);
	}
	look = was;
}

/* ================= surface ================= */

static void buffer_free(void *data, struct wl_buffer *b)
{
	(void)b;
	((struct buffer *)data)->busy = false;
}
static const struct wl_buffer_listener buffer_listener = {buffer_free};

static void buffer_drop(struct buffer *b)
{
	if (b->wl) {
		wl_buffer_destroy(b->wl);
		munmap(b->map, b->size);
	}
	*b = (struct buffer){0};
}

static struct buffer *buffer_get(int w, int h)
{
	for (int i = 0; i < 3; i++) {
		struct buffer *b = &buffers[i];
		if (b->busy)
			continue;
		if (b->wl && b->w == w && b->h == h)
			return b;
		buffer_drop(b);
		size_t size = (size_t)w * h * 4;
		int fd = memfd_create("thumbdeck", MFD_CLOEXEC);
		if (fd < 0 || ftruncate(fd, size) < 0)
			return NULL;
		void *map = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		if (map == MAP_FAILED) {
			close(fd);
			return NULL;
		}
		struct wl_shm_pool *p = wl_shm_create_pool(shm, fd, size);
		*b = (struct buffer){wl_shm_pool_create_buffer(p, 0, w, h, w * 4, WL_SHM_FORMAT_ARGB8888),
				     map, size, w, h, false};
		wl_shm_pool_destroy(p);
		close(fd);
		wl_buffer_add_listener(b->wl, &buffer_listener, b);
		return b;
	}
	return NULL;
}

static void frame_done(void *d, struct wl_callback *cb, uint32_t t)
{
	(void)d, (void)t;
	wl_callback_destroy(cb);
	frame_cb = NULL;
}
static const struct wl_callback_listener frame_listener = {frame_done};

static void render(void)
{
	if (!surface || !configured || frame_cb || !dirty)
		return;
	int s = viewport ? scale120 : 120;
	int w = (surf_w * s + 60) / 120, h = (panel_h() * s + 60) / 120;
	struct buffer *b = buffer_get(w, h);
	if (!b)
		return;
	dirty = false; /* draw() sets it again while something is animating */
	layout();
	cairo_surface_t *cs = cairo_image_surface_create_for_data(b->map, CAIRO_FORMAT_ARGB32, w, h, w * 4);
	cairo_t *c = cairo_create(cs);
	cairo_scale(c, w * zoom() / surf_w, h * zoom() / panel_h());
	draw(c);
	cairo_destroy(c);
	cairo_surface_destroy(cs);
	if (viewport)
		wp_viewport_set_destination(viewport, surf_w, panel_h());
	wl_surface_attach(surface, b->wl, 0, 0);
	wl_surface_damage_buffer(surface, 0, 0, w, h);
	frame_cb = wl_surface_frame(surface);
	wl_callback_add_listener(frame_cb, &frame_listener, NULL);
	b->busy = true;
	wl_surface_commit(surface);
}

static void layer_configure(void *d, struct zwlr_layer_surface_v1 *l, uint32_t serial, uint32_t w, uint32_t h)
{
	(void)d, (void)h;
	zwlr_layer_surface_v1_ack_configure(l, serial);
	surf_w = w ? w : PANEL_MAX_W;
	panel_w = (surf_w < PANEL_MAX_W ? surf_w : PANEL_MAX_W) / zoom();
	panel_x = floor((surf_w - panel_w * zoom()) / 2) / zoom();
	/* On wide monitors the sides are see-through; let clicks pass there. */
	struct wl_region *r = wl_compositor_create_region(compositor);
	wl_region_add(r, panel_x * zoom(), 0, panel_w * zoom(), panel_h());
	wl_surface_set_input_region(surface, r);
	wl_region_destroy(r);
	configured = dirty = true;
	layout();
}
static void layer_closed(void *d, struct zwlr_layer_surface_v1 *l)
{
	(void)d, (void)l;
	hide();
}
static const struct zwlr_layer_surface_v1_listener layer_listener = {layer_configure, layer_closed};

static void preferred_scale(void *d, struct wp_fractional_scale_v1 *f, uint32_t s)
{
	(void)d, (void)f;
	scale120 = s;
	dirty = true;
}
static const struct wp_fractional_scale_v1_listener frac_listener = {preferred_scale};

/* Remove what the keyboard is drawn on. */
static void surface_destroy(void)
{
	if (!surface)
		return;
	if (frame_cb)
		wl_callback_destroy(frame_cb);
	if (frac)
		wp_fractional_scale_v1_destroy(frac);
	if (viewport)
		wp_viewport_destroy(viewport);
	if (layer)
		zwlr_layer_surface_v1_destroy(layer);
	if (surface != panel_surface)
		wl_surface_destroy(surface);
	frame_cb = NULL, frac = NULL, viewport = NULL, layer = NULL, surface = NULL;
	for (int i = 0; i < 3; i++)
		buffer_drop(&buffers[i]);
}

static void panel_destroy(void)
{
	surface_destroy();
	if (!panel)
		return;
	if (panel_cb)
		wl_callback_destroy(panel_cb);
	zwp_input_panel_surface_v1_destroy(panel);
	wl_surface_destroy(panel_surface);
	panel = NULL, panel_surface = NULL, panel_cb = NULL;
}

static struct wl_buffer *blank_buffer(void)
{
	static struct wl_buffer *blank;
	if (!blank) {
		int fd = memfd_create("thumbdeck", MFD_CLOEXEC);
		if (fd < 0 || ftruncate(fd, 4) < 0)
			return NULL;
		struct wl_shm_pool *p = wl_shm_create_pool(shm, fd, 4);
		blank = wl_shm_pool_create_buffer(p, 0, 1, 1, 4, WL_SHM_FORMAT_ARGB8888);
		wl_shm_pool_destroy(p);
		close(fd);
	}
	return blank;
}

/* The shield: invisible, over the whole screen. While a thumb types on a trackpad, Steam may
 * still move the mouse with it, or click. The shield catches that, so nothing below notices.
 * Without a thumb it lets everything through. */
static struct shield {
	struct wl_surface *surface;
	struct zwlr_layer_surface_v1 *layer;
	struct wp_viewport *viewport;
	bool ready;
	double w, h;
} shields[8];
/* It also hides the cursor, which only works right below it. So once the thumbs are gone
 * a tiny spot stays under the cursor, until a real mouse moves: taps go through elsewhere. */
static enum { SH_OFF, SH_ALL, SH_SPOT } sh_mode;
static struct shield *sh_at;	/* where the cursor is */
static double sh_x, sh_y;
static int64_t sh_due, sh_latest;	/* when SH_ALL shrinks; 0 = not while a thumb is down */

static struct shield *shield_of(struct wl_surface *s)
{
	for (int i = 0; s && i < 8; i++)
		if (shields[i].surface == s)
			return &shields[i];
	return NULL;
}

static void shield_input(struct shield *s)
{
	struct wl_region *r = sh_mode == SH_ALL ? NULL : wl_compositor_create_region(compositor);
	if (sh_mode == SH_SPOT && s == sh_at)
		wl_region_add(r, (int)sh_x - 2, (int)sh_y - 2, 5, 5);
	wl_surface_set_input_region(s->surface, r);
	if (r)
		wl_region_destroy(r);
	wl_surface_commit(s->surface);
}

static void shield_set(int mode)
{
	sh_mode = mode;
	for (int i = 0; i < 8; i++)
		if (shields[i].ready)
			shield_input(&shields[i]);
}

/* Cover everything: while a thumb types next to Steam, or just long enough to catch the cursor. */
static void shield(bool thumb, int ms)
{
	int64_t now = now_ms();
	sh_due = thumb ? 0 : now + ms;
	sh_latest = now + 800;
	mouse_used = false;
	if (sh_mode != SH_ALL)
		shield_set(SH_ALL);
}

static void shield_tick(int64_t now)
{
	if (sh_mode == SH_ALL && sh_due && now >= sh_due)
		shield_set(sh_at ? SH_SPOT : SH_OFF);
}

static void shield_pointer(struct shield *s, double x, double y)
{
	if (sh_mode == SH_SPOT) {
		if (s == sh_at && hypot(x - sh_x, y - sh_y) < 2)
			return;
		mouse_used = true;
		shield_set(SH_OFF);
	} else if (sh_mode == SH_ALL && sh_due) { /* Steam's mouse rolls on for a moment */
		sh_due = fmin(now_ms() + 100, sh_latest);
	}
	sh_at = s;
	sh_x = x;
	sh_y = y;
}

static void shield_left(void)
{
	if (sh_mode == SH_SPOT) {
		mouse_used = true;
		shield_set(SH_OFF);
	}
	sh_at = NULL;
}

static void shield_destroy(struct shield *s)
{
	if (!s->surface)
		return;
	if (sh_at == s)
		sh_at = NULL;
	if (held_on == s->surface)
		held_on = NULL;
	wp_viewport_destroy(s->viewport);
	zwlr_layer_surface_v1_destroy(s->layer);
	wl_surface_destroy(s->surface);
	*s = (struct shield){0};
}

static void shield_configure(void *d, struct zwlr_layer_surface_v1 *l, uint32_t serial, uint32_t w, uint32_t h)
{
	struct shield *s = d;
	zwlr_layer_surface_v1_ack_configure(l, serial);
	if (!w || !h)
		return;
	wp_viewport_set_destination(s->viewport, w, h);
	wl_surface_attach(s->surface, blank_buffer(), 0, 0);
	wl_surface_damage_buffer(s->surface, 0, 0, 1, 1);
	s->ready = true;
	s->w = w, s->h = h;
	shield_input(s);
}
static void shield_closed(void *d, struct zwlr_layer_surface_v1 *l) { (void)l; shield_destroy(d); }
static const struct zwlr_layer_surface_v1_listener shield_listener = {shield_configure, shield_closed};

static void shield_open(void)
{
	if (!viewporter || !blank_buffer())
		return;
	for (int i = 0; i < 8; i++) {
		struct shield *s = &shields[i];
		if (!outputs[i].wl || s->surface)
			continue;
		s->surface = wl_compositor_create_surface(compositor);
		s->viewport = wp_viewporter_get_viewport(viewporter, s->surface);
		s->layer = zwlr_layer_shell_v1_get_layer_surface(layer_shell, s->surface, outputs[i].wl,
								ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "thumbdeck-shield");
		zwlr_layer_surface_v1_add_listener(s->layer, &shield_listener, s);
		zwlr_layer_surface_v1_set_anchor(s->layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
						 ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
		zwlr_layer_surface_v1_set_exclusive_zone(s->layer, -1);
		zwlr_layer_surface_v1_set_keyboard_interactivity(s->layer, 0);
		wl_surface_commit(s->surface);
	}
}

static void shield_close(void)
{
	for (int i = 0; i < 8; i++)
		shield_destroy(&shields[i]);
	sh_mode = SH_OFF;
	mouse_used = false;
}

/* The keyboard is on screen: take the controller. */
static void now_visible(void)
{
	visible = true;
	for (int i = 0; i < 2; i++)
		if (cfg.theme[i] == SYSTEM_LOOK) /* KDE's colors may have changed */
			theme_use(i, SYSTEM_LOOK);
	shield_open();
	shown_at = now_ms();
	focus = &keys[33];
	by_dpad = false;
	ignore_buttons = deck.buttons;
	releasing = false;
	if (steam_running && !hushed)
		hush_wanted = true;
	if (hush_wanted && !(held_now & B(BI_STEAM)))
		hush(true);
	if (hid >= 0) {
		deck_grab(hid);
		grabbed = true;
		grab_time = now_ms();
	}
}

static void surface_scaling(void)
{
	if (viewporter && scale_mgr) {
		viewport = wp_viewporter_get_viewport(viewporter, surface);
		frac = wp_fractional_scale_manager_v1_get_fractional_scale(scale_mgr, surface);
		wp_fractional_scale_v1_add_listener(frac, &frac_listener, NULL);
	}
}

/* Overlay: we place the keyboard ourselves, on top of whatever is there. */
static void overlay_create(void)
{
	ask_layouts();
	configured = false;
	surface = wl_compositor_create_surface(compositor);
	surface_scaling();
	layer = zwlr_layer_shell_v1_get_layer_surface(layer_shell, surface, NULL,
						      ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "thumbdeck");
	zwlr_layer_surface_v1_add_listener(layer, &layer_listener, NULL);
	zwlr_layer_surface_v1_set_size(layer, 0, panel_h());
	zwlr_layer_surface_v1_set_anchor(layer,
		(cfg.top ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
	zwlr_layer_surface_v1_set_exclusive_zone(layer, cfg.cover_panel ? -1 : 0);
	zwlr_layer_surface_v1_set_keyboard_interactivity(layer, 0); /* never steal focus */
	wl_surface_commit(surface);
}

/* On the lock screen KDE draws its own keyboard panel, but no overlay: that would take the
 * controls and type into the password without being seen. */
static bool locked;
static int lock_changed(sd_bus_message *m, void *d, sd_bus_error *e)
{
	(void)d, (void)e;
	int on = 0;
	locked = sd_bus_message_read(m, "b", &on) >= 0 && on;
	if (locked)
		hide();
	return 0;
}

/* Open as an overlay: works anywhere, with or without a text field. */
static void show(void)
{
	if (visible || stay_away() || steam_keyboard)
		return;
	if (locked) { /* works from Plasma 6.8; before that, tap the password field */
		if (bus)
			sd_bus_call_method_async(bus, NULL, "org.kde.KWin", "/VirtualKeyboard", "org.kde.kwin.VirtualKeyboard",
						 "forceActivate", NULL, NULL, "");
		return;
	}
	panel_destroy(); /* one KWin chose not to show */
	overlay_create();
	now_visible();
	shield(false, 300); /* after a tap KDE has hidden the cursor itself, but nobody tapped */
}

static void now_hidden(void);
static void hide(void)
{
	panel_destroy();
	field_gone = 0;
	now_hidden();
}

/* Let go of everything that is held and give the controller back. */
static void now_hidden(void)
{
	if (!visible)
		return;
	visible = hush_wanted = false;
	shield_close();
	force_store();
	if (caps)
		toggle_caps();
	memset(mods, 0, sizeof mods);
	grips(0);
	fn = false;
	shift = altgr = 0;
	x_due = nav_due = 0;
	nav_dir = 0;
	memset(slots, 0, sizeof slots);
	for (int i = 0; i < NKEYS; i++)
		keys[i].flash = 0;
	if (grabbed || pads_taken || hushed) {
		releasing = true;
		release_time = now_ms() + 3000;
	}
}

/* Draw the keyboard on KWin's panel (windows make room for it). */
static void panel_fill(void)
{
	ask_layouts();
	surf_w = PANEL_MAX_W;
	for (size_t i = 0; i < sizeof outputs / sizeof *outputs; i++)
		if (outputs[i].w > 0 && outputs[i].w < surf_w)
			surf_w = outputs[i].w;
	surface = panel_surface;
	surface_scaling();
	struct wl_region *r = wl_compositor_create_region(compositor);
	wl_region_add(r, 0, 0, surf_w, panel_h());
	wl_surface_set_input_region(surface, r);
	wl_region_destroy(r);
	panel_w = surf_w / zoom();
	panel_x = 0;
	configured = dirty = true;
	layout();
}

/* Leave KWin's panel empty: windows get their space back, but it stays open. */
static void panel_park(void)
{
	struct wl_buffer *blank = blank_buffer();
	if (!blank)
		return;
	struct wl_region *r = wl_compositor_create_region(compositor);
	wl_surface_set_input_region(panel_surface, r);
	wl_region_destroy(r);
	wl_surface_attach(panel_surface, blank, 0, 0);
	wl_surface_damage_buffer(panel_surface, 0, 0, 1, 1);
	wl_surface_commit(panel_surface);
}

/* At the same or another place, in the same or another size. */
static void reopen(void)
{
	struct key *at = focus;
	bool lit = by_dpad;
	now_hidden();
	surface_destroy();
	if (panel && !cfg.top) {
		panel_fill();
	} else {
		if (panel)
			panel_park();
		overlay_create();
	}
	now_visible();
	focus = at;
	by_dpad = lit;
}

static void move_panel(void)
{
	cfg.top = !cfg.top;
	reopen();
}

/* ================= KDE virtual keyboard ================= */

static void panel_shown(void)
{
	if (!surface) /* parked: KWin only places keyboards at the bottom */
		overlay_create();
	now_visible();
}

/* Only asynchronous calls here: KWin waits for us when it stops us. */
static int visible_reply(sd_bus_message *m, void *no, sd_bus_error *e)
{
	(void)e;
	int on = 0;
	if (!panel || (uintptr_t)no != panel_no)
		return 0;
	if (sd_bus_message_is_method_error(m, NULL) || sd_bus_message_read(m, "v", "b", &on) < 0)
		on = true; /* cannot tell, but it was drawn */
	if (on && !visible && !stay_away() && !steam_keyboard)
		panel_shown();
	if (on && im_ctx)
		field_gone = 0;
	else if (!on && visible)
		field_gone = now_ms() + FIELD_CHANGE;
	return 0;
}

static void ask_visible(void)
{
	if (!bus || sd_bus_call_method_async(bus, NULL, "org.kde.KWin", "/VirtualKeyboard",
			"org.freedesktop.DBus.Properties", "Get", visible_reply, (void *)panel_no,
			"ss", "org.kde.kwin.VirtualKeyboard", "visible") < 0)
		if (!visible)
			panel_shown();
}

static int visible_changed(sd_bus_message *m, void *d, sd_bus_error *e)
{
	(void)m, (void)d, (void)e;
	if (panel)
		ask_visible();
	return 0;
}

/* KWin only asks for the next frame of a window it really draws. */
static void panel_drawn(void *d, struct wl_callback *cb, uint32_t t)
{
	(void)d, (void)t;
	wl_callback_destroy(cb);
	panel_cb = NULL;
	if (!visible)
		ask_visible();
}
static const struct wl_callback_listener panel_cb_listener = {panel_drawn};

/* KDE's Overview (a corner of the screen opens it) moves the focus away from a text field
 * and back again. KWin may then ask for the keyboard, once in a shrunken desktop and once
 * more afterwards, though nobody touched the field. KWin sends no signal about it, so this
 * asks when the focus moves, and goes on asking while the Overview is open. */
static int64_t overview_at, overview_due;	/* last seen open; when to look again */
static void field_open(void);
static int overview_reply(sd_bus_message *m, void *opening, sd_bus_error *e)
{
	(void)e;
	const char *name;
	bool open = false;
	if (!sd_bus_message_is_method_error(m, NULL) && sd_bus_message_enter_container(m, 'v', "as") > 0 &&
	    sd_bus_message_enter_container(m, 'a', "s") > 0)
		while (sd_bus_message_read(m, "s", &name) > 0)
			open |= !strcmp(name, "overview") || !strcmp(name, "windowview");
	int64_t now = now_ms();
	overview_due = open ? now + OVERVIEW_LOOK : 0;
	if (open)
		overview_at = now;
	if (open && panel)
		hide();
	else if (opening && (!overview_at || now > overview_at + OVERVIEW_AFTER))
		field_open();
	return 0;
}

static bool ask_overview(bool opening)
{
	const char *t = getenv("THUMBDECK_TEST_EFFECTS");
	return bus && sd_bus_call_method_async(bus, NULL, t ? t : "org.kde.KWin", "/Effects",
			"org.freedesktop.DBus.Properties", "Get", overview_reply, opening ? &overview_at : NULL,
			"ss", "org.kde.kwin.Effects", "activeEffects") >= 0;
}

/* A text field wants input. KWin repeats this when it is tapped again. */
static void field_ready(void)
{
	field_gone = 0;
	if (!surface && !panel && !ask_overview(true))
		field_open();
}

static void field_open(void)
{
	if (!im_ctx || surface || panel || stay_away() || steam_keyboard)
		return;
	struct output *o = outputs;
	while (o < outputs + sizeof outputs / sizeof *outputs && !o->wl)
		o++;
	if (o == outputs + sizeof outputs / sizeof *outputs)
		return;
	panel_no++;
	panel_surface = wl_compositor_create_surface(compositor);
	panel = zwp_input_panel_v1_get_input_panel_surface(im_panel, panel_surface);
	zwp_input_panel_surface_v1_set_toplevel(panel, o->wl, ZWP_INPUT_PANEL_SURFACE_V1_POSITION_CENTER_BOTTOM);
	panel_cb = wl_surface_frame(panel_surface);
	wl_callback_add_listener(panel_cb, &panel_cb_listener, NULL);
	if (cfg.top)
		panel_park();
	else
		panel_fill();
}

static void c_text(void *d, struct zwp_input_method_context_v1 *c, const char *t, uint32_t cur, uint32_t a)
{ (void)d, (void)c, (void)t, (void)cur, (void)a; }
static void c_reset(void *d, struct zwp_input_method_context_v1 *c) { (void)d, (void)c; }
static void c_type(void *d, struct zwp_input_method_context_v1 *c, uint32_t hint, uint32_t purpose)
{
	(void)d, (void)hint, (void)purpose;
	if (c == im_ctx)
		field_ready();
}
static void c_action(void *d, struct zwp_input_method_context_v1 *c, uint32_t b, uint32_t i)
{ (void)d, (void)c, (void)b, (void)i; }
static void c_commit(void *d, struct zwp_input_method_context_v1 *c, uint32_t s)
{
	(void)d, (void)c;
	im_serial = s;
}
static void c_lang(void *d, struct zwp_input_method_context_v1 *c, const char *l) { (void)d, (void)c, (void)l; }
static const struct zwp_input_method_context_v1_listener ctx_listener = {
	c_text, c_reset, c_type, c_action, c_commit, c_lang};

static void im_activate(void *d, struct zwp_input_method_v1 *m, struct zwp_input_method_context_v1 *c)
{
	(void)d, (void)m;
	im_ctx = c;
	zwp_input_method_context_v1_add_listener(c, &ctx_listener, NULL);
	ask_overview(false);
}
static void im_deactivate(void *d, struct zwp_input_method_v1 *m, struct zwp_input_method_context_v1 *c)
{
	(void)d, (void)m;
	if (c == im_ctx) {
		im_ctx = NULL;
		if (panel) /* wait a moment: Tab goes straight to the next field */
			field_gone = now_ms() + FIELD_CHANGE;
		ask_overview(false);
	}
	if (c)
		zwp_input_method_context_v1_destroy(c);
}
static const struct zwp_input_method_v1_listener im_listener = {im_activate, im_deactivate};

static void xo_pos(void *d, struct zxdg_output_v1 *o, int32_t x, int32_t y) { (void)d, (void)o, (void)x, (void)y; }
static void xo_size(void *d, struct zxdg_output_v1 *o, int32_t w, int32_t h)
{
	(void)o, (void)h;
	((struct output *)d)->w = w;
}
static void xo_done(void *d, struct zxdg_output_v1 *o) { (void)d, (void)o; }
static const struct zxdg_output_v1_listener xo_listener = {.logical_position = xo_pos, .logical_size = xo_size,
							   .done = xo_done};

static void im_start(void)
{
	zwp_input_method_v1_add_listener(im, &im_listener, NULL);
	if (bus)
		sd_bus_match_signal_async(bus, NULL, NULL, "/VirtualKeyboard", "org.kde.kwin.VirtualKeyboard",
					  "visibleChanged", visible_changed, NULL, NULL);
}

/* ================= touch, mouse, keymap ================= */

static struct slot *touch_slot(int id)
{
	for (int i = S_TOUCH; i < NSLOTS; i++)
		if (slots[i].active && slots[i].touch_id == id)
			return &slots[i];
	return NULL;
}
static void t_down(void *d, struct wl_touch *t, uint32_t se, uint32_t ti, struct wl_surface *sf,
		   int32_t id, wl_fixed_t x, wl_fixed_t y)
{
	(void)d, (void)t, (void)se, (void)ti;
	if (shield_of(sf) && !thumbs)
		shield_set(SH_OFF);
	if (!surface || sf != surface)
		return;
	for (int i = S_TOUCH; i < NSLOTS; i++)
		if (!slots[i].active) {
			slots[i].active = true;
			slots[i].touch_id = id;
			slot_move(&slots[i], wl_fixed_to_double(x) / zoom() - panel_x, wl_fixed_to_double(y) / zoom());
			slot_down(&slots[i], slots[i].hover);
			return;
		}
}
static void t_up(void *d, struct wl_touch *t, uint32_t se, uint32_t ti, int32_t id)
{
	(void)d, (void)t, (void)se, (void)ti;
	struct slot *s = touch_slot(id);
	if (!s)
		return;
	slot_up(s);
	s->active = false;
	s->hover = NULL;
}
static void t_motion(void *d, struct wl_touch *t, uint32_t ti, int32_t id, wl_fixed_t x, wl_fixed_t y)
{
	(void)d, (void)t, (void)ti;
	struct slot *s = touch_slot(id);
	if (s)
		slot_move(s, wl_fixed_to_double(x) / zoom() - panel_x, wl_fixed_to_double(y) / zoom());
}
static void t_frame(void *d, struct wl_touch *t) { (void)d, (void)t; }
static void t_cancel(void *d, struct wl_touch *t)
{
	(void)d, (void)t;
	for (int i = S_TOUCH; i < NSLOTS; i++)
		slot_drop(&slots[i]);
}
static void t_shape(void *d, struct wl_touch *t, int32_t i, wl_fixed_t a, wl_fixed_t b)
{ (void)d, (void)t, (void)i, (void)a, (void)b; }
static void t_orient(void *d, struct wl_touch *t, int32_t i, wl_fixed_t a) { (void)d, (void)t, (void)i, (void)a; }
static const struct wl_touch_listener touch_listener = {t_down, t_up, t_motion, t_frame, t_cancel, t_shape, t_orient};

/* The cursor is often parked where the keyboard opens, and the trackpads cannot move
 * it from there. So hide it and light up no key until a real mouse moves it. */
static void pointer_away(void)
{
	ptr_moved = false;
	if (slots[S_POINTER].down)
		slot_up(&slots[S_POINTER]);
	slots[S_POINTER] = (struct slot){0};
	dirty = true;
	if (wl_ptr && cursor_dev && ptr_serial)
		wl_pointer_set_cursor(wl_ptr, ptr_serial, NULL, 0, 0);
}
static struct shield *ptr_shield;	/* the cursor is on it */

/* While a thumb types, Steam moves the mouse with the same trackpad. Put it back each time,
 * or it wanders off and sets off the actions of screen corners and edges. */
static void hold_pointer(struct wl_pointer *p, struct wl_surface *s, uint32_t serial, double x, double y)
{
	if (!warper || !steam_running || !mouse_is_thumb())
		return;
	if (held_on != s) { /* where it was, but not right at an edge */
		held_on = s;
		held_x = ptr_shield ? fmax(20, fmin(x, ptr_shield->w - 20)) : x;
		held_y = ptr_shield ? fmax(20, fmin(y, ptr_shield->h - 20)) : y;
	}
	if (hypot(x - held_x, y - held_y) >= 1)
		wp_pointer_warp_v1_warp_pointer(warper, s, p, wl_fixed_from_double(held_x), wl_fixed_from_double(held_y), serial);
}

static void p_enter(void *d, struct wl_pointer *p, uint32_t se, struct wl_surface *sf, wl_fixed_t x, wl_fixed_t y)
{
	(void)d;
	struct shield *sh = shield_of(sf);
	if (sh) {
		wl_pointer_set_cursor(p, se, NULL, 0, 0);
		ptr_shield = sh;
		shield_serial = se;
		shield_pointer(sh, wl_fixed_to_double(x), wl_fixed_to_double(y));
		hold_pointer(p, sf, se, wl_fixed_to_double(x), wl_fixed_to_double(y));
	}
	if (!surface || sf != surface)
		return;
	ptr_serial = se;
	ptr_x = wl_fixed_to_double(x);
	ptr_y = wl_fixed_to_double(y);
	pointer_away();
}
static void p_leave(void *d, struct wl_pointer *p, uint32_t se, struct wl_surface *sf)
{
	(void)d, (void)p, (void)se, (void)sf;
	if (ptr_shield)
		shield_left();
	ptr_shield = NULL;
	ptr_serial = 0;
	ptr_moved = false;
	slot_drop(&slots[S_POINTER]);
}
static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y)
{
	(void)d, (void)t;
	double nx = wl_fixed_to_double(x), ny = wl_fixed_to_double(y);
	if (ptr_shield) {
		shield_pointer(ptr_shield, nx, ny);
		if (sh_mode == SH_ALL)
			hold_pointer(p, ptr_shield->surface, shield_serial, nx, ny);
		return;
	}
	if (!surface || !ptr_serial)
		return;
	if (mouse_is_thumb()) { /* Steam moving the mouse, as we use the trackpad */
		ptr_x = nx;
		ptr_y = ny;
		hold_pointer(p, surface, ptr_serial, nx, ny);
		return;
	}
	if (!ptr_moved) {
		if (hypot(nx - ptr_x, ny - ptr_y) < 2)
			return;
		ptr_moved = true;
		if (cursor_dev)
			wp_cursor_shape_device_v1_set_shape(cursor_dev, ptr_serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
	}
	ptr_x = nx;
	ptr_y = ny;
	slot_move(&slots[S_POINTER], nx / zoom() - panel_x, ny / zoom());
}
static void p_button(void *d, struct wl_pointer *p, uint32_t se, uint32_t t, uint32_t b, uint32_t st)
{
	(void)d, (void)p, (void)se, (void)t;
	struct slot *s = &slots[S_POINTER];
	if (ptr_shield && !st && sh_mode == SH_SPOT) { /* somebody clicks without moving: the next one goes through */
		mouse_used = true;
		shield_set(SH_OFF);
	}
	if (!surface || !ptr_serial || b != BTN_LEFT || (st && mouse_is_thumb()))
		return;
	if (st && !ptr_moved) /* clicked without moving first */
		slot_move(s, ptr_x / zoom() - panel_x, ptr_y / zoom());
	if (st)
		slot_down(s, s->hover);
	else
		slot_up(s);
}
static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v)
{ (void)d, (void)p, (void)t, (void)a, (void)v; }
static const struct wl_pointer_listener pointer_listener = {
	.enter = p_enter, .leave = p_leave, .motion = p_motion, .button = p_button, .axis = p_axis};

static void k_keymap(void *d, struct wl_keyboard *k, uint32_t fmt, int32_t fd, uint32_t size)
{
	(void)d, (void)k;
	char *s = fmt == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1
		? mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
	close(fd);
	if (s == MAP_FAILED)
		return;
	set_keymap(xkb_keymap_new_from_buffer(xkb, s, strnlen(s, size), XKB_KEYMAP_FORMAT_TEXT_V1, 0));
	munmap(s, size);
}
static void k_enter(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *f, struct wl_array *a)
{ (void)d, (void)k, (void)s, (void)f, (void)a; }
static void k_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *f)
{ (void)d, (void)k, (void)s, (void)f; }
static void k_key(void *d, struct wl_keyboard *k, uint32_t s, uint32_t t, uint32_t c, uint32_t st)
{ (void)d, (void)k, (void)s, (void)t, (void)c, (void)st; }
static void k_mods(void *d, struct wl_keyboard *k, uint32_t s, uint32_t a, uint32_t b, uint32_t c, uint32_t g)
{ (void)d, (void)k, (void)s, (void)a, (void)b, (void)c, (void)g; }
static void k_repeat(void *d, struct wl_keyboard *k, int32_t rate, int32_t delay)
{ (void)d, (void)k, (void)rate, (void)delay; }
/* Every event of the bound version needs a handler, even an empty one:
 * libwayland aborts the program when a needed one is missing. */
static const struct wl_keyboard_listener kbd_listener = {
	k_keymap, k_enter, k_leave, k_key, k_mods, k_repeat};

static void seat_caps(void *d, struct wl_seat *s, uint32_t have)
{
	(void)d;
	if (have & WL_SEAT_CAPABILITY_KEYBOARD && !wl_kbd) {
		wl_kbd = wl_seat_get_keyboard(s);
		wl_keyboard_add_listener(wl_kbd, &kbd_listener, NULL);
	} else if (!(have & WL_SEAT_CAPABILITY_KEYBOARD) && wl_kbd) {
		wl_keyboard_destroy(wl_kbd);
		wl_kbd = NULL;
	}
	if (have & WL_SEAT_CAPABILITY_POINTER && !wl_ptr) {
		wl_ptr = wl_seat_get_pointer(s);
		wl_pointer_add_listener(wl_ptr, &pointer_listener, NULL);
		if (cursor_mgr)
			cursor_dev = wp_cursor_shape_manager_v1_get_pointer(cursor_mgr, wl_ptr);
	} else if (!(have & WL_SEAT_CAPABILITY_POINTER) && wl_ptr) {
		if (cursor_dev)
			wp_cursor_shape_device_v1_destroy(cursor_dev);
		cursor_dev = NULL;
		ptr_serial = 0;
		wl_pointer_destroy(wl_ptr);
		wl_ptr = NULL;
		slot_drop(&slots[S_POINTER]);
	}
	if (have & WL_SEAT_CAPABILITY_TOUCH && !wl_tch) {
		wl_tch = wl_seat_get_touch(s);
		wl_touch_add_listener(wl_tch, &touch_listener, NULL);
	} else if (!(have & WL_SEAT_CAPABILITY_TOUCH) && wl_tch) {
		wl_touch_destroy(wl_tch);
		wl_tch = NULL;
		t_cancel(NULL, NULL);
	}
}
static void seat_name(void *d, struct wl_seat *s, const char *n) { (void)d, (void)s, (void)n; }
static const struct wl_seat_listener seat_listener = {seat_caps, seat_name};

static void output_size(struct output *o)
{
	if (!o->wl || o->xdg || !output_mgr)
		return;
	o->xdg = zxdg_output_manager_v1_get_xdg_output(output_mgr, o->wl);
	zxdg_output_v1_add_listener(o->xdg, &xo_listener, o);
}

static void global_add(void *d, struct wl_registry *r, uint32_t name, const char *i, uint32_t v)
{
	(void)d;
	if (!strcmp(i, "wl_compositor"))
		compositor = wl_registry_bind(r, name, &wl_compositor_interface, v < 4 ? v : 4);
	else if (!strcmp(i, "wl_shm"))
		shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
	else if (!strcmp(i, "wl_seat") && !seat) {
		seat = wl_registry_bind(r, name, &wl_seat_interface, v < 4 ? v : 4);
		wl_seat_add_listener(seat, &seat_listener, NULL);
	} else if (!strcmp(i, "zwlr_layer_shell_v1"))
		layer_shell = wl_registry_bind(r, name, &zwlr_layer_shell_v1_interface, 1);
	else if (!strcmp(i, "wp_viewporter"))
		viewporter = wl_registry_bind(r, name, &wp_viewporter_interface, 1);
	else if (!strcmp(i, "wp_pointer_warp_v1"))
		warper = wl_registry_bind(r, name, &wp_pointer_warp_v1_interface, 1);
	else if (!strcmp(i, "wp_fractional_scale_manager_v1"))
		scale_mgr = wl_registry_bind(r, name, &wp_fractional_scale_manager_v1_interface, 1);
	else if (!strcmp(i, "wp_cursor_shape_manager_v1"))
		cursor_mgr = wl_registry_bind(r, name, &wp_cursor_shape_manager_v1_interface, 1);
	else if (!strcmp(i, "zwp_input_method_v1"))
		im = wl_registry_bind(r, name, &zwp_input_method_v1_interface, 1);
	else if (!strcmp(i, "zwp_input_panel_v1"))
		im_panel = wl_registry_bind(r, name, &zwp_input_panel_v1_interface, 1);
	else if (!strcmp(i, "zxdg_output_manager_v1")) {
		output_mgr = wl_registry_bind(r, name, &zxdg_output_manager_v1_interface, 1);
		for (size_t n = 0; n < sizeof outputs / sizeof *outputs; n++)
			output_size(&outputs[n]);
	} else if (!strcmp(i, "wl_output"))
		for (size_t n = 0; n < sizeof outputs / sizeof *outputs; n++)
			if (!outputs[n].wl) {
				outputs[n] = (struct output){name, wl_registry_bind(r, name, &wl_output_interface, 1)};
				output_size(&outputs[n]);
				break;
			}
}
static void global_gone(void *d, struct wl_registry *r, uint32_t name)
{
	(void)d, (void)r;
	for (size_t n = 0; n < sizeof outputs / sizeof *outputs; n++)
		if (outputs[n].wl && outputs[n].name == name) {
			if (outputs[n].xdg)
				zxdg_output_v1_destroy(outputs[n].xdg);
			wl_output_destroy(outputs[n].wl);
			outputs[n] = (struct output){0};
		}
}
static const struct wl_registry_listener registry_listener = {global_add, global_gone};

/* ================= Steam's own keyboard ================= */

/* KWin tells us when Steam's keyboard is on screen: then ours stays away. KDE would ask
 * for ours after every letter typed on it by touch. The title is translated, so a wide
 * Steam window that does not take the focus counts as well. */
static const char watch_script[] =
	"(function () {\n"
	"  var seen = [], last = null, unseen = [], timer = new QTimer();\n"
	"  timer.interval = 1500; timer.singleShot = true; timer.timeout.connect(show);\n"
	"  function show() { timer.stop(); unseen.forEach(function (w) { if (!w.deleted) w.opacity = 1; }); unseen = []; }\n"
	"  function on() { return seen.some(function (w) { return !w.deleted && !w.minimized && !w.hidden && keyboard(w); }); }\n"
	"  function keyboard(w) {\n"
	"    if (!/steam/i.test(w.resourceClass + ' ' + w.resourceName)) return false;\n"
	"    var t = String(w.caption);\n"
	"    if (/^(Steam Input On-screen Keyboard|Steam Keyboard)$/.test(t)) return true;\n"
	"    var g = w.frameGeometry, s = w.output && w.output.geometry;\n"
	"    return w.wantsInput === false && s && g.width >= s.width * .6 && g.height >= 150 && g.height <= s.height * .7;\n"
	"  }\n"
	"  function look() {\n"
	"    if (timer.active) { if (!on()) show(); }\n"
	"    var now = on();\n"
	"    if (now !== last) callDBus('%s', '/org/thumbdeck', 'org.thumbdeck', 'SteamKeyboard', now, function (ours) {\n"
	"      if (ours && on()) {\n" /* about to be closed: do not let it flash up, but never for long */
	"        unseen = seen.filter(keyboard); unseen.forEach(function (w) { w.opacity = 0; }); timer.start();\n"
	"      }\n"
	"    });\n"
	"    last = now;\n"
	"  }\n"
	"  function add(w) {\n"
	"    seen.push(w);\n"
	"    [w.captionChanged, w.minimizedChanged, w.hiddenChanged, w.frameGeometryChanged].forEach(\n"
	"      function (s) { if (s) s.connect(look); });\n"
	"    look();\n"
	"  }\n"
	"  workspace.windowAdded.connect(add);\n"
	"  workspace.windowRemoved.connect(function (w) { seen = seen.filter(function (o) { return o !== w; }); look(); });\n"
	"  workspace.stackingOrder.forEach(add);\n"
	"})();\n";

/* With OURS_ONLY X and STEAM + X are for our keyboard. Steam's comes first all the same: with
 * X alone as soon as that goes down. So close it and open ours. If it does not close, ours goes. */
#define TAKE_TIME 1500
static int64_t take_until;

static int steam_keyboard_is(sd_bus_message *m, void *d, sd_bus_error *e)
{
	(void)d, (void)e;
	int on = 0;
	if (sd_bus_message_read(m, "b", &on) < 0)
		return -EINVAL;
	steam_keyboard = on && steam_running;
	take_until = 0;
	bool take = steam_keyboard && cfg.with_steam == OURS_ONLY && !steam_game && !locked;
	if (take) {
		steam_wish(TELL_CLOSE);
		take_until = now_ms() + TAKE_TIME;
		steam_keyboard = false;
		if (now_ms() > closed_by_chord + TAKE_TIME)
			show();
	} else if (steam_keyboard && (visible || panel)) {
		hide();
	}
	return sd_bus_reply_method_return(m, "b", take);
}
static const sd_bus_vtable watch_vtable[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_METHOD("SteamKeyboard", "b", "b", steam_keyboard_is, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_VTABLE_END};

static int no_answer(sd_bus_message *m, void *d, sd_bus_error *e) { (void)m, (void)d, (void)e; return 0; }

static void watch_steam_keyboard(bool on)
{
	static char name[48];
	static int number;
	const char *us, *dir = getenv("XDG_RUNTIME_DIR");
	steam_keyboard = false;
	if (!bus)
		return;
#define KWIN_SCRIPTS(...) sd_bus_call_method_async(bus, NULL, "org.kde.KWin", "/Scripting", \
		"org.kde.kwin.Scripting", __VA_ARGS__)
	if (*name)
		KWIN_SCRIPTS("unloadScript", no_answer, NULL, "s", name);
	*name = 0;
	if (on && dir && im) { /* only KDE's own keyboard is opened by typing */
		if (!number++)
			sd_bus_add_object_vtable(bus, NULL, "/org/thumbdeck", "org.thumbdeck", watch_vtable, NULL);
		char path[256];
		snprintf(path, sizeof path, "%s/thumbdeck-watch.js", dir);
		FILE *f = sd_bus_get_unique_name(bus, &us) >= 0 ? fopen(path, "w") : NULL;
		if (f) {
			fprintf(f, watch_script, us);
			fclose(f);
			snprintf(name, sizeof name, "thumbdeck-%d-%d", getpid(), number);
			KWIN_SCRIPTS("loadScript", no_answer, NULL, "ss", path, name);
			KWIN_SCRIPTS("start", no_answer, NULL, "");
		}
	}
	sd_bus_flush(bus);
}

/* ================= environment ================= */

/* Steam starts games with "reaper SteamLaunch AppId=...". A music program is called reaper too. */
static bool steam_launched(const char *pid)
{
	char path[300], args[512] = "";
	snprintf(path, sizeof path, "/proc/%s/cmdline", pid);
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return false;
	ssize_t n = read(fd, args, sizeof args);
	close(fd);
	return n > 0 && memmem(args, n, "SteamLaunch", 11);
}

static bool find_steam(void)
{
	DIR *d = opendir("/proc");
	if (!d)
		return false;
	bool found = false, game = false;
	const char *own = getenv("THUMBDECK_TEST_REAPER"); /* tests side by side must not see each other's */
	const char *reaper = own ? own : "reaper";
	struct dirent *e;
	while ((e = readdir(d))) {
		if (!isdigit((unsigned char)*e->d_name))
			continue;
		char path[300], name[32] = "";
		snprintf(path, sizeof path, "/proc/%s/comm", e->d_name);
		int fd = open(path, O_RDONLY | O_CLOEXEC);
		if (fd < 0)
			continue;
		ssize_t n = read(fd, name, sizeof name - 1);
		close(fd);
		if (n > 0)
			name[n - 1] = 0; /* without the end of the line */
		found |= !strcmp(name, "steam");
		game |= !strcmp(name, reaper) && steam_launched(e->d_name);
		if (!strcmp(name, "systemsettings") || !strcmp(name, "kcmshell6"))
			settings_seen = now_ms();
	}
	closedir(d);
	steam_game = game;
	const char *t = getenv("THUMBDECK_TEST_STEAM");
	return t ? access(t, F_OK) == 0 : found;
}

/* Use the font from the user's own Steam installation when it is there. */
static void add_steam_fonts(void)
{
	static const char *dirs[] = {".local/share/Steam/clientui/fonts", ".local/share/Steam/steamui/fonts",
				     ".local/share/Steam/resource/fonts", ".steam/steam/clientui/fonts"};
	const char *home = getenv("HOME");
	for (size_t i = 0; home && i < sizeof dirs / sizeof *dirs; i++) {
		char path[512];
		snprintf(path, sizeof path, "%s/%s", home, dirs[i]);
		if (access(path, R_OK) == 0)
			FcConfigAppFontAddDir(NULL, (const FcChar8 *)path);
	}
}

static void load_config(void)
{
	char line[256], name[64], val[64];
	FILE *f = fopen(config_path(), "r");
	while (f && fgets(line, sizeof line, f)) {
		if (*line == '#' || sscanf(line, " %63[a-z0-9_] = %63s", name, val) != 2)
			continue;
		if (!strcmp(name, "pad_scale")) {
			double v = strtod(val, NULL);
			cfg.pad_scale = v >= .5 && v <= 4 ? v : 1;
		} else if (!strcmp(name, "position"))
			cfg.top = !strcmp(val, "top");
		else if (!strcmp(name, "haptics"))
			cfg.haptics = fmax(0, fmin(3, atoi(val)));
		else if (!strcmp(name, "trigger_click"))
			cfg.trigger_click = atoi(val);
		else if (!strcmp(name, "steam_x"))
			cfg.chord = atoi(val);
		else if (!strcmp(name, "grips"))
			cfg.grips = atoi(val);
		else if (!strcmp(name, "size"))
			cfg.standard = !strcmp(val, "standard");
		else if (!strcmp(name, "bottom_row"))
			cfg.desktop = !strcmp(val, "desktop");
		else if (!strcmp(name, "custom_1") || !strcmp(name, "custom_2")) {
			int i = name[7] - '1';
			if (colors_read(val, &custom[i]))
				custom_made[i] = true;
		} else if (!strncmp(name, "theme", 5)) { /* theme, theme_left, theme_right */
			for (int i = 0; i < NTHEMES; i++)
				for (int hand = 0; hand < 2 && !strcmp(val, themes[i].name); hand++)
					if (!name[5] || !strcmp(name + 5, hand ? "_right" : "_left"))
						cfg.theme[hand] = i;
		} else if (!strcmp(name, "stick_rest"))
			cfg.rest = 1000 * fmax(0, fmin(10, strtod(val, NULL)));
		else if (!strncmp(name, "tint_", 5) || !strcmp(name, "steam_grips"))
			; /* gone since 0.15 and 0.20 */
		else if (!strcmp(name, "sticks"))
			cfg.sticks = atoi(val);
		else if (!strcmp(name, "with_steam"))
			cfg.with_steam = atoi(val) == OURS_ONLY ? OURS_ONLY : atoi(val) ? SIDE_BY_SIDE : STEAM_ONLY;
		else if (!strcmp(name, "cover_panel"))
			cfg.cover_panel = atoi(val);
		else
			fprintf(stderr, "thumbdeck: unknown setting '%s'\n", name);
	}
	if (f)
		fclose(f);
	for (int i = 0; i < 2; i++)
		theme_use(i, cfg.theme[i]);
}

/* Returns the lock fd if we are the only instance, otherwise -1 and the other's pid. */
static int single_instance(pid_t *other)
{
	char path[512];
	const char *rt = getenv("XDG_RUNTIME_DIR");
	snprintf(path, sizeof path, "%s/thumbdeck.pid", rt ? rt : "/tmp");
	int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	if (fd < 0)
		return -1;
	char buf[16] = "";
	if (flock(fd, LOCK_EX | LOCK_NB) < 0) {
		if (read(fd, buf, sizeof buf - 1) > 0)
			*other = atoi(buf);
		close(fd);
		return -1;
	}
	int n = snprintf(buf, sizeof buf, "%d\n", getpid());
	if (ftruncate(fd, 0) < 0 || write(fd, buf, n) != n)
		perror("thumbdeck: pid file");
	return fd;
}

static int until(int64_t due, int timeout, int64_t now)
{
	if (!due)
		return timeout;
	int64_t left = due > now ? due - now : 0;
	return timeout < 0 || left < timeout ? (int)left : timeout;
}

/* While KWin waits for us to end it is frozen, for up to 30 seconds. So nothing that
 * keeps the main loop busy may delay that: ask it to finish, but end anyway. */
static int quit_pipe[2] = {-1, -1};
static void *quit_thread(void *arg)
{
	sigset_t sigs;
	int sig;
	sigemptyset(&sigs);
	sigaddset(&sigs, SIGTERM);
	sigaddset(&sigs, SIGINT);
	sigwait(&sigs, &sig);
	if (write(quit_pipe[1], "", 1) == 1)
		usleep(QUIT_TIME * 1000);
	_exit(0);
	return arg;
}

/* The controller may take seconds to answer. Let a copy of us wait for it. */
static void release_and_go(void)
{
	if (fork() == 0) {
		for (int fd = 0; fd < 256; fd++)
			if (fd != hid)
				close(fd);
		deck_release(hid);
		_exit(0);
	}
}

#include "window.c"

int main(int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[1] : "toggle";
	bool daemon = !strcmp(cmd, "daemon"), quit = !strcmp(cmd, "quit");
	if (!strcmp(cmd, "--version")) {
		puts("thumbdeck " VERSION);
		return 0;
	}
	if (!strcmp(cmd, "window")) /* only for appimage.sh */
		return window_main(argc > 2 ? argv[2] : "", argc > 3 ? argv[3] : "");
	if (!strcmp(cmd, "settings")) /* "now": from the keyboard, with Shift + globe */
		return window_main(argc > 2 && !strcmp(argv[2], "now") ? "choose" : "settings", VERSION) > 0;
	if (!daemon && !quit && strcmp(cmd, "toggle")) {
		puts("usage: thumbdeck [toggle|settings|daemon|quit|--version]\n"
		     "  toggle  show or hide the keyboard (starts it if needed)\n"
		     "  settings  choose theme, size and more in a window\n"
		     "  daemon  wait in the background for STEAM + X (KDE does this itself,\n"
		     "          for the keyboard picked in System Settings)\n"
		     "  quit    stop the background process");
		return 2;
	}
	/* From the app menu, when it would stay away because of Steam: say so, instead of nothing. */
	if (!strcmp(cmd, "toggle")) {
		load_config();
		steam_running = find_steam();
		if (stay_away()) {
			if (window_main("steam", VERSION))
				return 1;
			cfg.with_steam = 0; /* forget what was chosen but not saved */
			load_config();
			if (!stay_away()) /* allowed now, so do what was asked for */
				execl("/proc/self/exe", "thumbdeck", "toggle", NULL);
			return 0;
		}
		steam_running = false; /* found again below, as a change */
	}
	test_mode = getenv("THUMBDECK_TEST_HID");

	sigset_t sigs;
	sigemptyset(&sigs);
	sigaddset(&sigs, SIGUSR1);
	sigaddset(&sigs, SIGHUP);
	sigprocmask(SIG_BLOCK, &sigs, NULL);
	signal(SIGCHLD, SIG_IGN);

	/* KWin hands its virtual keyboard a private connection. That copy takes over
	 * from one started at login, so there is always exactly one. */
	bool by_kwin = getenv("WAYLAND_SOCKET");
	pid_t other = 0;
	/* KDE runs the keyboard that is picked in System Settings. Started any other way
	 * there, we are not it: only show up when asked to, and leave once closed. */
	const char *desktop = getenv("XDG_CURRENT_DESKTOP");
	bool once = !by_kwin && desktop && strstr(desktop, "KDE");
	if (once && daemon) {
		fprintf(stderr, "thumbdeck: not the virtual keyboard picked in System Settings\n");
		return 0;
	}
	int lock = single_instance(&other);
	for (int i = 0; by_kwin && lock < 0 && i < 60; i++) {
		if (other > 0 && i % 20 == 0)
			kill(other, SIGTERM);
		usleep(50000);
		lock = single_instance(&other);
	}
	if (lock < 0) {
		if (daemon) {
			fprintf(stderr, "thumbdeck: already running\n");
			return 0;
		}
		return other > 0 && kill(other, quit ? SIGTERM : SIGUSR1) == 0 ? 0 : 1;
	}
	if (quit)
		return 0;

	load_config();
	force_load();
	add_steam_fonts();
	xkb = xkb_context_new(0);
	set_keymap(xkb_keymap_new_from_names(xkb, NULL, 0));
	if (!keymap) {
		fprintf(stderr, "thumbdeck: no keyboard layout data\n");
		return 1;
	}
	display = wl_display_connect(NULL);
	if (!display) {
		fprintf(stderr, "thumbdeck: needs a Wayland desktop session\n");
		return 1;
	}
	if ((typer = typer_open()) < 0)
		return 1;
	struct wl_registry *reg = wl_display_get_registry(display);
	wl_registry_add_listener(reg, &registry_listener, NULL);
	wl_display_roundtrip(display);
	wl_display_roundtrip(display);
	if (!compositor || !shm || !layer_shell) {
		fprintf(stderr, "thumbdeck: this desktop lacks the layer-shell protocol\n");
		return 1;
	}
	if (sd_bus_open_user(&bus) < 0) {
		bus = NULL;
		fprintf(stderr, "thumbdeck: no D-Bus session\n");
	}
	layouts_start();
	if (bus)
		sd_bus_match_signal_async(bus, NULL, NULL, "/ScreenSaver", "org.freedesktop.ScreenSaver",
					  "ActiveChanged", lock_changed, NULL, NULL);
	if (im && im_panel)
		im_start();
	/* Only now: while starting we wait for KWin's answers. If it stops us meanwhile it
	 * waits for us too, for 30 seconds, unless the signal simply ends us. */
	sigset_t ends;
	sigemptyset(&ends);
	sigaddset(&ends, SIGTERM);
	sigaddset(&ends, SIGINT);
	pthread_t quitter;
	if (pipe2(quit_pipe, O_CLOEXEC | O_NONBLOCK) == 0) {
		sigprocmask(SIG_BLOCK, &ends, NULL);
		if (pthread_create(&quitter, NULL, quit_thread, NULL) != 0)
			sigprocmask(SIG_UNBLOCK, &ends, NULL); /* then the signal ends us at once */
	}
	int sfd = signalfd(-1, &sigs, SFD_CLOEXEC | SFD_NONBLOCK);

	int64_t steam_check = 0, hid_check = 0, pads_next = 0;
	bool show_first = !daemon;
	while (running) {
		int64_t now = now_ms();
		if (now >= steam_check) {
			steam_check = now + (test_mode ? 200 : 2000);
			bool was_running = steam_running;
			steam_running = find_steam();
			if (steam_running && !was_running) { /* it wants the controller */
				hide();
				if (hid >= 0 && grabbed)
					deck_release(hid);
				releasing = false;
				hid_lost();
			}
			if (visible && stay_away())
				hide();
			if (!steam_running && steam_line >= 0) { /* nobody to tell, and a new Steam starts afresh */
				close(steam_line);
				steam_line = -1;
				hushed = false;
			}
			if (steam_running != was_running) {
				dirty = true; /* the button hints */
				watch_steam_keyboard(steam_running && cfg.with_steam);
				shield_close();
				if (visible)
					shield_open();
			}
		}
		bool want_hid = !steam_running && (cfg.chord || visible || show_first || releasing);
		if (want_hid && hid < 0 && now >= hid_check) {
			hid_check = now + 2000;
			hid = deck_open();
			if (hid >= 0)
				mouse = deck_open_mouse();
			if (hid >= 0 && visible) {
				deck_grab(hid);
				grabbed = true;
				grab_time = now;
			}
		} else if (!want_hid && hid >= 0) {
			hid_lost();
			hid_check = 0; /* opened again at once, it must not wait */
		}
		try_release();
		bool was_taken = pads_taken;
		pads_taken = (!steam_running || hushed) && (visible || releasing);
		if (pads_update(steam_running && !hushed ? PADS_OFF : pads_taken ? PADS_TAKEN : cfg.chord ? PADS_WATCHED : PADS_OFF)) {
			if (hid < 0)
				show_names_of(pads_kind);
			combine();
			if (pads_taken && !was_taken) /* held since before: count once released */
				ignore_buttons = deck.buttons;
			prev_deck = deck;
			dirty = true;
		}
		if (show_first) {
			show_first = false;
			show();
			if (!visible)
				fprintf(stderr, "thumbdeck: Steam is running, use its own keyboard\n");
		}
		if (once && !visible && !releasing)
			break;
		if (field_gone && now >= field_gone) {
			field_gone = 0;
			if (panel)
				hide();
		}
		if (take_until && now >= take_until) { /* Steam's keyboard did not close */
			take_until = 0;
			steam_keyboard = true;
			hide();
		}
		if (overview_due && now >= overview_due) {
			overview_due = 0;
			ask_overview(false);
		}
		if (visible && grabbed && now >= grab_time + 1000) {
			deck_grab(hid);
			grab_time = now;
		}
		for (int i = 0; visible && i < NSLOTS; i++)
			if (slots[i].due && now >= slots[i].due)
				slot_due(&slots[i]);
		if (sticks_due && now >= sticks_due) { /* a stick has been back in the middle */
			combine();
			controller_event();
		}
		if (x_due && now >= x_due) {
			type_key(find_key(BACKSPACE));
			x_due = now + KEY_REPEAT;
		}
		if (nav_due && now >= nav_due) {
			navigate(nav_dir);
			nav_due = now + NAV_REPEAT;
		}

		while (bus && sd_bus_process(bus, NULL) > 0)
			;
		render();
		write_state();
		while (wl_display_prepare_read(display) != 0)
			wl_display_dispatch_pending(display);
		wl_display_flush(display);

		int timeout = until(steam_check, -1, now);
		timeout = until(field_gone, timeout, now_ms());
		timeout = until(overview_due, timeout, now_ms());
		timeout = until(take_until, timeout, now_ms());
		if (visible) {
			for (int i = 0; i < NSLOTS; i++)
				timeout = until(slots[i].due, timeout, now);
			timeout = until(x_due, timeout, now);
			timeout = until(sticks_due, timeout, now);
			timeout = until(nav_due, timeout, now);
			if (sh_mode == SH_ALL)
				timeout = until(sh_due, timeout, now);
			timeout = until(grab_time + 1000, timeout, now);
		} else if (hid >= 0 || listener >= 0) {
			/* The Deck's controller reports 250 times a second. While hidden, look
			 * at the queue 20 times a second instead; nothing is lost. */
			int ms = listener >= 0 && built_in.buttons & B(BI_STEAM) ? 5 : 50; /* be quicker than Steam */
			timeout = timeout < ms ? timeout : ms;
		}
		if (releasing)
			timeout = until(release_time + 1, timeout, now);
		/* A gamepad's stick can report all the time during a game. While hidden,
		 * look 20 times a second at most, and not at all when nothing comes in. */
		bool pads_too = visible || releasing || now >= pads_next;
		if (!pads_too)
			timeout = until(pads_next, timeout, now);
		struct pollfd p[6 + PAD_FDS] = {{wl_display_get_fd(display), POLLIN, 0}, {sfd, POLLIN, 0},
				     {visible ? buzzer() : -1, POLLIN, 0}, {visible && !test_mode ? typer : -1, POLLIN, 0},
				     {bus ? sd_bus_get_fd(bus) : -1, bus ? sd_bus_get_events(bus) : 0, 0},
				     {quit_pipe[0], POLLIN, 0}};
		if (bus && sd_bus_get_events(bus) < 0) { /* connection lost */
			sd_bus_unref(bus);
			bus = NULL;
			p[4].fd = -1;
		}
		if (pads_too)
			pads_poll(p + 6);
		if (poll(p, pads_too ? 6 + PAD_FDS : 6, timeout) < 0 && errno != EINTR)
			break;
		bool pad_news = false;
		for (int i = 6; pads_too && i < 6 + PAD_FDS; i++)
			pad_news |= p[i].revents != 0;
		if (p[0].revents & POLLIN)
			wl_display_read_events(display);
		else
			wl_display_cancel_read(display);
		if (wl_display_dispatch_pending(display) < 0 || p[0].revents & (POLLHUP | POLLERR))
			break;
		if (p[5].revents)
			break;
		if (p[1].revents) {
			struct signalfd_siginfo si;
			while (read(sfd, &si, sizeof si) == sizeof si) {
				if (si.ssi_signo == SIGHUP) { /* changed in the settings window */
					hide();
					load_config();
					if (steam_running)
						watch_steam_keyboard(cfg.with_steam);
				} else if (visible)
					hide();
				else
					show();
			}
		}
		if (p[3].revents) {
			int on = typer_caps(typer);
			if (on >= 0 && !!caps != on) {
				caps = on ? 2 : 0;
				dirty = true;
			}
		}
		hid_drain();
		listen_with_steam(steam_running && (visible || hushed || chord_with_steam()), now_ms());
		shield_tick(now_ms());
		watch_mouse();
		if (pad_news) {
			pads_read(pads_changed);
			pads_next = now_ms() + 50;
		}
	}
	hide();
	if (steam_running)
		watch_steam_keyboard(false);
	wl_display_flush(display);
	if (hid >= 0 && grabbed)
		release_and_go();
	return 0;
}
