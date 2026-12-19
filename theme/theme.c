/* THEME: the colors of the radio's own screens, through the system's theme table (SYS_FEATURE_THEME, ui/theme.h), the
 * font of the channel name (revision 2 of that table, ui/userfont.h) and the font of the menus and settings (revision
 * 3).
 *
 * The system draws with ten COLOR_* roles. This app keeps a working copy of the ten, read with get when it opens, and
 * writes nothing until the person applies it: 2 calls set, 3 calls reset. Nothing here touches the flash itself, and
 * set can refuse: too little contrast against the background (the system's own rule, checked again here to say why),
 * transmitting or programming, or a save made less than a second ago. Those last ones are the one-second write gap,
 * so the app says to try again in a moment.
 *
 * Screen 1 lists the ten roles with a swatch of the working color, and a small mock of the main screen below, drawn
 * in those colors, so the effect is seen before it is applied. MENU opens a fixed 30-color palette (6 by 5; 4 and 6
 * move a column, UP/DOWN a row), 1 the presets. The app's own frames keep the default colors, so they stay readable
 * whatever is chosen. Every preset meets the contrast rule.
 *
 * 4 opens the FONT screen: the built-in font and the two slots the Tools page fills, with the name and size each slot
 * says (font_info), EMPTY for a slot with no font, which cannot be chosen. 4 and 6 choose what the font is for: the
 * NAME, the channel name on the main screen (font_set), or MENUS, every string the radio draws with UI_PrintString
 * (sysfont_set, revision 3). A menu font has to fit the radio's 6 x 8 cell, so a larger slot shows TOO BIG and cannot be
 * chosen. UP/DOWN move over the rows, MENU or 2 uses the one under the cursor, EXIT goes back. The app cannot read a
 * slot's glyphs, so there is no preview of the name here. A system of revision 1 has no fonts: then the table is taken
 * at revision 1 and the screen is one line, NEEDS A NEWER SYSTEM. A revision 2 system has the name font only: its
 * MENUS target says so. The app still installs on such a radio, because its manifest asks for the table's id, not for a
 * revision of it (tools/mkapi.py, web/lib/userapp.js hasNeeds).
 *
 * Measured on the PC only: it builds with the page's toolchain and runs in the emulator (tests/oldapps_emu.mjs), not
 * yet on a radio. No heap: the working copy and the flags are small statics, the palette and presets are in ROM. */
#include <stddef.h>
#include "app/userapp.h"

/* The colors THEME set. The Apps page builds an app with the default colors fixed in (ui/theme.h without
 * THEME_DYNAMIC), so each color is asked of the system through the theme's feature table, as the system's own screens
 * draw; the default when the system has no theme table. Clear and Print below fill with it too. */
static uint16_t live_color(unsigned role, uint16_t d)
{
	const ThemeFeature_t *t = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 1u);

	return t ? t->get(role) : d;
}
#undef COLOR_BG
#undef COLOR_BAR
#undef COLOR_TEXT
#undef COLOR_DIM
#undef COLOR_FAINT
#undef COLOR_ACCENT
#undef COLOR_INFO
#undef COLOR_RX
#undef COLOR_TX
#undef COLOR_WARN
#define COLOR_BG     live_color(THEME_BG, THEME_DEFAULT_BG)
#define COLOR_BAR    live_color(THEME_BAR, THEME_DEFAULT_BAR)
#define COLOR_TEXT   live_color(THEME_TEXT, THEME_DEFAULT_TEXT)
#define COLOR_DIM    live_color(THEME_DIM, THEME_DEFAULT_DIM)
#define COLOR_FAINT  live_color(THEME_FAINT, THEME_DEFAULT_FAINT)
#define COLOR_ACCENT live_color(THEME_ACCENT, THEME_DEFAULT_ACCENT)
#define COLOR_INFO   live_color(THEME_INFO, THEME_DEFAULT_INFO)
#define COLOR_RX     live_color(THEME_RX, THEME_DEFAULT_RX)
#define COLOR_TX     live_color(THEME_TX, THEME_DEFAULT_TX)
#define COLOR_WARN   live_color(THEME_WARN, THEME_DEFAULT_WARN)

static void live_clear(const char *title, const char *right)
{
	ST7735S_FillRect(0, 0, LCD_WIDTH, LCD_HEIGHT, COLOR_BG);
	UI_TitleBar(title, right);
}

static void __attribute__((unused)) live_print(int row, const char *text, uint16_t color)
{
	UI_PrintPadded(text, 2, (uint8_t)(16 + 11 * row), color, COLOR_BG, 21);
}
#define Clear(t, r)    live_clear(t, r)
#define Print(r, t, c) live_print(r, t, c)

#define APP_VERSION "1.4"

