/* ZONES: the selected side's zone, from the MMZ1 table Codeplug Studio writes at external 0xC000, and the table
 * itself: zones added, renamed and deleted.
 *
 * The system keeps each side's zone (SYS_FEATURE_ZONE, get and set). This app reads the table itself, with the
 * same rules as the system's ZONES_Check, lists every zone (one with no filled channel in gray), and sets the
 * selected side only. The title names that side. No key changes side. The table is written through the system
 * (revision 2's write), which checks it, fills in the CRC and writes the header last; on an older system the app
 * only reads.
 *
 * Screen 1: ALL CHANNELS, then each zone ("03 HILLS 12", the number in a badge), nine rows. UP/DOWN move, 0-9 jump (two digits for 10-24),
 * MENU sets the zone and leaves, V/M opens screen 2, * the zone's actions, EXIT leaves with nothing changed. The
 * bottom line is the keys as badges, or a notice while there is one. 2.4: the system's look, as THEME+.
 * Screen 2: that zone's filled channels ("012 CITY RPTR", or the frequency when the channel has no name). MENU sets
 * the zone and leaves on that channel. EXIT goes back to the list.
 * Actions (*): ADD A ZONE (named on the keypad, up to 12 characters), RENAME and DELETE the selected zone, and
 * UNDO LAST CHANGE (the table before the last write is kept while the app is open; undo again puts the change back).
 * DELETE asks first. It takes the zone out of the table, the later zones move up one, and no channel is touched.
 * A side that is on VFO is not set: MENU says so. */
#include <stddef.h>
#include "app/userapp.h"
#include "driver/extflash.h"
#include "app/scratch.h"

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

#define APP_VERSION "2.4"

#define SLOTS   999u
#define MAXZ    24u
#define NAMES   0x200u
#define MAPS    0x400u
#define ROWS    9                           /* the zones: 9 rows; the bottom line the keys, or a notice */
#define CROWS   7                           /* a zone's channels: 7 rows, then the chosen one's frequency */

enum { T_NO = 0, T_NONE, T_BAD, T_OK, T_REFUSED };
enum { P_READ = 0, P_LIST, P_CHANS, P_ACT, P_NAME, P_DEL };
enum { A_ADD, A_RENAME, A_DELETE, A_UNDO };

/* SYS_FEATURE_ZONE as revision 2 has it (the personal build's zone writing). The site's headers have revision 1,
 * without write, so the app has its own copy: the same members at the same places. */
typedef struct {
	uint16_t size, rev;
	unsigned (*get)(unsigned side);
	bool     (*set)(unsigned zone);
	bool     (*write)(const uint8_t *sector);   /* revision 2 */
} ZoneTable_t;
static const ZoneTable_t *s_z;
static uint8_t  s_state, s_phase;
static uint8_t  s_n;
static uint16_t s_live[MAXZ];
static uint8_t  s_liveset[125];
static uint16_t s_slot;
static uint8_t  s_row[MAXZ + 1];
static uint8_t  s_rows, s_sel, s_top;
static char     s_side;                     /* 'A' or 'B': the selected side when the app opened */
static uint8_t  s_typed;
static uint32_t s_typed_at;
static bool     s_changed, s_clear;
static const char *s_note;                  /* the bottom row for a while: "SAVED", "SIDE A IS ON VFO" */
static uint16_t s_note_color;
static uint32_t s_note_at;
static bool     s_zw;                       /* the system writes the table (the zone feature's revision 2) */
static bool     s_undo;                     /* scratch's second 4 KB: the table before the last write */
static uint8_t  s_act, s_acts, s_actv[4];   /* the actions: the one chosen, how many, which */
static uint8_t  s_actz;                     /* the zone they are for (1-based), 0 for none */
static uint8_t  s_edit;                     /* typing: 0 a new zone, else the zone renamed */
static char     s_name[13];
static TextEntry_t s_te;
static uint8_t *s_sec;                      /* scratch: the table being written, then the one before it */
static uint8_t  s_map[125];                 /* screen 2: this zone's filled members */
static uint8_t  s_czone;
static int      s_csel, s_ctop;
static uint8_t  s_cdig;
static int      s_cnum;

/* ------------------------------------------------------------------------------------------ the table */
static uint16_t crc16(uint16_t crc, const uint8_t *p, unsigned n)
{
	while (n--) {
		crc ^= (uint16_t)(*p++ << 8);
		for (int i = 0; i < 8; i++)
			crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
	}
	return crc;
}

static unsigned ones(const uint8_t *p, unsigned n)
{
	unsigned k = 0;

	while (n--)
		for (uint8_t v = *p++; v; v &= (uint8_t)(v - 1))
			k++;
	return k;
}

