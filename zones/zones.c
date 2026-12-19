/* ZONES: the selected side's zone, from the MMZ1 table Codeplug Studio writes at external 0xC000, and the table
 * itself: zones added, renamed and deleted.
 *
 * The system keeps each side's zone (SYS_FEATURE_ZONE, get and set). This app reads the table itself, with the
 * same rules as the system's ZONES_Check, lists every zone (one with no filled channel in gray), and sets the
 * selected side only. The title names that side. No key changes side. The table is written through the system
 * (revision 2's write), which checks it, fills in the CRC and writes the header last; on an older system the app
 * only reads.
 *
 * Screen 1: ALL CHANNELS, then each zone ("03 HILLS 12"), nine rows. UP/DOWN move, 0-9 jump (two digits for 10-24),
 * MENU sets the zone and leaves, V/M opens screen 2, * the zone's actions, EXIT leaves with nothing changed. The
 * bottom row is the key help, or a notice while there is one.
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

#define APP_VERSION "2.3"

#define SLOTS   999u
#define MAXZ    24u
#define NAMES   0x200u
#define MAPS    0x400u
#define ROWS    9                           /* the list: rows 0-8; row 9 the key help, or a notice */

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

/* "* 3 HILLS          12": the side's zone marked, the filled count at the right */
static void row_text(char *b, unsigned zone, unsigned cur)
{
	char *p = b;

	*p++ = zone == cur ? '*' : ' ';
	*p++ = ' ';
	*p++ = (char)('0' + zone / 10);       /* two digits, as the menu's and the channels' numbers */
	*p++ = (char)('0' + zone % 10);
	*p++ = ' ';
	p = name_of(zone, p);
	if (!zone)
		return;
	while (p < b + 18)
		*p++ = ' ';
	{
		unsigned n = s_live[zone - 1];

		*p++ = n > 99 ? (char)('0' + n / 100) : ' ';
		*p++ = n > 9 ? (char)('0' + n / 10 % 10) : ' ';
		*p++ = (char)('0' + n % 10);
	}
	*p = 0;
}

static void draw_list(bool full)
{
	char b[24], title[16];
	unsigned cur = s_z->get(side_i());

	side_title(title);
	if (full)
		Clear(title, "");
	for (unsigned r = 0; r < ROWS; r++) {
		unsigned i = s_top + r;

		if (i >= s_rows) {
			Print((int)r, "", COLOR_TEXT);
			continue;
		}
		row_text(b, s_row[i], cur);
		if (i == s_sel)
			UI_PrintPadded(b, 2, (uint8_t)(16 + 11 * r), COLOR_TEXT, COLOR_ACCENT, 21);
		else
			Print((int)r, b, s_row[i] == cur ? COLOR_RX : s_row[i] && !s_live[s_row[i] - 1] ? COLOR_DIM : COLOR_TEXT);
	}
	if (s_typed) {
		char *p = Put(b, "GO TO ");
		p = PutInt(p, s_typed);
		Put(p, "_");
		Print(9, b, COLOR_TEXT);
	} else if (s_note)
		Print(9, s_note, s_note_color);
	else
		Print(9, s_zw ? "MENU USE  * ADD/EDIT" : "MENU ENTER  EXIT BACK", COLOR_DIM);
}

static void message(const char *a, const char *b, const char *c, const char *d)
{
	char title[16];

	side_title(title);
	Clear(s_z ? title : "ZONES", "");
	Print(2, a, COLOR_TEXT);
	Print(4, b, COLOR_DIM);
	Print(5, c, COLOR_DIM);
	Print(6, d, COLOR_DIM);
}