enum { P_LIST = 0, P_PICK, P_PRESET, P_FONT, P_MSG };
enum { M_APPLIED = 0, M_DARK, M_BUSY, M_UNSAVED, M_RESET, M_FONT, M_SYSFONT };
enum { T_NAME = 0, T_MENUS };              /* what the FONT screen's choice is for */

#define GRID_X    6u                         /* the picker: 6 columns */
#define GRID_Y    5u                         /* by 5 rows of 16 px swatches */
#define SWATCHES  (GRID_X * GRID_Y)
#define PRESETS   7u
#define ROW_TOP   11u                        /* the ten list rows: the title bar is 0-10 */
#define ROW_H     8u
#define PREVIEW_Y 91u                        /* the mock of the main screen: 91 to 127 */

static const ThemeFeature_t *s_t;
static uint16_t s_work[THEME_COUNT];         /* the colors the person is choosing; nothing is written until 2 */
static uint8_t  s_phase, s_sel, s_pick, s_presel, s_msg, s_fontsel, s_ftarget;
static bool     s_dirty, s_clear, s_confirm, s_fonts, s_sysfonts;
/* s_fonts: the table at revision 2, with the channel name's font; s_sysfonts: revision 3, with the system font's */

/* The roles as the main screen shows them: the COLOR_* macros' names in words. */
static const char *const s_roles[THEME_COUNT] = {
	"BACKGROUND", "BAR", "TEXT", "DIM TEXT", "UNLIT", "ACCENT", "TAGS", "RECEIVE", "TRANSMIT", "WARNING",
};

/* 30 fixed colors, in reading order: greys, warms, greens and cyans, blues and purples, browns. */
static const uint16_t s_palette[SWATCHES] = {
	RGB565(0, 0, 0), RGB565(32, 32, 32), RGB565(80, 80, 80), RGB565(128, 128, 128), RGB565(192, 192, 192), RGB565(255, 255, 255),
	RGB565(96, 0, 0), RGB565(220, 0, 0), RGB565(255, 128, 0), RGB565(255, 184, 0), RGB565(255, 255, 0), RGB565(255, 246, 160),
	RGB565(0, 80, 0), RGB565(0, 190, 0), RGB565(96, 255, 96), RGB565(0, 80, 80), RGB565(0, 230, 230), RGB565(176, 255, 255),
	RGB565(0, 0, 96), RGB565(0, 80, 220), RGB565(96, 176, 255), RGB565(72, 0, 160), RGB565(160, 64, 220), RGB565(255, 120, 192),
	RGB565(56, 32, 8), RGB565(128, 80, 32), RGB565(216, 176, 112), RGB565(40, 48, 64), RGB565(96, 112, 136), RGB565(64, 64, 0),
};
_Static_assert(sizeof s_palette / sizeof s_palette[0] == SWATCHES, "the palette: 30 colors");

static const char *const s_preset_names[PRESETS] = {
	"DEFAULT", "DARK AMBER", "GREEN SCREEN", "HIGH CONTRAST", "LIGHT", "BLUE", "NEON",
};

/* In THEME_* order: BG, BAR, TEXT, DIM, FAINT, ACCENT, INFO, RX, TX, WARN. Each one passes the system's contrast
 * rule (see the numbers in the app's report), so set takes it as it is. */
static const uint16_t s_presets[PRESETS][THEME_COUNT] = {
	{   /* DEFAULT: what the radio starts with */
		THEME_DEFAULT_BG, THEME_DEFAULT_BAR, THEME_DEFAULT_TEXT, THEME_DEFAULT_DIM, THEME_DEFAULT_FAINT,
		THEME_DEFAULT_ACCENT, THEME_DEFAULT_INFO, THEME_DEFAULT_RX, THEME_DEFAULT_TX, THEME_DEFAULT_WARN,
	},
	{   /* DARK AMBER: black, amber text and accents */
		RGB565(0, 0, 0), RGB565(48, 32, 0), RGB565(255, 176, 0), RGB565(176, 120, 0), RGB565(64, 44, 0),
		RGB565(190, 40, 0), RGB565(255, 220, 120), RGB565(120, 255, 80), RGB565(255, 64, 32), RGB565(255, 255, 0),
	},
	{   /* GREEN SCREEN: a green monitor on near-black green */
		RGB565(0, 12, 0), RGB565(0, 48, 0), RGB565(128, 255, 128), RGB565(64, 176, 64), RGB565(0, 64, 0),
		RGB565(0, 160, 96), RGB565(160, 255, 200), RGB565(0, 255, 96), RGB565(255, 96, 96), RGB565(255, 255, 0),
	},
	{   /* HIGH CONTRAST: black and white, bright accents */
		RGB565(0, 0, 0), RGB565(40, 40, 40), RGB565(255, 255, 255), RGB565(190, 190, 190), RGB565(70, 70, 70),
		RGB565(0, 200, 255), RGB565(0, 255, 255), RGB565(0, 255, 0), RGB565(255, 0, 0), RGB565(255, 255, 0),
	},
	{   /* LIGHT: white, dark text, darker accents */
		RGB565(255, 255, 255), RGB565(210, 214, 224), RGB565(16, 16, 16), RGB565(96, 100, 110), RGB565(232, 232, 232),
		RGB565(80, 170, 255), RGB565(0, 128, 160), RGB565(0, 128, 48), RGB565(192, 0, 0), RGB565(160, 96, 0),
	},
	{   /* BLUE: deep blue with pale text */
		RGB565(0, 8, 32), RGB565(0, 24, 64), RGB565(200, 232, 255), RGB565(112, 136, 176), RGB565(16, 40, 80),
		RGB565(30, 110, 200), RGB565(128, 200, 255), RGB565(0, 240, 128), RGB565(255, 96, 96), RGB565(255, 208, 64),
	},
	{   /* NEON: glowing colors on purple-black (CAIRN's Neon); pink accent, as white text on cyan cannot be read */
		RGB565(5, 2, 10), RGB565(36, 16, 62), RGB565(246, 240, 255), RGB565(188, 168, 222), RGB565(44, 15, 90),
		RGB565(255, 43, 214), RGB565(0, 240, 255), RGB565(61, 255, 90), RGB565(255, 51, 102), RGB565(255, 232, 26),
	},
};
_Static_assert(sizeof s_presets / sizeof s_presets[0] == PRESETS, "seven presets");