static bool all_ff(const uint8_t *p, unsigned n)
{
	while (n--)
		if (*p++ != 0xFF)
			return false;
	return true;
}

/* a name's 12 bytes: 1 to 12 characters 0x20-0x7E, then only 00. Bytes 12-15 of the record are not checked. */
static bool name_ok(const uint8_t *p)
{
	unsigned n = 0;

	while (n < 12 && p[n] >= 0x20 && p[n] <= 0x7E)
		n++;
	if (!n)
		return false;
	for (unsigned i = n; i < 12; i++)
		if (p[i])
			return false;
	return true;
}

/* ZONES_Check's rules (store/zones.c): magic, version, count, byte 6, slot count 999, names, bitmap pad, CRC.
 * Byte 7 and bytes 10-61 are not checked. All FF is no table; a count of 0 that passes is no zones. */
static unsigned check_table(void)
{
	uint8_t b[64];
	uint16_t crc, want;
	unsigned count;

	EXTFLASH_Read(0xC000u, b, 64);
	if (all_ff(b, 64))
		return T_NONE;
	count = b[5];
	if (b[0] != 'M' || b[1] != 'M' || b[2] != 'Z' || b[3] != '1' || b[4] != 1 || count > MAXZ || b[6]
	    || (unsigned)(b[8] | b[9] << 8) != SLOTS)
		return T_BAD;
	want = (uint16_t)(b[62] | b[63] << 8);
	crc = crc16(0, b, 62);
	for (unsigned z = 0; z < count; z++) {
		EXTFLASH_Read(0xC000u + NAMES + 16u * z, b, 16);
		if (!name_ok(b))
			return T_BAD;
		crc = crc16(crc, b, 16);
	}
	for (unsigned z = 0; z < count; z++)
		for (unsigned at = 0; at < 128u; at += 64u) {
			EXTFLASH_Read(0xC000u + MAPS + 128u * z + at, b, 64);
			if (at && ((b[60] & 0x80u) || b[61] || b[62] || b[63]))
				return T_BAD;
			crc = crc16(crc, b, 64);
		}
	if (crc != want)
		return T_BAD;
	s_n = (uint8_t)count;
	return count ? T_OK : T_NO;
}

static bool members(unsigned i, uint8_t m[125])
{
	uint8_t b[64];

	EXTFLASH_Read(0xC000u + MAPS + 128u * i, b, 64);
	for (unsigned k = 0; k < 64; k++)
		m[k] = b[k];
	EXTFLASH_Read(0xC000u + MAPS + 128u * i + 64u, b, 64);
	for (unsigned k = 0; k < 61; k++)
		m[64 + k] = b[k];
	return true;
}

/* ------------------------------------------------------------------------------------------ the channels */
static void read_live(void)
{
	for (unsigned k = 0; k < 64 && s_slot < SLOTS; k++, s_slot++) {
		Channel_t c;

		if (CHANNEL_Load((uint16_t)s_slot, &c))
			s_liveset[s_slot >> 3] |= (uint8_t)(1u << (s_slot & 7));
	}
	if (s_slot < SLOTS)
		return;
	for (unsigned i = 0; i < s_n; i++) {
		uint8_t m[125];

		s_live[i] = 0;
		if (!members(i, m))
			continue;
		for (unsigned j = 0; j < 125; j++)
			m[j] &= s_liveset[j];
		s_live[i] = (uint16_t)ones(m, 125);
	}
}

static unsigned side_i(void) { return s_side == 'B' ? 1u : 0u; }

static char *name_of(unsigned zone, char *b)
{
	uint8_t r[16];
	unsigned i = 0;

	if (!zone)
		return Put(b, "ALL CHANNELS");
	EXTFLASH_Read(0xC000u + NAMES + 16u * (zone - 1u), r, 16);
	for (; i < 12 && r[i]; i++)
		b[i] = (char)r[i];
	b[i] = 0;
	return b + i;
}

static void build_rows(void)                /* every zone, the empty ones too: a zone just added is one */
{
	s_rows = 1;
	s_row[0] = 0;
	for (unsigned i = 0; i < s_n; i++)
		s_row[s_rows++] = (uint8_t)(i + 1);
}

static int find_row(unsigned zone)
{
	for (unsigned r = 0; r < s_rows; r++)
		if (s_row[r] == zone)
			return (int)r;
	return -1;
}

static void follow(void)
{
	if (s_sel < s_top)
		s_top = s_sel;
	if (s_sel >= s_top + ROWS)
		s_top = (uint8_t)(s_sel - ROWS + 1);
}

static void go_to(unsigned zone)
{
	int r = find_row(zone);

	if (r >= 0) {
		s_sel = (uint8_t)r;
		follow();
	}
}