static void draw_state(void)
{
	if (!s_z)
		message("NO ZONE SUPPORT", "IN THIS SYSTEM", "", "");
	else if (!gAppsFlashOk)
		message("NO FLASH", "", "", "");
	else if (s_state == T_BAD)
		message("ZONE TABLE IS BAD", "WRITE IT AGAIN", "WITH THE CPS OR", "CODEPLUG STUDIO");
	else if (s_state == T_REFUSED)
		message("THE RADIO HAS NOT", "TAKEN THIS TABLE", "RESTART IT", "");
	else if (s_phase == P_READ)
		message("READING CHANNELS", "", "", "");
	else if (s_zw)
		message("NO ZONES YET", "* ADDS ONE", "", "");
	else
		message("NO ZONES", "WRITE ZONES WITH THE", "CPS OR CODEPLUG", "STUDIO");
	if (s_note)
		Print(9, s_note, s_note_color);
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
	while (n >= 0 && n != s_csel && k < ROWS - 1) {
		int nx = next_ch(n, +1);
		if (nx < 0 || nx <= n)
			break;
		n = nx;
		k++;
	}
	if (n != s_csel) {
		int t = s_csel;
		for (int i = 0; i < ROWS - 1; i++) {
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

static void ch_text(char *b, unsigned n, const Channel_t *c)
{
	char *p = b;
	unsigned k = n + 1u;

	*p++ = (char)('0' + k / 100u);
	*p++ = (char)('0' + k / 10u % 10u);
	*p++ = (char)('0' + k % 10u);
	*p++ = ' ';
	if (c->name[0]) {
		for (int i = 0; i < 12 && c->name[i]; i++)
			*p++ = c->name[i];
		*p = 0;
	} else
		APPS_FormatMhz(p, c->rx);
}

static void draw_chans(bool full)
{
	char b[24], title[16];
	int n = s_ctop;

	name_of(s_czone, title);
	if (full)
		Clear(title, "");
	for (unsigned r = 0; r < ROWS; r++) {
		Channel_t c;

		if (n < 0 || !CHANNEL_Load((uint16_t)n, &c)) {
			Print((int)r, "", COLOR_TEXT);
			n = -1;
			continue;
		}
		ch_text(b, (unsigned)n, &c);
		if (n == s_csel)
			UI_PrintPadded(b, 2, (uint8_t)(16 + 11 * r), COLOR_TEXT, COLOR_ACCENT, 21);
		else
			Print((int)r, b, COLOR_TEXT);
		{
			int nx = next_ch(n, +1);
			n = nx > n ? nx : -1;
		}
	}
	if (s_cdig) {
		char *p = Put(b, "GO TO ");
		p = PutInt(p, s_cnum);
		Put(p, "_");
		Print(9, b, COLOR_TEXT);
	} else if (s_note)
		Print(9, s_note, s_note_color);
	else
		Print(9, "MENU ENTER  EXIT BACK", COLOR_DIM);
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
	char b[24], t[16];

	if (s_actz)
		name_of(s_actz, t);
	if (full)
		Clear(s_actz ? t : "ZONES", "");
	for (unsigned r = 0; r < 4u; r++) {
		char *p = b;

		if (r >= s_acts) {
			Print((int)r, "", COLOR_TEXT);
			continue;
		}
		switch (s_actv[r]) {
		case A_ADD:    Put(p, "ADD A ZONE"); break;
		case A_RENAME: Put(p, "RENAME IT"); break;
		case A_DELETE: Put(p, "DELETE IT"); break;
		default:       Put(p, "UNDO LAST CHANGE"); break;
		}
		if (r == s_act)
			UI_PrintPadded(b, 2, (uint8_t)(16 + 11 * r), COLOR_TEXT, COLOR_ACCENT, 21);
		else
			Print((int)r, b, s_actv[r] == A_DELETE ? COLOR_WARN : COLOR_TEXT);
	}
	if (s_actz) {
		Print(5, "DELETING A ZONE KEEPS", COLOR_DIM);
		Print(6, "ITS CHANNELS", COLOR_DIM);
	}
	Print(9, "MENU PICK  EXIT BACK", COLOR_DIM);
}

static void draw_name(bool full)
{
	char b[24];
	char *p;

	if (full) {
		Clear(s_edit ? "RENAME ZONE" : "NEW ZONE", "");
		Print(0, "ITS NAME, UP TO 12:", COLOR_DIM);
		Print(5, "2-9 LETTERS  * DELETE", COLOR_DIM);
		Print(6, "F ABC/123  UP/DN EDIT", COLOR_DIM);
		Print(9, "MENU SAVE  EXIT BACK", COLOR_DIM);
	}
	TEXT_Line(&s_te, b, 13);
	Print(2, b, COLOR_TEXT);
	p = Put(b, "TYPING ");
	Put(p, TEXT_ModeName(&s_te));
	Print(3, b, COLOR_INFO);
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
	Print(1, b, COLOR_TEXT);
	Print(3, "THE ZONE GOES. ITS", COLOR_DIM);
	Print(4, "CHANNELS STAY IN THE", COLOR_DIM);
	Print(5, "RADIO AS THEY ARE.", COLOR_DIM);
	Print(9, "MENU DELETE EXIT KEEP", COLOR_WARN);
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