/* What the messages say, at most 21 characters a line. */
static const char *const s_msgs[][4] = {
	{ "APPLIED", "THE SCREENS NOW USE", "THESE COLORS.", "" },
	{ "REFUSED: TOO DARK", "OR TOO CLOSE TO", "BACKGROUND", "PICK A LIGHTER COLOR." },
	{ "REFUSED", "BUSY, OR A CHANGE WAS", "JUST SAVED. TRY AGAIN", "IN A MOMENT." },
	{ "UNSAVED, EXIT AGAIN", "", "THESE COLORS ARE NOT", "APPLIED YET." },
	{ "DEFAULT COLORS BACK", "", "THE SCREENS USE THE", "SYSTEM'S OWN COLORS." },
	{ "FONT APPLIED", "", "THE CHANNEL NAME NOW", "USES THIS FONT." },
	{ "FONT APPLIED", "", "THE MENUS NOW USE", "THIS FONT." },
};

/* ---------------------------------------------------------------------------------------- the system's rule */
/* One 8-bit channel of an RGB565 color, as ui/theme.c's channel8 does: the five or six bits with the low ones
 * copied in. */
static int channel8(uint16_t c, unsigned shift, unsigned bits)
{
	int v = (c >> shift) & (int)((1u << bits) - 1u);

	return (v << (8u - bits)) | (v >> (2u * bits - 8u));
}

/* How far apart two colors are in brightness, as ui/theme.c's brightness_gap. */
static unsigned bright(uint16_t c)
{
	return (unsigned)(299 * channel8(c, 11, 5) + 587 * channel8(c, 5, 6) + 114 * channel8(c, 0, 5)) / 1000u;
}

static unsigned gap(uint16_t a, uint16_t b)
{
	unsigned x = bright(a), y = bright(b);

	return x > y ? x - y : y - x;
}

/* The sum of the 8-bit red, green and blue differences, as ui/theme.c's contrast. */
static unsigned contrast(uint16_t a, uint16_t b)
{
	int r = channel8(a, 11, 5) - channel8(b, 11, 5);
	int g = channel8(a, 5, 6) - channel8(b, 5, 6);
	int l = channel8(a, 0, 5) - channel8(b, 0, 5);

	if (r < 0)
		r = -r;
	if (g < 0)
		g = -g;
	if (l < 0)
		l = -l;
	return (unsigned)(r + g + l);
}

/* set's checks, so a refusal can say which one it was */
static bool readable(void)
{
	static const struct {
		uint8_t  role;
		uint16_t least;
	} need[] = {
		{ THEME_TEXT, 300 }, { THEME_DIM, 150 }, { THEME_RX, 200 }, { THEME_TX, 200 },
		{ THEME_WARN, 200 }, { THEME_ACCENT, 200 }, { THEME_INFO, 200 },
	};

	for (unsigned i = 0; i < sizeof need / sizeof need[0]; i++)
		if (contrast(s_work[need[i].role], s_work[THEME_BG]) < need[i].least)
			return false;
	return gap(s_work[THEME_TEXT], s_work[THEME_ACCENT]) >= 90 && gap(s_work[THEME_TEXT], s_work[THEME_BAR]) >= 100 &&
	       gap(s_work[THEME_DIM], s_work[THEME_BAR]) >= 40;
}

/* the working copy against what the system has now */
static bool changed(void)
{
	for (unsigned i = 0; i < THEME_COUNT; i++)
		if (s_work[i] != s_t->get(i))
			return true;
	return false;
}