/* ------------------------------------------------------------------------------------- the system's look (2.4)
 * As THEME+ and the radio's own screens: numbers in badges, the row chosen on an accent bar, the keys as badges on
 * the bottom line, messages and the frequency in panels in the accent's faint tint, notes in amber. */
#define LIST_Y  13u                         /* the first row */
#define ROW_H   11u
#define KEYS_Y  117u                        /* the bottom line of key badges */

static uint16_t mix(uint16_t b, uint16_t a, unsigned num, unsigned den)
{
	unsigned r = (((b >> 11) & 31u) * (den - num) + ((a >> 11) & 31u) * num) / den;
	unsigned g = (((b >> 5) & 63u) * (den - num) + ((a >> 5) & 63u) * num) / den;
	unsigned l = ((b & 31u) * (den - num) + (a & 31u) * num) / den;

	return (uint16_t)(r << 11 | g << 5 | l);
}

static uint16_t tint(void) { return mix(COLOR_BG, COLOR_ACCENT, 1, 6); }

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

/* The bottom line: "MENU USE|EXIT BACK", each a key and its word. The last of several is at the right. A notice, while
 * there is one, in a tag of its color instead. */
static void keys_line(const char *s)
{
	uint8_t x = 1;

	ST7735S_FillRect(0, KEYS_Y - 1u, LCD_WIDTH, 11, COLOR_BG);
	if (s_note) {
		(void)pill(1, KEYS_Y, s_note, s_note_color, COLOR_BG, COLOR_BG);
		return;
	}
	while (*s) {
		char     k[8], w[10];
		unsigned n = 0, m = 0;

		while (*s && *s != ' ' && *s != '|' && n < sizeof k - 1u)
			k[n++] = *s++;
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

/* typing a number: "GO TO" in a badge, the digits after it */
static void typed_line(int n)
{
	char b[6], *p;
	uint8_t x;

	ST7735S_FillRect(0, KEYS_Y - 1u, LCD_WIDTH, 11, COLOR_BG);
	x = (uint8_t)(pill(1, KEYS_Y, "GO TO", COLOR_ACCENT, COLOR_BG, COLOR_BG) - 1u);
	p = PutInt(b, n);
	Put(p, "_");
	UI_PrintString(b, x, (uint8_t)(KEYS_Y + 1u), COLOR_TEXT, COLOR_BG, 1);
}

/* a message in a panel: its first line as a colored tag, the rest under it */
static void panel_msg(const char *tag, uint16_t c, const char *a, const char *b, const char *d)
{
	uint16_t t = tint();
	uint8_t  x = (uint8_t)((LCD_WIDTH - (6u * slen(tag) + 3u)) / 2u);

	box(0, 16, LCD_WIDTH, 56, t, COLOR_BG);
	(void)pill(x, 21, tag, c, COLOR_BG, t);
	UI_PrintString(a, 4, 36, COLOR_TEXT, t, 1);
	UI_PrintString(b, 4, 46, COLOR_TEXT, t, 1);
	UI_PrintString(d, 4, 56, COLOR_TEXT, t, 1);
}

/* a note, as the key help's: an amber mark and amber text */
static void amber(uint8_t y, const char *t)
{
	ST7735S_FillRect(0, (uint8_t)(y + 1u), 2, 4, COLOR_WARN);
	UI_PrintString(t, 4, y, COLOR_WARN, COLOR_BG, 1);
}

/* A row of a list: its number in a badge ("" none), the name, the side's badge on the side's own zone, the count at the
 * right. num NULL: the row cleared. */
static void list_row(unsigned r, const char *num, const char *name, uint16_t c, bool sel, char side, const char *right)
{
	uint8_t  y = (uint8_t)(LIST_Y + ROW_H * r), x = 4;
	uint16_t bg = sel ? COLOR_ACCENT : COLOR_BG;

	ST7735S_FillRect(0, y, LCD_WIDTH, ROW_H, COLOR_BG);
	if (!num)
		return;
	if (sel)
		box(0, y, LCD_WIDTH, ROW_H, COLOR_ACCENT, COLOR_BG);
	if (*num)
		x = pill(2, (uint8_t)(y + 1u), num, sel ? COLOR_BG : mix(COLOR_BG, COLOR_ACCENT, 1, 4), sel ? COLOR_ACCENT : COLOR_INFO, bg);
	UI_PrintString(name, x, (uint8_t)(y + 2u), sel ? COLOR_TEXT : c, bg, 1);
	x = (uint8_t)(125u - 6u * slen(right));
	UI_PrintString(right, x, (uint8_t)(y + 2u), sel ? COLOR_TEXT : COLOR_DIM, bg, 1);
	if (side) {
		char t[2] = { side, 0 };

		(void)pill((uint8_t)(x - 13u), (uint8_t)(y + 1u), t, sel ? COLOR_BG : COLOR_RX, sel ? COLOR_RX : COLOR_BG, bg);
	}
}

static void note(const char *t, uint16_t color)
{
	s_note = t;
	s_note_color = color;
	s_note_at = gAppsUptimeMs;
	s_changed = true;
}

static void side_title(char *b)
{
	Put(Put(b, "SIDE "), s_side == 'B' ? "B ZONE" : "A ZONE");
}

/* "[03] HILLS     [A] 12": the number in a badge, the side's own zone with the side's badge, the filled count at the
 * right; a zone with no filled channel in gray */
static void draw_list(bool full)
{
	char title[16], corner[8], name[14], num[3], cnt[4], *p;
	unsigned cur = s_z->get(side_i());

	side_title(title);
	if (full)
		Clear(title, "");
	p = PutInt(corner, s_sel + 1);
	*p++ = '/';
	PutInt(p, s_rows);
	UI_TitleBar(title, corner);
	for (unsigned r = 0; r < ROWS; r++) {
		unsigned i = s_top + r, z;

		if (i >= s_rows) {
			list_row(r, 0, "", COLOR_TEXT, false, 0, "");
			continue;
		}
		z = s_row[i];
		num[0] = (char)('0' + z / 10);
		num[1] = (char)('0' + z % 10);
		num[2] = 0;
		name_of(z, name);
		cnt[0] = 0;
		if (z)
			PutInt(cnt, s_live[z - 1]);
		list_row(r, num, name, z && !s_live[z - 1] ? COLOR_DIM : COLOR_TEXT, i == s_sel, z == cur ? s_side : 0, cnt);
	}
	if (s_typed)
		typed_line(s_typed);
	else
		keys_line(s_zw ? "MENU USE|V/M CH|* EDIT" : "MENU USE|V/M CH");
}

static void message(const char *tag, uint16_t c, const char *b, const char *d, const char *e)
{
	char title[16];

	side_title(title);
	Clear(s_z ? title : "ZONES+", "");
	panel_msg(tag, c, b, d, e);
	keys_line("EXIT LEAVE");
}

static void draw_state(void)
{
	if (!s_z)
		message("NO ZONE SUPPORT", COLOR_WARN, "IN THIS SYSTEM", "", "");
	else if (!gAppsFlashOk)
		message("NO FLASH", COLOR_TX, "", "", "");
	else if (s_state == T_BAD)
		message("ZONE TABLE IS BAD", COLOR_TX, "WRITE IT AGAIN", "WITH THE CPS OR", "CODEPLUG STUDIO");
	else if (s_state == T_REFUSED)
		message("NOT TAKEN", COLOR_WARN, "THE RADIO HAS NOT", "TAKEN THIS TABLE.", "RESTART IT");
	else if (s_phase == P_READ)
		message("READING CHANNELS", COLOR_ACCENT, "", "", "");
	else if (s_zw)
		message("NO ZONES YET", COLOR_ACCENT, "* ADDS ONE", "", "");
	else
		message("NO ZONES", COLOR_DIM, "WRITE ZONES WITH THE", "CPS OR CODEPLUG", "STUDIO");
}

/* ------------------------------------------------------------------------------------------ a zone's channels */
static bool map_on(unsigned n) { return n < SLOTS && (s_map[n >> 3] >> (n & 7) & 1u); }

static int next_ch(int n, int dir)
{
	if (n < 0 && dir < 0)
		n = 0;
	for (unsigned k = 1; k <= SLOTS; k++) {
		int m = (n + dir * (int)k) % (int)SLOTS;
		if (m < 0)
			m += (int)SLOTS;
		if (map_on((unsigned)m))
			return m;
	}
	return -1;
}

static void follow_ch(void)
{
	int n = s_ctop, k = 0;

	if (s_ctop < 0 || s_csel < s_ctop) {
		s_ctop = s_csel;
		return;
	}
	while (n >= 0 && n != s_csel && k < CROWS - 1) {
		int nx = next_ch(n, +1);
		if (nx < 0 || nx <= n)
			break;
		n = nx;
		k++;
	}
	if (n != s_csel) {
		int t = s_csel;
		for (int i = 0; i < CROWS - 1; i++) {
			int p = next_ch(t, -1);
			if (p < 0 || p >= t)
				break;
			t = p;
		}
		s_ctop = t;
	}
}

static bool open_chans(unsigned zone)
{
	uint8_t m[125];
	int cur, first;

	if (!zone)
		return false;
	members(zone - 1u, m);
	for (unsigned j = 0; j < 125; j++)
		s_map[j] = (uint8_t)(m[j] & s_liveset[j]);
	first = next_ch(-1, +1);
	if (first < 0)
		return false;
	cur = APP_Channel();
	s_czone = (uint8_t)zone;
	s_csel = cur >= 0 && map_on((unsigned)cur) ? cur : first;
	s_ctop = -1;
	follow_ch();
	s_cdig = 0;
	s_phase = P_CHANS;
	s_changed = s_clear = true;
	return true;
}

/* "[012] CITY RPTR", or the frequency when the channel has no name; the chosen one's frequency large under the list */
static void draw_chans(bool full)
{
	char      title[16], num[4], name[14], f[12];
	int       n = s_ctop;
	uint32_t  rx = 0;
	uint16_t  t = tint();

	name_of(s_czone, title);
	if (full)
		Clear(title, "");
	for (unsigned r = 0; r < CROWS; r++) {
		Channel_t c;
		unsigned  k;

		if (n < 0 || !CHANNEL_Load((uint16_t)n, &c)) {
			list_row(r, 0, "", COLOR_TEXT, false, 0, "");
			n = -1;
			continue;
		}
		k = (unsigned)n + 1u;
		num[0] = (char)('0' + k / 100u);
		num[1] = (char)('0' + k / 10u % 10u);
		num[2] = (char)('0' + k % 10u);
		num[3] = 0;
		if (c.name[0]) {
			unsigned i = 0;

			for (; i < 12 && c.name[i]; i++)
				name[i] = c.name[i];
			name[i] = 0;
		} else
			APPS_FormatMhz(name, c.rx);
		if (n == s_csel)
			rx = c.rx;
		list_row(r, num, name, COLOR_TEXT, n == s_csel, 0, "");
		{
			int nx = next_ch(n, +1);
			n = nx > n ? nx : -1;
		}
	}
	box(0, 92, LCD_WIDTH, 22, t, COLOR_BG);
	if (rx) {
		APPS_FormatMhz(f, rx);
		UI_PrintString(f, 4, 96, COLOR_TEXT, t, 2);
		UI_PrintString("MHZ", 106, 103, COLOR_DIM, t, 1);
	}
	if (s_cdig)
		typed_line(s_cnum);
	else
		keys_line("MENU USE|EXIT BACK");
}

/* MENU. On VFO, say so and set nothing. set false: the radio has not taken the table. */
static AppsResult_t pick(unsigned zone, int channel)
{
	if (!APP_ChannelMode()) {
		note(s_side == 'B' ? "SIDE B IS ON VFO" : "SIDE A IS ON VFO", COLOR_WARN);
		return APPS_STAY;
	}
	if (zone && !s_live[zone - 1u]) {          /* the system takes only a zone with a filled channel */
		note("THE ZONE IS EMPTY", COLOR_WARN);
		return APPS_STAY;
	}
	if (!s_z->set(zone)) {
		s_state = T_REFUSED;
		s_phase = P_LIST;
		s_clear = true;
		return APPS_STAY;
	}
	if (channel >= 0) {
		gAppsChannel = channel;
		return APPS_CHANNEL;
	}
	return APPS_EXIT;
}

/* ------------------------------------------------------------------------------------------ writing */
/* The table as it is into scratch, and a copy for undo after it; no table yet (or none that passes): a new one. */
static bool begin(void)
{
	uint32_t len = 0;

	s_sec = SCRATCH_Get(&len);
	if (!s_sec || len < 8192u)
		return false;
	EXTFLASH_Read(0xC000u, s_sec, 4096u);
	memcpy(s_sec + 4096, s_sec, 4096u);
	if (s_state != T_OK)
		memset(s_sec, 0, 4096u);
	return true;
}

static void recount(void)
{
	for (unsigned i = 0; i < s_n; i++) {
		uint8_t m[125];

		members(i, m);
		for (unsigned j = 0; j < 125; j++)
			m[j] &= s_liveset[j];
		s_live[i] = (uint16_t)ones(m, 125);
	}
}

/* The table read again after a write, with zone sel (1-based, 0 ALL) selected. */
static void reload(unsigned sel)
{
	s_state = (uint8_t)check_table();
	if (s_state != T_OK)
		s_n = 0;
	recount();
	build_rows();
	s_sel = s_top = 0;
	go_to(sel);
	s_phase = P_LIST;
	s_changed = s_clear = true;
}

/* s_sec written; undoable: what was there before is a table to go back to. */
static bool commit(unsigned sel, bool undoable)
{
	bool ok = s_z->write(s_sec);

	if (ok)
		s_undo = undoable;
	reload(sel);
	note(ok ? "SAVED" : "SAVE FAILED", ok ? COLOR_RX : COLOR_TX);
	return ok;
}

static void put_name(unsigned i, const char *name)
{
	uint8_t *p = s_sec + NAMES + 16u * i;

	memset(p, 0, 16);
	for (unsigned k = 0; k < 12u && name[k]; k++)
		p[k] = (uint8_t)name[k];
}

static void save_name(void)
{
	unsigned len = 0, i;
	bool undoable = s_state == T_OK || s_state == T_NO;

	while (len < 12u && s_name[len])
		len++;
	while (len && s_name[len - 1u] == ' ')
		s_name[--len] = 0;
	if (!len) {
		s_phase = P_LIST;
		s_clear = true;
		note("NO NAME: NOT SAVED", COLOR_WARN);
		return;
	}
	if (!begin()) {
		s_phase = P_LIST;
		s_clear = true;
		note("NO ROOM TO WORK", COLOR_TX);
		return;
	}
	if (s_edit) {
		put_name(s_edit - 1u, s_name);
		commit(s_edit, undoable);
		return;
	}
	i = s_n;
	put_name(i, s_name);
	memset(s_sec + MAPS + 128u * i, 0, 128);
	s_sec[5] = (uint8_t)(i + 1u);
	commit(i + 1u, undoable);
}

/* Zone z (1-based) out of the table: the later ones move up one. Its channels stay as they are. The selected side
 * follows: in z it is in all channels after, in a later zone it moves with it. */
static void delete_zone(unsigned z)
{
	unsigned i = z - 1u, n = s_n, cur = s_z->get(side_i());

	if (!z || z > n || !begin()) {
		s_phase = P_LIST;
		s_clear = true;
		note("NOT DELETED", COLOR_TX);
		return;
	}
	for (unsigned k = i; k + 1u < n; k++) {
		memcpy(s_sec + NAMES + 16u * k, s_sec + NAMES + 16u * (k + 1u), 16);
		memcpy(s_sec + MAPS + 128u * k, s_sec + MAPS + 128u * (k + 1u), 128);
	}
	memset(s_sec + NAMES + 16u * (n - 1u), 0, 16);
	memset(s_sec + MAPS + 128u * (n - 1u), 0, 128);
	s_sec[5] = (uint8_t)(n - 1u);
	if (!commit(z < n ? z : z - 1u, true))
		return;
	if (cur == z)
		s_z->set(0);
	else if (cur > z)
		s_z->set(cur - 1u);
}

static void undo(void)
{
	uint32_t len = 0;

	s_sec = SCRATCH_Get(&len);
	if (!s_undo || !s_sec || len < 8192u)
		return;
	memcpy(s_sec, s_sec + 4096, 4096u);
	EXTFLASH_Read(0xC000u, s_sec + 4096, 4096u);   /* and what is there now: undo again puts it back */
	commit(s_row[s_sel], s_state == T_OK || s_state == T_NO);
}

/* ------------------------------------------------------------------------------------------ the actions */
static void open_act(void)
{
	unsigned z = s_state == T_OK && s_sel < s_rows ? s_row[s_sel] : 0u;

	if (!s_zw) {
		note("UPDATE THE SYSTEM", COLOR_WARN);
		return;
	}
	if (s_state != T_OK && s_state != T_NO && s_state != T_NONE)
		return;
	s_acts = 0;
	s_actv[s_acts++] = A_ADD;
	if (z) {
		s_actv[s_acts++] = A_RENAME;
		s_actv[s_acts++] = A_DELETE;
	}
	if (s_undo)
		s_actv[s_acts++] = A_UNDO;
	s_actz = (uint8_t)z;
	s_act = 0;
	s_phase = P_ACT;
	s_note = 0;
	s_changed = s_clear = true;
}

static void draw_act(bool full)
{
	char t[16];

	if (s_actz)
		name_of(s_actz, t);
	if (full)
		Clear(s_actz ? t : "ZONES+", "");
	for (unsigned r = 0; r < 4u; r++) {
		const char *a;

		if (r >= s_acts) {
			list_row(r, 0, "", COLOR_TEXT, false, 0, "");
			continue;
		}
		switch (s_actv[r]) {
		case A_ADD:    a = "ADD A ZONE"; break;
		case A_RENAME: a = "RENAME IT"; break;
		case A_DELETE: a = "DELETE IT"; break;
		default:       a = "UNDO LAST CHANGE"; break;
		}
		list_row(r, "", a, s_actv[r] == A_DELETE ? COLOR_WARN : COLOR_TEXT, r == s_act, 0, "");
	}
	if (full && s_actz) {
		amber(64, "DELETING A ZONE KEEPS");
		amber(74, "ITS CHANNELS");
	}
	keys_line("MENU PICK|EXIT BACK");
}

/* a key in the help's badge and what it does */
static void key_row(uint8_t y, const char *k, const char *w)
{
	(void)pill(2, y, k, mix(COLOR_BG, COLOR_ACCENT, 1, 4), COLOR_INFO, COLOR_BG);
	UI_PrintString(w, 46, (uint8_t)(y + 1u), COLOR_TEXT, COLOR_BG, 1);
}

static void draw_name(bool full)
{
	char     b[24];
	uint16_t t = tint();

	if (full) {
		Clear(s_edit ? "RENAME ZONE" : "NEW ZONE", "");
		box(0, 15, LCD_WIDTH, 36, t, COLOR_BG);
		UI_PrintString("ITS NAME, UP TO 12", 4, 18, COLOR_DIM, t, 1);
		key_row(60, "2-9", "LETTERS");
		key_row(72, "*", "DELETE");
		key_row(84, "F", "ABC / 123");
		key_row(96, "UP/DN", "EDIT");
		keys_line("MENU SAVE|EXIT BACK");
	}
	TEXT_Line(&s_te, b, 13);
	UI_PrintPadded(b, 4, 31, COLOR_TEXT, t, 13);
	ST7735S_FillRect(84, 29, 42, 11, t);
	(void)pill((uint8_t)(124u - 6u * slen(TEXT_ModeName(&s_te)) - 3u), 30, TEXT_ModeName(&s_te),
	           mix(COLOR_BG, COLOR_ACCENT, 1, 4), COLOR_INFO, t);
}

static void draw_del(bool full)
{
	char b[24], *p = b;

	if (!full)
		return;
	Clear("DELETE ZONE", "");
	*p++ = (char)('0' + s_actz / 10);
	*p++ = (char)('0' + s_actz % 10);
	*p++ = ' ';
	name_of(s_actz, p);
	panel_msg(b, COLOR_WARN, "THE ZONE GOES. ITS", "CHANNELS STAY IN THE", "RADIO AS THEY ARE.");
	keys_line("MENU DELETE|EXIT KEEP");
}

static void do_act(void)
{
	switch (s_actv[s_act]) {
	case A_ADD:
		if (s_n >= MAXZ) {
			s_phase = P_LIST;
			s_clear = true;
			note("24 ZONES: NO ROOM", COLOR_WARN);
			return;
		}
		s_edit = 0;
		s_name[0] = 0;
		break;
	case A_RENAME:
		s_edit = s_actz;
		name_of(s_actz, s_name);
		break;
	case A_DELETE:
		s_phase = P_DEL;
		s_changed = s_clear = true;
		return;
	default:
		undo();
		return;
	}
	TEXT_Start(&s_te, s_name, 12, TEXT_NAME);
	s_phase = P_NAME;
	s_changed = s_clear = true;
}

/* ------------------------------------------------------------------------------------------ the app */
static void enter(void)
{
	const ZoneTable_t *f = (const ZoneTable_t *)SYS_Feature(SYS_FEATURE_ZONE, 2u);

	if (f && f->size >= 16u && f->write)
		s_zw = true;
	else {
		s_zw = false;
		f = (const ZoneTable_t *)SYS_Feature(SYS_FEATURE_ZONE, 1u);
		if (f && f->size < 12u)
			f = 0;
	}
	s_z = f;
	s_n = 0;
	s_undo = false;
	s_note = 0;
	s_phase = P_READ;
	s_slot = 0;
	s_typed = 0;
	s_cdig = 0;
	s_sel = s_top = 0;
	s_rows = 0;
	s_changed = s_clear = true;
	s_side = APP_Side();
	memset(s_liveset, 0, sizeof s_liveset);
	if (!s_z || !gAppsFlashOk)
		return;
	s_state = (uint8_t)check_table();
	if (s_state != T_OK && !(s_zw && (s_state == T_NO || s_state == T_NONE)))
		s_phase = P_LIST;
}

static void leave(void)
{
	if (s_phase == P_NAME)
		TEXT_End();
}

static void ready(void)
{
	int r;

	build_rows();
	r = find_row(s_z->get(side_i()));
	s_sel = (uint8_t)(r < 0 ? 0 : r);
	follow();
	s_phase = P_LIST;
	s_changed = s_clear = true;
}

static AppsResult_t key(KEY_Code_t k)
{
	int d = KEY_Digit(k);

	if (s_phase == P_NAME) {                   /* the typing service has every key, EXIT too */
		TextResult_t t = TEXT_Key(&s_te, k, gAppsUptimeMs);

		if (t == TEXT_DONE)
			save_name();
		else if (t == TEXT_CANCEL) {
			s_phase = P_LIST;
			s_clear = true;
		}
		s_changed = true;
		return APPS_STAY;
	}
	if (s_note && k != KEY_ACT_EXIT) {
		s_note = 0;
		s_changed = true;
	}
	if (s_phase == P_ACT || s_phase == P_DEL) {
		if (k == KEY_ACT_EXIT) {
			s_phase = P_LIST;
			s_clear = true;
		} else if (s_phase == P_DEL && k == KEY_ACT_MENU)
			delete_zone(s_actz);
		else if (s_phase == P_ACT && k == KEY_ACT_MENU)
			do_act();
		else if (s_phase == P_ACT && (k == KEY_ACT_UP || k == KEY_ACT_DOWN))
			s_act = (uint8_t)((s_act + s_acts + (k == KEY_ACT_UP ? -1 : 1)) % s_acts);
		s_changed = true;
		return APPS_STAY;
	}
	if (k == KEY_STAR && s_phase != P_READ && s_phase != P_CHANS && s_z && gAppsFlashOk) {
		open_act();
		return APPS_STAY;
	}
	if (k == KEY_ACT_EXIT) {
		if (s_phase == P_CHANS && s_state == T_OK) {
			s_phase = P_LIST;
			s_cdig = 0;
			s_changed = s_clear = true;
			return APPS_STAY;
		}
		return APPS_EXIT;
	}
	if (!s_z || !gAppsFlashOk || s_state != T_OK || s_phase == P_READ)
		return APPS_STAY;
	if (s_phase == P_CHANS) {
		if (d >= 0) {
			s_cnum = s_cdig ? s_cnum * 10 + d : d;
			if (++s_cdig == 3) {
				s_cdig = 0;
				if (s_cnum >= 1 && s_cnum <= (int)SLOTS && map_on((unsigned)s_cnum - 1u)) {
					s_csel = s_cnum - 1;
					follow_ch();
				}
			}
		} else if (k == KEY_ACT_MENU) {
			return pick(s_czone, s_csel);
		} else if (k == KEY_ACT_UP || k == KEY_ACT_DOWN) {
			int n = next_ch(s_csel, k == KEY_ACT_UP ? -1 : +1);
			if (n >= 0) {
				s_csel = n;
				follow_ch();
			}
		}
		s_changed = true;
		return APPS_STAY;
	}
	if (d >= 0) {
		if (s_typed) {
			go_to(s_typed * 10u + (unsigned)d);
			s_typed = 0;
		} else if ((d == 1 || d == 2) && s_rows && s_row[s_rows - 1] >= d * 10) {
			s_typed = (uint8_t)d;
			s_typed_at = gAppsUptimeMs;
		} else
			go_to((unsigned)d);
	} else if (k == KEY_ACT_MENU) {
		return pick(s_row[s_sel], -1);
	} else if (k == KEY_ACT_VM) {
		if (!open_chans(s_row[s_sel]))
			note(s_row[s_sel] ? "NO CHANNELS IN IT" : "ALL: USE THE RADIO", COLOR_WARN);
	} else if (k == KEY_ACT_UP) {
		s_sel = s_sel ? (uint8_t)(s_sel - 1) : (uint8_t)(s_rows - 1);
		follow();
	} else if (k == KEY_ACT_DOWN) {
		s_sel = s_sel + 1 < s_rows ? (uint8_t)(s_sel + 1) : 0;
		follow();
	}
	s_changed = true;
	return APPS_STAY;
}

static AppsResult_t tick(bool full)
{
	full = full || s_clear;
	if (s_phase == P_READ && s_z && gAppsFlashOk) {
		read_live();
		if (s_slot < SLOTS) {
			if (full)
				draw_state();
			s_clear = false;
			return APPS_STAY;
		}
		ready();
		full = true;
	}
	if (s_typed && gAppsUptimeMs - s_typed_at > 1500u) {
		go_to(s_typed);
		s_typed = 0;
		s_changed = true;
	}
	if (s_note && gAppsUptimeMs - s_note_at > 2500u) {
		s_note = 0;
		s_changed = true;
	}
	if (full || s_changed) {
		switch (s_phase) {
		case P_ACT:   draw_act(full); break;
		case P_NAME:  draw_name(full); break;
		case P_DEL:   draw_del(full); break;
		case P_CHANS: draw_chans(full); break;
		default:
			if (s_z && gAppsFlashOk && s_state == T_OK)
				draw_list(full);
			else
				draw_state();
		}
		s_clear = s_changed = false;
	}
	return APPS_STAY;
}

USER_APP("ZONES+", enter, key, tick, leave,
	"UP/DN   MOVE\n0-9     GO TO\nV/M     ITS CHANNELS\nMENU    USE THE ZONE\n*       ADD, RENAME,\n        DELETE, UNDO\nEXIT    LEAVE");