/* ---------------------------------------------------------------------------------------- the screens */
/* The look of the system's FM RADIO and ABOUT screens: panels with cut corners, keys in badges, the bottom line's keys
 * as accent badges with the last at the right. The app's own frames use the system's colors (COLOR_*), the mock and the
 * swatches the working ones. */
#define KEYS_Y 117u                          /* the bottom line of key badges */

static uint16_t mix(uint16_t b, uint16_t a, unsigned num, unsigned den)
{
	unsigned r = (((b >> 11) & 31u) * (den - num) + ((a >> 11) & 31u) * num) / den;
	unsigned g = (((b >> 5) & 63u) * (den - num) + ((a >> 5) & 63u) * num) / den;
	unsigned l = ((b & 31u) * (den - num) + (a & 31u) * num) / den;

	return (uint16_t)(r << 11 | g << 5 | l);
}

static unsigned slen(const char *s)
{
	unsigned n = 0;

	while (s[n])
		n++;
	return n;
}

/* a box with its corners cut to the color around it */
static void box(uint8_t x, uint8_t y, uint8_t w, uint8_t h, uint16_t fill, uint16_t around)
{
	ST7735S_FillRect(x, y, w, h, fill);
	ST7735S_FillRect(x, y, 1, 1, around);
	ST7735S_FillRect((uint8_t)(x + w - 1), y, 1, 1, around);
	ST7735S_FillRect(x, (uint8_t)(y + h - 1), 1, 1, around);
	ST7735S_FillRect((uint8_t)(x + w - 1), (uint8_t)(y + h - 1), 1, 1, around);
}

/* a word in a badge; the x after it and a gap */
static uint8_t pill(uint8_t x, uint8_t y, const char *t, uint16_t fill, uint16_t fg, uint16_t around)
{
	uint8_t w = (uint8_t)(6u * slen(t) + 3u);

	box(x, y, w, 9, fill, around);
	UI_PrintString(t, (uint8_t)(x + 2), (uint8_t)(y + 1), fg, fill, 1);
	return (uint8_t)(x + w + 3u);
}

/* The bottom line: "MENU TAKE|EXIT BACK", each a key and its word; '_' in a key is a space ("ANY_KEY"). The last of
 * several is at the right. */
static void keys_line(const char *s)
{
	uint8_t x = 1;

	ST7735S_FillRect(0, KEYS_Y - 1u, LCD_WIDTH, 11, COLOR_BG);
	while (*s) {
		char     k[10], w[12];
		unsigned n = 0, m = 0;

		while (*s && *s != ' ' && *s != '|' && n < sizeof k - 1u) {
			k[n++] = *s == '_' ? ' ' : *s;
			s++;
		}
		k[n] = 0;
		while (*s == ' ')
			s++;
		while (*s && *s != '|' && m < sizeof w - 1u)
			w[m++] = *s++;
		w[m] = 0;
		if (*s == '|')
			s++;
		if (!*s && x > 1u)
			x = (uint8_t)(LCD_WIDTH - 6u * (n + m) - 5u);
		x = (uint8_t)(pill(x, KEYS_Y, k, COLOR_ACCENT, COLOR_BG, COLOR_BG) - 1u);
		UI_PrintString(w, x, (uint8_t)(KEYS_Y + 1u), COLOR_DIM, COLOR_BG, 1);
		x = (uint8_t)(x + 6u * m + 5u);
	}
}

/* a message in a panel: its first line as a colored tag, the rest under it */
static void panel_msg(const char *tag, uint16_t c, const char *a, const char *b, const char *d)
{
	uint16_t tint = mix(COLOR_BG, COLOR_ACCENT, 1, 6);
	uint8_t  x = (uint8_t)((LCD_WIDTH - (6u * slen(tag) + 3u)) / 2u);

	box(0, 16, LCD_WIDTH, 56, tint, COLOR_BG);
	(void)pill(x, 21, tag, c, COLOR_BG, tint);
	UI_PrintString(a, 4, 36, COLOR_TEXT, tint, 1);
	UI_PrintString(b, 4, 46, COLOR_TEXT, tint, 1);
	UI_PrintString(d, 4, 56, COLOR_TEXT, tint, 1);
}

static void draw_preview(void)
{
	static const uint8_t bars[4] = { 3, 5, 6, 7 };
	const uint16_t bg = s_work[THEME_BG];

	/* the mock, in a panel of its own background: the main screen's parts in the working colors */
	ST7735S_FillRect(0, PREVIEW_Y, LCD_WIDTH, LCD_HEIGHT - PREVIEW_Y, COLOR_BG);
	box(0, (uint8_t)(PREVIEW_Y + 1u), LCD_WIDTH, (uint8_t)(LCD_HEIGHT - PREVIEW_Y - 1u), bg, COLOR_BG);
	box(0, (uint8_t)(PREVIEW_Y + 1u), LCD_WIDTH, 9, s_work[THEME_BAR], COLOR_BG);
	UI_PrintString("SIDE A", 3, (uint8_t)(PREVIEW_Y + 2u), s_work[THEME_TEXT], s_work[THEME_BAR], 1);
	box(2, 102, 11, 12, s_work[THEME_ACCENT], bg);
	UI_PrintString("A", 5, 104, bg, s_work[THEME_ACCENT], 1);
	UI_PrintString("145.500", 16, 100, s_work[THEME_TEXT], bg, 2);
	for (unsigned i = 0; i < 4; i++)
		ST7735S_FillRect((uint8_t)(114 + 4 * i), (uint8_t)(116 - bars[i]), 2, bars[i], s_work[THEME_FAINT]);
	UI_PrintString("146.940", 2, 117, s_work[THEME_DIM], bg, 1);
	(void)pill(46, 116, "FM", s_work[THEME_INFO], bg, bg);
	UI_PrintString("RX", 66, 117, s_work[THEME_RX], bg, 1);
	UI_PrintString("TX", 80, 117, s_work[THEME_TX], bg, 1);
	UI_PrintString("WARN", 96, 117, s_work[THEME_WARN], bg, 1);
}

static void draw_list(bool full)
{
	/* the ten roles on a panel in the accent's faint tint, as FM RADIO's; the one chosen on an accent bar, each color
	 * on a rounded chip with a rim, so a dark one shows */
	uint16_t tint = mix(COLOR_BG, COLOR_ACCENT, 1, 6), rim = mix(tint, COLOR_TEXT, 1, 4);

	if (full) {
		Clear("THEME+", "");
		box(0, ROW_TOP, LCD_WIDTH, (uint8_t)(ROW_H * THEME_COUNT), tint, COLOR_BG);
	}
	for (unsigned r = 0; r < THEME_COUNT; r++) {
		uint8_t  y = (uint8_t)(ROW_TOP + ROW_H * r);
		bool     sel = r == s_sel;
		uint16_t bg = sel ? COLOR_ACCENT : tint;

		ST7735S_FillRect(1, y, 99, ROW_H, tint);
		if (sel)
			box(1, y, 99, ROW_H, COLOR_ACCENT, tint);
		UI_PrintPadded(s_roles[r], 4, y, COLOR_TEXT, bg, 15);
		box(102, y, 24, (uint8_t)(ROW_H - 1u), rim, tint);
		box(103, (uint8_t)(y + 1), 22, (uint8_t)(ROW_H - 3), s_work[r], rim);
	}
	draw_preview();
}

static void draw_pick(bool full)
{
	uint8_t x, y;

	if (full) {
		Clear(s_roles[s_sel], "PICK");
		UI_PrintString("MOVE", pill(1, 102, "4 6 UP/DN", mix(COLOR_BG, COLOR_ACCENT, 1, 4), COLOR_INFO, COLOR_BG) - 1u, 103,
		               COLOR_DIM, COLOR_BG, 1);   /* as the help screen's keys */
		keys_line("MENU TAKE|EXIT BACK");
	}
	for (unsigned i = 0; i < SWATCHES; i++) {
		x = (uint8_t)(16 + 16 * (i % GRID_X));
		y = (uint8_t)(18 + 16 * (i / GRID_X));
		ST7735S_FillRect(x, y, 16, 16, COLOR_BG);
		box((uint8_t)(x + 1), (uint8_t)(y + 1), 14, 14, s_palette[i], COLOR_BG);
	}
	x = (uint8_t)(16 + 16 * (s_pick % GRID_X));
	y = (uint8_t)(18 + 16 * (s_pick / GRID_X));
	ST7735S_FillRect(x, y, 16, 2, RGB565(255, 255, 255));
	ST7735S_FillRect(x, (uint8_t)(y + 14), 16, 2, RGB565(255, 255, 255));
	ST7735S_FillRect(x, y, 2, 16, RGB565(255, 255, 255));
	ST7735S_FillRect((uint8_t)(x + 14), y, 2, 16, RGB565(255, 255, 255));
}

static void draw_preset(bool full)
{
	static const uint8_t shown[4] = { THEME_BG, THEME_TEXT, THEME_ACCENT, THEME_WARN };   /* the four chips */

	if (full) {
		Clear("PRESETS", "");
		keys_line("MENU USE|EXIT BACK");
	}
	for (unsigned p = 0; p < PRESETS; p++) {
		uint8_t  y = (uint8_t)(14 + 13 * p);
		bool     sel = p == s_presel;
		uint16_t bg = sel ? COLOR_ACCENT : COLOR_BG;
		uint16_t rim = mix(COLOR_BG, COLOR_TEXT, 1, 4);

		ST7735S_FillRect(0, y, LCD_WIDTH, 12, COLOR_BG);
		if (sel)
			box(0, y, LCD_WIDTH, 12, COLOR_ACCENT, COLOR_BG);
		UI_PrintPadded(s_preset_names[p], 3, (uint8_t)(y + 2), COLOR_TEXT, bg, 13);
		box(80, (uint8_t)(y + 2), 46, 8, rim, bg);   /* the four colors on a rim, so a dark one shows */
		for (unsigned k = 0; k < 4; k++)
			ST7735S_FillRect((uint8_t)(81 + 11 * k), (uint8_t)(y + 3), 11, 6, s_presets[p][shown[k]]);
	}
}

static void draw_msg(bool full)
{
	const char *const *m = s_msgs[s_msg];
	uint16_t c = s_msg == M_DARK || s_msg == M_BUSY ? COLOR_TX : s_msg == M_UNSAVED ? COLOR_WARN : COLOR_RX;

	if (!full)
		return;
	Clear("THEME+", "");
	panel_msg(m[0], c, m[1], m[2], m[3]);
	keys_line("MENU BACK|EXIT LEAVE");
}

static void draw_none(void)
{
	Clear("THEME+", "");
	panel_msg("NEEDS A NEWER SYSTEM", COLOR_WARN, "", "UPDATE THE RADIO", "");
	keys_line("EXIT LEAVE");
}

enum { SLOT_OK = 0, SLOT_EMPTY, SLOT_TOO_BIG };

/* What a row of the FONT screen is: the built-in font (0) is always usable; a slot needs a font, and for the menus it
 * has to fit the radio's 6 x 8 cell. The built-in font's cell is the largest a menu row has. */
static uint8_t slot_state(unsigned slot)
{
	char    name[17];
	uint8_t w, h;

	if (slot == 0)
		return SLOT_OK;
	if (!s_fonts || !s_t->font_info(slot, name, &w, &h))
		return SLOT_EMPTY;
	if (s_ftarget == T_MENUS && (w > 6 || h > 8))
		return SLOT_TOO_BIG;
	return SLOT_OK;
}

static bool font_ok(unsigned slot)
{
	return slot_state(slot) == SLOT_OK;
}

/* The next row of the FONT screen that can be chosen: an empty or too big slot is listed, and stepped over. */
static uint8_t font_next(uint8_t from, int dir)
{
	uint8_t s = from;

	for (unsigned i = 0; i < 3; i++) {
		s = (uint8_t)((s + 3 + (unsigned)dir) % 3);
		if (font_ok(s))
			return s;
	}
	return from;
}

/* NAME or MENUS: the selection goes to what that setting has now. */
static void font_target(uint8_t t)
{
	unsigned active;

	if (s_ftarget == t)
		return;
	s_ftarget = t;
	active = t == T_MENUS ? (s_sysfonts ? s_t->sysfont_get() : 0) : s_t->font_get();
	s_fontsel = (uint8_t)(active <= 2 && font_ok(active) ? active : 0);
	s_dirty = true;
}

static void font_row(uint8_t slot, uint8_t y, bool sel)
{
	char     name[17], t[8], *o;
	uint8_t  w = 0, h = 0, st = slot_state(slot);
	uint16_t bg = sel ? COLOR_ACCENT : COLOR_BG;

	ST7735S_FillRect(0, y, LCD_WIDTH, 12, COLOR_BG);   /* the row is cleared too, so a moved bar leaves nothing */
	if (sel)
		box(0, y, LCD_WIDTH, 12, COLOR_ACCENT, COLOR_BG);
	if (slot == 0) {
		UI_PrintPadded("BUILT-IN", 3, (uint8_t)(y + 2), COLOR_TEXT, bg, 13);
		return;
	}
	if (st != SLOT_OK) {
		UI_PrintPadded(st == SLOT_EMPTY ? "EMPTY" : "TOO BIG", 3, (uint8_t)(y + 2), COLOR_DIM, bg, 13);
		return;
	}
	s_t->font_info(slot, name, &w, &h);
	for (char *p = name; *p; p++)             /* the radio's own font has no small letters */
		if (*p >= 'a' && *p <= 'z')
			*p = (char)(*p - 'a' + 'A');
	UI_PrintPadded(name, 3, (uint8_t)(y + 2), COLOR_TEXT, bg, 13);
	if (w) {                                  /* its size as a tag at the right */
		o = PutInt(t, w);
		*o++ = 'X';
		o = PutInt(o, h);
		*o = 0;
		(void)pill((uint8_t)(LCD_WIDTH - 6u * slen(t) - 5u), (uint8_t)(y + 1), t, mix(COLOR_BG, COLOR_ACCENT, 1, 4),
		           COLOR_INFO, bg);
	}
}

/* what the choice is for, as two tags: the one chosen in the accent */
static void font_targets(void)
{
	uint16_t off = mix(COLOR_BG, COLOR_ACCENT, 1, 4);
	uint8_t  x;

	ST7735S_FillRect(0, 13, LCD_WIDTH, 11, COLOR_BG);
	UI_PrintString("4/6", 3, 15, COLOR_DIM, COLOR_BG, 1);
	x = pill(26, 14, "NAME", s_ftarget == T_NAME ? COLOR_ACCENT : off, s_ftarget == T_NAME ? COLOR_BG : COLOR_DIM, COLOR_BG);
	(void)pill(x, 14, "MENUS", s_ftarget == T_MENUS ? COLOR_ACCENT : off, s_ftarget == T_MENUS ? COLOR_BG : COLOR_DIM,
	           COLOR_BG);
}

static void draw_font(bool full)
{
	if (!s_fonts) {
		Clear("FONT", "");
		panel_msg("NEEDS A NEWER SYSTEM", COLOR_WARN, "", "UPDATE THE RADIO", "");
		keys_line("EXIT BACK");
		return;
	}
	if (full) {
		Clear("FONT", s_ftarget == T_MENUS ? "MENUS" : "NAME");   /* the title says what the choice is for */
		keys_line("MENU USE|EXIT BACK");
	}
	font_targets();
	if (!s_sysfonts && s_ftarget == T_MENUS) {                 /* revision 2: the name's font only */
		ST7735S_FillRect(0, 26, LCD_WIDTH, 88, COLOR_BG);
		UI_PrintString("NEEDS A NEWER SYSTEM", 3, 40, COLOR_WARN, COLOR_BG, 1);
		UI_PrintString("UPDATE THE RADIO", 3, 52, COLOR_DIM, COLOR_BG, 1);
		return;
	}
	for (unsigned slot = 0; slot < 3; slot++)
		font_row((uint8_t)slot, (uint8_t)(28 + 14 * slot), slot == s_fontsel);
}

/* ---------------------------------------------------------------------------------------- writing */
/* set takes all ten at once. False can mean the contrast rule, a transmission or programming, or the one-second
 * gap between writes: say which, as far as the app can tell. */
static void do_apply(void)
{
	if (s_t->set(s_work, THEME_COUNT)) {
		s_msg = M_APPLIED;
		s_confirm = false;
	} else
		s_msg = readable() ? M_BUSY : M_DARK;
	s_phase = P_MSG;
	s_clear = true;
}

static void do_reset(void)
{
	if (!s_t->reset()) {
		s_msg = M_BUSY;
	} else {
		for (unsigned i = 0; i < THEME_COUNT; i++)
			s_work[i] = s_t->get(i);
		s_msg = M_RESET;
		s_confirm = false;
	}
	s_phase = P_MSG;
	s_clear = true;
}

/* ---------------------------------------------------------------------------------------- the app */
static bool table_ok(const ThemeFeature_t *f)
{
	return f && f->size >= offsetof(ThemeFeature_t, reset) + sizeof(f->reset);
}

static void enter(void)
{
	const ThemeFeature_t *f1 = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 1);
	const ThemeFeature_t *f2 = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 2);
	const ThemeFeature_t *f3 = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 3);

	/* revision 2 adds the channel name's font, revision 3 the system font; a revision 1 system still gives the colors */
	s_t = table_ok(f1) ? f1 : 0;
	s_fonts = s_t && f2 && f2->size >= offsetof(ThemeFeature_t, font_info) + sizeof(f2->font_info);
	s_sysfonts = s_fonts && f3 && f3->size >= offsetof(ThemeFeature_t, sysfont_set) + sizeof(f3->sysfont_set);
	s_phase = P_LIST;
	s_sel = s_pick = s_presel = s_msg = s_fontsel = 0;
	s_ftarget = T_NAME;
	s_dirty = s_clear = true;
	s_confirm = false;
	if (s_t)
		for (unsigned i = 0; i < THEME_COUNT; i++)
			s_work[i] = s_t->get(i);
	if (s_fonts) {
		unsigned active = s_t->font_get();
		s_fontsel = (uint8_t)(active <= 2 ? active : 0);
	}
}

static void leave(void) { }

static AppsResult_t key(KEY_Code_t k)
{
	int d = KEY_Digit(k);

	if (!s_t)
		return k == KEY_ACT_EXIT ? APPS_EXIT : APPS_STAY;
	if (k == KEY_ACT_EXIT) {
		if (s_phase == P_PICK || s_phase == P_PRESET || s_phase == P_FONT) {
			s_phase = P_LIST;
			s_clear = true;
			return APPS_STAY;
		}
		if (changed() && !s_confirm) {
			s_confirm = true;
			s_msg = M_UNSAVED;
			s_phase = P_MSG;
			s_clear = true;
			return APPS_STAY;
		}
		return APPS_EXIT;
	}
	if (s_phase == P_MSG) {
		s_phase = P_LIST;
		s_clear = true;
		return APPS_STAY;
	}
	if (s_phase == P_PICK) {
		if (k == KEY_ACT_MENU) {
			s_work[s_sel] = s_palette[s_pick];
			s_phase = P_LIST;
			s_clear = true;
		} else if (k == KEY_ACT_UP) {
			s_pick = (uint8_t)((s_pick + SWATCHES - GRID_X) % SWATCHES);
			s_dirty = true;
		} else if (k == KEY_ACT_DOWN) {
			s_pick = (uint8_t)((s_pick + GRID_X) % SWATCHES);
			s_dirty = true;
		} else if (d == 4) {
			s_pick = (uint8_t)((s_pick + SWATCHES - 1) % SWATCHES);
			s_dirty = true;
		} else if (d == 6) {
			s_pick = (uint8_t)((s_pick + 1) % SWATCHES);
			s_dirty = true;
		}
		return APPS_STAY;
	}
	if (s_phase == P_FONT) {
		if (!s_fonts)                 /* a system of revision 1: the screen says so, and nothing here writes */
			return APPS_STAY;
		if (d == 4 || d == 6) {       /* LEFT and RIGHT, as the palette's columns */
			font_target(d == 6 ? T_MENUS : T_NAME);
			s_clear = true;           /* the title says NAME or MENUS: drawn again whole */
			s_dirty = true;
		} else if (k == KEY_ACT_MENU || d == 2) {
			if (s_ftarget == T_MENUS && !s_sysfonts) {
				/* a revision 2 system: nothing to set here, and the screen says why */
			} else if (font_ok(s_fontsel)) {
				s_msg = (s_ftarget == T_MENUS ? s_t->sysfont_set(s_fontsel) : s_t->font_set(s_fontsel))
				        ? (s_ftarget == T_MENUS ? M_SYSFONT : M_FONT) : M_BUSY;
				s_phase = P_MSG;
				s_clear = true;
			}
		} else if (k == KEY_ACT_UP) {
			s_fontsel = font_next(s_fontsel, -1);
			s_dirty = true;
		} else if (k == KEY_ACT_DOWN) {
			s_fontsel = font_next(s_fontsel, 1);
			s_dirty = true;
		}
		return APPS_STAY;
	}
	if (s_phase == P_PRESET) {
		if (k == KEY_ACT_MENU) {
			for (unsigned i = 0; i < THEME_COUNT; i++)
				s_work[i] = s_presets[s_presel][i];
			s_phase = P_LIST;
			s_clear = true;
		} else if (k == KEY_ACT_UP) {
			s_presel = (uint8_t)((s_presel + PRESETS - 1) % PRESETS);
			s_dirty = true;
		} else if (k == KEY_ACT_DOWN) {
			s_presel = (uint8_t)((s_presel + 1) % PRESETS);
			s_dirty = true;
		}
		return APPS_STAY;
	}
	if (k == KEY_ACT_MENU) {
		s_phase = P_PICK;
		s_pick = 0;
		for (unsigned i = 0; i < SWATCHES; i++)
			if (s_palette[i] == s_work[s_sel]) {
				s_pick = (uint8_t)i;
				break;
			}
		s_clear = true;
	} else if (k == KEY_ACT_UP) {
		s_sel = (uint8_t)((s_sel + THEME_COUNT - 1) % THEME_COUNT);
		s_dirty = true;
	} else if (k == KEY_ACT_DOWN) {
		s_sel = (uint8_t)((s_sel + 1) % THEME_COUNT);
		s_dirty = true;
	} else if (d == 1) {
		s_phase = P_PRESET;
		s_presel = 0;
		s_clear = true;
	} else if (d == 4) {
		s_ftarget = T_NAME;           /* the FONT screen opens on the channel name's font */
		if (s_fonts && !font_ok(s_fontsel))
			s_fontsel = 0;
		s_phase = P_FONT;
		s_clear = true;
	} else if (d == 2) {
		do_apply();
	} else if (d == 3) {
		do_reset();
	}
	return APPS_STAY;
}

static AppsResult_t tick(bool full)
{
	if (!s_t) {
		if (full || s_clear) {
			draw_none();
			s_clear = false;
		}
		return APPS_STAY;
	}
	full = full || s_clear;
	if (full || s_dirty) {
		if (s_phase == P_PICK)
			draw_pick(full);
		else if (s_phase == P_PRESET)
			draw_preset(full);
		else if (s_phase == P_FONT)
			draw_font(full);
		else if (s_phase == P_MSG)
			draw_msg(full);
		else
			draw_list(full);
		s_clear = s_dirty = false;
	}
	return APPS_STAY;
}

USER_APP("THEME+", enter, key, tick, leave,
	"UP/DN   CHOOSE A ROLE\n"
	"MENU    PICK ITS COLOR\n"
	"1       PRESETS\n"
	"2       APPLY\n"
	"3       DEFAULTS\n"
	"4       FONTS: NAME, MENUS\n"
	"EXIT    LEAVE");
