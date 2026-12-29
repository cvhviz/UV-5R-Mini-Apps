/* LOGBOOK: a log of radio contacts, kept in the app's own flash bytes. MENU starts a contact with the call sign, then
 * a name (filled in from the last contact with that call, if it had one); the frequency and mode come from the radio's
 * active side, the reports default to 59, a short note is optional, and the time is UTC from the radio's clock. The
 * list is newest first: UP/DOWN pick one, 1 opens it, * deletes it after asking. A call already logged on the same band
 * in the last 24 hours is marked DUPE.
 *
 * The clock: the system's (SYS_FEATURE_CLOCK), set over the cable (!time, or !app time here) or typed with 0; it lasts
 * until the radio is switched off. On a system without it the app keeps its own in the scratch RAM, as 1.0 did. The
 * record keeps the last time the app knew: when the clock is not set at opening, the set-time screen comes first with
 * that date filled in, so only the time is typed; EXIT skips it and contacts then have no time (--:--).
 *
 * Awake: while the app is open the radio does not go to sleep (SYS_FEATURE_AWAKE); it does again once it is left.
 *
 * Storage: 32 bytes a contact, 41 with a name (logcore.h): 127 without names in the 4076 bytes of SYS_FEATURE_STORE
 * revision 2, 99 with them. A 1.0 record (the same key, format 1) becomes a 1.1 record when it is loaded, every contact
 * kept, and is saved so. When full it says so and takes no more. The system takes one save every 5 s: a change that
 * comes sooner is saved as soon as it may be, EXIT waits for it (up to 6 s), and until then it is kept in the scratch
 * RAM, which the next opening takes if the flash did not get it.
 *
 * The cable, while the app is open (gMonApp): !app log [first [count]], !app time [unix], !app info. README.md has the
 * lines. Bandit's look: the radio's theme, the system's top bar, badges and key line where the system has them (as TEXT
 * 2.1 does), the default colors, own badges and words where it has not. */
#include <stddef.h>
#include "app/userapp.h"
#include "app/scratch.h"
#include "app/monitor.h"
#include "logcore.h"

#define APP_VERSION "1.2"
#define APP_AUTHOR  "@cvhviz"
#define APP_SYSTEM  "1.0.24"

#define KEEP_KEY   0x314B424Cu           /* "LBK1", as in 1.0: the store keeps one record, its format byte says which */
#define KEEP_MAGIC 0x3253424Cu           /* "LBS2": the copy in the scratch RAM (1.0's was LBS1) */
#define SAY_MS     2500u
#define LEAVE_MS   6000u                 /* EXIT waits this long at most for a save the system holds back */

/* ------------------------------------------------------------------ what is kept */
/* At the start of the scratch RAM (TEXT keeps its messages at the end of it): the clock, and the record with a flag for
 * changes the flash has not got yet. The hash says it is ours and whole; the scratch RAM is cleared at every start. */
typedef struct {
	uint32_t  magic, hash;
	LbClock_t clock;
	uint32_t  dirty;                     /* the record has changes the flash has not */
	uint8_t   rec[APPDATA_CAPACITY];
} Keep_t;

static Keep_t *K;
static const StorageFeature_t *s_store;  /* 0: nothing is kept in the flash */
static uint32_t s_cap;                   /* the flash's bytes for the app */
static uint32_t s_room;                  /* the record's bytes: s_cap, or all of it with no flash */
static const ClockFeature_t *s_clock;    /* the system's clock; 0: the app's own */
static bool     s_broken;                /* the flash has a record under our key that is not whole: never written over */
static uint32_t s_try_ms;                /* the last save tried */
static bool (*s_prev_mon)(const char *);

static uint32_t keep_hash(void)
{
	const uint8_t *p = (const uint8_t *)&K->clock, *end = K->rec + LB_Bytes(K->rec);
	uint32_t h = 2166136261u;

	while (p < end)
		h = (h ^ *p++) * 16777619u;
	return h;
}

static void seal(void)
{
	K->magic = KEEP_MAGIC;
	K->hash = keep_hash();
}

static uint32_t now(void)
{
	uint32_t base, t;

	if (s_clock)
		return s_clock->now();
	base = K->clock.up;
	t = LB_Now(&K->clock, gAppsUptimeMs);
	if (K->clock.up != base)             /* the base moved on (an hour) */
		seal();
	return t;
}

static bool full(void) { return !LB_Fits(K->rec, s_room, false); }
static unsigned room(void) { return LB_Room(K->rec, s_room); }
static unsigned most(void)               /* contacts without names in an empty record */
{
	uint32_t n = s_room > LB_HEAD ? (s_room - LB_HEAD) / LB_ENTRY : 0;
	return n > LB_LIMIT ? LB_LIMIT : (unsigned)n;
}

/* the flash gets the record if it is due and the system lets it */
static void try_save(void)
{
	uint32_t n;

	s_try_ms = gAppsUptimeMs;
	if (!K->dirty || !s_store || s_broken)
		return;
	if (now() > LB_Last(K->rec)) {       /* every save carries the newest time known */
		LB_SetLast(K->rec, now());
		seal();
	}
	n = LB_Bytes(K->rec);
	if (s_store->save(KEEP_KEY, K->rec, n) == n) {
		K->dirty = 0;
		seal();
	}
}

static void changed(void)
{
	K->dirty = 1;
	seal();
	try_save();
}

/* the clock set, typed or over the cable: the system's, and the app's own as well (what it uses without the system's).
 * A new day in the record's last time is saved, so the set-time screen starts from it after a restart. */
static bool clock_set(uint32_t t)
{
	if (t < LB_T_MIN || t > LB_T_MAX || (s_clock && !s_clock->set(t)))
		return false;
	LB_Set(&K->clock, t, gAppsUptimeMs);
	if (t / LB_DAY != LB_Last(K->rec) / LB_DAY) {
		LB_SetLast(K->rec, t);
		changed();
	} else {
		LB_SetLast(K->rec, t);
		seal();
	}
	return true;
}

/* ------------------------------------------------------------------ the look (TEXT 2.1's) */
static uint16_t C[THEME_COUNT + 2u];
#define K_BG     C[THEME_BG]
#define K_BAR    C[THEME_BAR]
#define K_TEXT   C[THEME_TEXT]
#define K_DIM    C[THEME_DIM]
#define K_FAINT  C[THEME_FAINT]
#define K_ACCENT C[THEME_ACCENT]
#define K_INFO   C[THEME_INFO]
#define K_RX     C[THEME_RX]
#define K_TX     C[THEME_TX]
#define K_WARN   C[THEME_WARN]
#define K_SOFT   C[THEME_COUNT]          /* small text that says something: INFO a quarter of the way to TEXT */

#define K_SEL    C[THEME_COUNT + 1u]     /* a chosen row: the system's (island.c raised) */
static const ThemeFeature_t *s_tags;     /* revision 4: the system's badges; 0: this app's */
static const ThemeFeature_t *s_keys;     /* revision 5: the system's key line; 0: words */

#define INFO_Y   15u
#define AREA_Y   26u
#define AREA_END 114u
#define KEYS_Y   118u
#define ROW_H    22u                     /* a contact in the list: two lines */
#define ROWS     4u
#define FORM_H   11u                     /* a field of a new contact: eight in the 88 rows */
#define VAL_X    31u

static void palette(void)
{
	const ThemeFeature_t *t = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 1u);
	static const uint16_t DEF[THEME_COUNT] = { THEME_DEFAULT_BG, THEME_DEFAULT_BAR, THEME_DEFAULT_TEXT, THEME_DEFAULT_DIM,
		THEME_DEFAULT_FAINT, THEME_DEFAULT_ACCENT, THEME_DEFAULT_INFO, THEME_DEFAULT_RX, THEME_DEFAULT_TX, THEME_DEFAULT_WARN };

	for (unsigned i = 0; i < THEME_COUNT; i++)
		C[i] = t && t->size >= 8u && t->get ? t->get(i) : DEF[i];
	K_SOFT = THEME_Mix(K_INFO, K_TEXT, 1, 4);
	K_SEL = THEME_Mix(THEME_Mix(K_BG, K_ACCENT, 1, 8), K_TEXT, 1, 4);
	s_tags = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 4u);
	s_keys = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 5u);
	if (s_tags && (s_tags->size < offsetof(ThemeFeature_t, keys) || !s_tags->tag || !s_tags->tag_w))
		s_tags = 0;
	if (s_keys && (s_keys->size < sizeof(ThemeFeature_t) || !s_keys->keys))
		s_keys = 0;
}

static unsigned len_of(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }

static uint8_t tag_w(const char *s) { return s_tags ? s_tags->tag_w(s) : (uint8_t)(6u * len_of(s) + 3u); }

/* a badge: the text in a filled pill 9 high from y; the x after it */
static uint8_t tag(uint8_t x, uint8_t y, const char *s, uint16_t fill, uint16_t fg, uint16_t around)
{
	uint8_t w = tag_w(s);

	if (x + w > LCD_WIDTH)
		return x;
	if (s_tags)
		return s_tags->tag(x, y, s, fill, fg, around);
	ST7735S_FillRect(x, y, w, 9, fill);
	UI_PrintString(s, (uint8_t)(x + 2), (uint8_t)(y + 1), fg, fill, 1);
	ST7735S_FillRect(x, y, 1, 1, around);
	ST7735S_FillRect((uint8_t)(x + w - 1), y, 1, 1, around);
	ST7735S_FillRect(x, (uint8_t)(y + 8), 1, 1, around);
	ST7735S_FillRect((uint8_t)(x + w - 1), (uint8_t)(y + 8), 1, 1, around);
	return (uint8_t)(x + w);
}

static void text(const char *s, uint8_t x, uint8_t y, uint16_t fg, uint16_t bg) { UI_PrintString(s, x, y, fg, bg, 1); }
static void text_right(const char *s, uint8_t y, uint16_t fg, uint16_t bg)
{
	text(s, (uint8_t)(LCD_WIDTH - 2u - 6u * len_of(s)), y, fg, bg);
}
static void text_mid(const char *s, uint8_t y, uint16_t fg)
{
	text(s, (uint8_t)((LCD_WIDTH - 6u * len_of(s)) / 2u), y, fg, K_BG);
}

/* ------------------------------------------------------------------ the app's state */
enum { V_LIST, V_FORM, V_VIEW, V_CLOCK };
enum { ASK_NONE, ASK_DELETE, ASK_DROP };
enum { F_CALL, F_NAME, F_FREQ, F_MODE, F_SENT, F_RCVD, F_NOTE, F_SAVE, F_ROWS };

static struct {
	uint8_t     view, ask;
	uint8_t     sel, top;                /* the list: the chosen one and the first shown, 0 the newest */
	uint8_t     field;                   /* the form's row */
	bool        typing;                  /* a field is being typed */
	bool        redraw, full;
	bool        leaving;                 /* EXIT waits for the save */
	bool        first_clock;             /* the set-time screen came up at opening */
	bool        name_auto;               /* the name is the one filled in, not typed */
	char        filled[LB_NAME + 1u];    /* what was filled in */
	uint32_t    leave_ms;
	uint32_t    shown_min;               /* the minute the clock last showed */
	uint32_t    bar_sig;
	char        say[22];
	uint32_t    say_ms;
	uint16_t    say_color;
	LbEntry_t   e;                       /* the new contact */
	char        freq[9];                 /* its frequency as typed: 8 digits, the point after the third */
	char        rst[4];                  /* a report as typed */
	char        clk[13];                 /* the clock as typed: YYYYMMDDHHMM */
	TextEntry_t te;
} S;

static unsigned count(void) { return LB_Count(K->rec); }
/* the list's i-th, newest first, as the record's index */
static unsigned rec_at(unsigned i) { return count() - 1u - i; }

static void say(const char *s, uint16_t color)
{
	unsigned i = 0;

	for (; s[i] && i < 21u; i++)
		S.say[i] = s[i];
	S.say[i] = 0;
	S.say_ms = gAppsUptimeMs ? gAppsUptimeMs : 1u;
	S.say_color = color;
	S.redraw = true;
}

static void go(uint8_t view)
{
	S.view = view;
	S.ask = ASK_NONE;
	S.redraw = S.full = true;
}

/* ------------------------------------------------------------------ drawing */
static void draw_bar(void)
{
	char b[8];
	const char *badge = b;
	uint16_t fill = K_INFO;
	uint32_t sig;

	LB_Uint(b, count());
	if (S.typing) {
		badge = TEXT_ModeName(&S.te);
		fill = K_WARN;
	} else if (full())
		badge = "FULL", fill = K_TX;
	sig = (uint32_t)badge[0] | (uint32_t)badge[1] << 8 | (uint32_t)badge[2] << 16 | (uint32_t)S.typing << 24 | (uint32_t)fill << 25;
	if (sig == S.bar_sig)
		return;
	S.bar_sig = sig;
	UI_TitleBar("LOGBOOK", "");
	tag((uint8_t)(12u + 6u * 7u + 4u), 1, badge, fill, K_BG, s_tags ? K_BG : K_BAR);
}

/* the bottom line: what was just said, or the keys */
static void bottom(const char *keys)
{
	ST7735S_FillRect(0, AREA_END, LCD_WIDTH, (uint8_t)(LCD_HEIGHT - AREA_END), K_BG);
	if (S.say_ms)
		UI_PrintPadded(S.say, 1, KEYS_Y, S.say_color, K_BG, 21);
	else if (s_keys)
		s_keys->keys(keys);
	else {                               /* the words, '|' as two spaces */
		char b[22];
		unsigned k = 0;
		for (const char *s = keys; *s && k < 21u; s++)
			if (*s == '|') {
				if (k) b[k++] = ' ';
				if (k < 21u) b[k++] = ' ';
			} else
				b[k++] = *s;
		b[k] = 0;
		UI_PrintPadded(b, 1, KEYS_Y, K_SOFT, K_BG, 21);
	}
}

/* the line under the bar: the clock at the left, something at the right */
static void info_line(const char *left, uint16_t lc, const char *right, uint16_t rc)
{
	ST7735S_FillRect(0, (uint8_t)(INFO_Y - 1u), LCD_WIDTH, 10, K_BG);
	text(left, 2, INFO_Y, lc, K_BG);
	if (right && right[0])
		text_right(right, INFO_Y, rc, K_BG);
}

static void clock_text(char *b)
{
	uint32_t t = now();

	if (t)
		LB_Put(LB_Stamp(LB_Put(b, ""), t), "Z");
	else
		LB_Put(b, "SET CLOCK: 0");
}

static void list_info(void)
{
	char l[22], r[12];
	uint16_t rc = K_SOFT;
	unsigned left = room();             /* with names: never more than there is */

	if (now())                           /* the time alone, so the room fits beside it */
		LB_Put(LB_Hm(l, now()), " UTC");
	else
		LB_Put(l, "SET CLOCK: 0");
	if (s_broken)
		LB_Put(r, "NOT SAVED"), rc = K_TX;
	else if (!s_store)
		LB_Put(r, "NOT KEPT"), rc = K_TX;
	else if (K->dirty)
		LB_Put(r, "SAVING"), rc = K_WARN;
	else {
		LB_Put(LB_Uint(r, left), " LEFT");
		rc = left <= 10u ? K_WARN : K_SOFT;
	}
	info_line(l, now() ? K_SOFT : K_WARN, r, rc);
}

/* is the record's i-th a dupe of one before it */
static bool dupe_at(unsigned i, LbEntry_t *e)
{
	return LB_Dupe(K->rec, i, e->call, e->freq, e->time) >= 0;
}

static void draw_row(unsigned i, uint8_t y)
{
	LbEntry_t e;
	char b[22], *o;
	bool on = i == S.sel;
	uint16_t bg = on ? K_SEL : K_BG;
	unsigned r = rec_at(i);

	LB_Get(K->rec, r, &e);
	ST7735S_FillRect(0, y, LCD_WIDTH, ROW_H, K_BG);
	ST7735S_FillRect(2, y, (uint8_t)(LCD_WIDTH - 4u), (uint8_t)(ROW_H - 2u), bg);
	if (on) {                            /* the corners rounded off */
		ST7735S_FillRect(2, y, 1, 1, K_BG);
		ST7735S_FillRect((uint8_t)(LCD_WIDTH - 3u), y, 1, 1, K_BG);
		ST7735S_FillRect(2, (uint8_t)(y + ROW_H - 3u), 1, 1, K_BG);
		ST7735S_FillRect((uint8_t)(LCD_WIDTH - 3u), (uint8_t)(y + ROW_H - 3u), 1, 1, K_BG);
	}
	text(e.call, 5, (uint8_t)(y + 1u), K_TEXT, bg);
	if (e.name[0]) {                     /* beside the call, as much as fits before the time */
		unsigned x = 5u + 6u * len_of(e.call) + 6u, fit = x < 92u ? (92u - x) / 6u : 0;
		if (fit >= 3u) {
			unsigned k = 0;
			for (; k < fit && e.name[k]; k++)
				b[k] = e.name[k];
			b[k] = 0;
			text(b, (uint8_t)x, (uint8_t)(y + 1u), on ? K_TEXT : K_SOFT, bg);
		}
	}
	LB_Hm(b, e.time);
	text_right(b, (uint8_t)(y + 1u), on ? K_TEXT : K_SOFT, bg);
	o = LB_Mhz(b, e.freq) - 2;           /* 145.520 FM: kHz are enough here */
	LB_Put(LB_Put(o, " "), LB_ModeName(e.mode));
	text(b, 5, (uint8_t)(y + 11u), on ? K_TEXT : K_SOFT, bg);
	if (dupe_at(r, &e))                  /* in the date's place: a dupe is within the day anyway */
		tag((uint8_t)(LCD_WIDTH - 2u - tag_w("DUPE")), (uint8_t)(y + 10u), "DUPE", K_WARN, K_BG, bg);
	else if (e.time) {
		LbDate_t d;
		LB_Date(e.time, &d);
		o = LB_Uint(b, d.mo);
		*o++ = '/';
		LB_Uint(o, d.d);
		text_right(b, (uint8_t)(y + 11u), on ? K_TEXT : K_SOFT, bg);
	}
}

static void draw_list(void)
{
	unsigned n = count();

	list_info();
	ST7735S_FillRect(0, AREA_Y, LCD_WIDTH, (uint8_t)(AREA_END - AREA_Y), K_BG);
	if (!n) {
		text_mid("NO CONTACTS YET", 54, K_DIM);
		text_mid("MENU: A NEW ONE", 68, K_SOFT);
		bottom(now() ? "MENU NEW|EXIT LEAVE" : "MENU NEW|0 CLOCK");
		return;
	}
	if (S.sel >= n)
		S.sel = (uint8_t)(n - 1u);
	if (S.sel < S.top)
		S.top = S.sel;
	if (S.sel >= S.top + ROWS)
		S.top = (uint8_t)(S.sel - ROWS + 1u);
	for (unsigned k = 0; k < ROWS && S.top + k < n; k++)
		draw_row(S.top + k, (uint8_t)(AREA_Y + ROW_H * k));
	if (n > ROWS) {                      /* where the shown ones are: a thin bar at the right */
		uint8_t h = (uint8_t)((AREA_END - AREA_Y - 2u) * ROWS / n), y = (uint8_t)(AREA_Y + (AREA_END - AREA_Y - 2u - h) * S.top / (n - ROWS));
		ST7735S_FillRect((uint8_t)(LCD_WIDTH - 1u), AREA_Y, 1, (uint8_t)(AREA_END - AREA_Y - 2u), K_FAINT);
		ST7735S_FillRect((uint8_t)(LCD_WIDTH - 1u), y, 1, h ? h : 1, K_DIM);
	}
	bottom(full() ? "* DELETE|1 OPEN" : "MENU NEW|1 OPEN");
}

static void label(const char *l, uint8_t y, uint16_t c) { text(l, 4, y, c, K_BG); }

/* one contact, all of it */
static void draw_view(void)
{
	LbEntry_t e;
	char b[24], *o;
	unsigned r = rec_at(S.sel);
	int d;
	uint8_t y = AREA_Y;

	LB_Get(K->rec, r, &e);
	o = LB_Uint(LB_Put(b, "CONTACT "), r + 1u);
	LB_Uint(LB_Put(o, " OF "), count());
	info_line(b, K_SOFT, 0, 0);
	ST7735S_FillRect(0, AREA_Y, LCD_WIDTH, (uint8_t)(AREA_END - AREA_Y), K_BG);
	if (len_of(e.call) <= 10u)
		UI_PrintString(e.call, 4, (uint8_t)(y + 1u), K_TEXT, K_BG, 2);
	else
		text(e.call, 4, (uint8_t)(y + 5u), K_TEXT, K_BG);
	y = (uint8_t)(y + 20u);
	if (e.name[0])
		text(e.name, 4, y, K_TEXT, K_BG);
	else
		text("NO NAME", 4, y, K_DIM, K_BG);
	y = (uint8_t)(y + 11u);
	LB_Put(LB_Stamp(b, e.time), e.time ? " UTC" : "");
	text(b, 3, y, e.time ? K_TEXT : K_DIM, K_BG);   /* 3: 20 letters from 4 would be centered */
	y = (uint8_t)(y + 11u);
	o = LB_Put(LB_Mhz(b, e.freq), " ");
	LB_Put(o, LB_ModeName(e.mode));
	text(b, 4, y, K_TEXT, K_BG);
	if (LB_BandName(e.freq)[0])
		text_right(LB_BandName(e.freq), y, K_SOFT, K_BG);
	y = (uint8_t)(y + 11u);
	label("SENT", y, K_SOFT);
	LB_RstText(b, e.rst_s);
	text(b, 34, y, K_TEXT, K_BG);
	text("RCVD", 66, y, K_SOFT, K_BG);
	LB_RstText(b, e.rst_r);
	text(b, 96, y, K_TEXT, K_BG);
	y = (uint8_t)(y + 11u);
	if (e.note[0])
		text(e.note, 4, y, K_TEXT, K_BG);
	else
		text("NO NOTE", 4, y, K_DIM, K_BG);
	y = (uint8_t)(y + 11u);
	d = LB_Dupe(K->rec, r, e.call, e.freq, e.time);
	if (d >= 0) {
		LbEntry_t was;
		LB_Get(K->rec, (unsigned)d, &was);
		o = LB_Put(b, "AT ");
		o = LB_Hm(o, was.time);
		if (was.time) {
			LbDate_t t;
			LB_Date(was.time, &t);
			o = LB_Put(o, " ");
			o = LB_Uint(o, t.mo);
			*o++ = '/';
			LB_Uint(o, t.d);
		}
		text(b, (uint8_t)(4u + tag_w("DUPE") + 4u), y, K_WARN, K_BG);
		tag(4, (uint8_t)(y - 1u), "DUPE", K_WARN, K_BG, K_BG);
	}
	bottom("* DELETE|EXIT BACK");
}

/* the new contact's fields */
static const char *const FIELD[F_ROWS] = { "CALL", "NAME", "FREQ", "MODE", "SENT", "RCVD", "NOTE", "" };

static void form_value(unsigned f, char *b)
{
	switch (f) {
	case F_CALL: LB_Put(b, S.e.call); break;
	case F_NAME: LB_Put(b, S.e.name); break;
	case F_FREQ: LB_Mhz(b, S.e.freq); break;
	case F_MODE: LB_Put(b, LB_ModeName(S.e.mode)); break;
	case F_SENT: LB_RstText(b, S.e.rst_s); break;
	case F_RCVD: LB_RstText(b, S.e.rst_r); break;
	case F_NOTE: LB_Put(b, S.e.note); break;
	default:     b[0] = 0;
	}
}

/* a digit field as typed, with the cursor: the frequency with its point */
static void typed_digits(char *b)
{
	unsigned n;
	char *o = b;

	if (S.field == F_FREQ) {
		n = len_of(S.freq);
		for (unsigned i = 0; i < 8u; i++) {
			if (i == 3u)
				*o++ = '.';
			*o++ = i < n ? S.freq[i] : i == n ? '_' : ' ';
		}
		*o = 0;
		return;
	}
	o = LB_Put(b, S.rst);
	if (len_of(S.rst) < 3u)
		LB_Put(o, "_");
}

static void draw_field(unsigned f)
{
	uint8_t y = (uint8_t)(AREA_Y + FORM_H * f);
	bool on = f == S.field, typing = on && S.typing;
	uint16_t bg = typing ? THEME_Mix(K_BG, K_BAR, 1, 2) : on ? K_SEL : K_BG;
	char b[24];

	ST7735S_FillRect(0, y, LCD_WIDTH, FORM_H, K_BG);
	ST7735S_FillRect(0, y, LCD_WIDTH, (uint8_t)(FORM_H - 1u), bg);
	if (typing)
		ST7735S_FillRect(0, y, 2, (uint8_t)(FORM_H - 1u), K_ACCENT);
	if (f == F_SAVE) {
		const char *s = full() ? "LOG FULL" : "SAVE CONTACT";
		text(s, (uint8_t)((LCD_WIDTH - 6u * len_of(s)) / 2u), (uint8_t)(y + 2u), on ? K_TEXT : K_SOFT, bg);
		return;
	}
	text(FIELD[f], 4, (uint8_t)(y + 2u), on ? K_TEXT : K_SOFT, bg);
	if (typing && (f == F_CALL || f == F_NAME || f == F_NOTE))
		TEXT_Line(&S.te, b, 16);
	else if (typing)
		typed_digits(b);
	else
		form_value(f, b);
	if (!b[0])
		LB_Put(b, f == F_CALL ? "TYPE ONE" : "-");
	text(b, VAL_X, (uint8_t)(y + 2u), !typing && !on && (f == F_NOTE ? !S.e.note[0] : f == F_NAME ? !S.e.name[0] :
	     f == F_CALL && !S.e.call[0]) ? K_DIM : K_TEXT, bg);
}

static void form_info(void)
{
	char l[22], r[10];
	int d = S.e.call[0] && LB_CallOk(S.e.call) ? LB_Dupe(K->rec, count(), S.e.call, S.e.freq, now()) : -1;

	if (now())
		LB_Put(LB_Hm(r, now()), "Z");
	else
		LB_Put(r, "NO TIME");
	if (d >= 0) {
		LbEntry_t was;
		LB_Get(K->rec, (unsigned)d, &was);
		LB_Hm(LB_Put(l, "DUPE: LOGGED "), was.time);
		info_line(l, K_WARN, 0, 0);
	} else
		info_line("NEW CONTACT", K_SOFT, r, now() ? K_SOFT : K_WARN);
}

static void draw_form(void)
{
	form_info();
	for (unsigned f = 0; f < F_ROWS; f++)
		draw_field(f);
	ST7735S_FillRect(0, (uint8_t)(AREA_Y + FORM_H * F_ROWS), LCD_WIDTH, (uint8_t)(AREA_END - AREA_Y - FORM_H * F_ROWS), K_BG);
	if (S.typing)
		bottom("MENU OK|* DEL");
	else if (S.field == F_SAVE)
		bottom("MENU SAVE|EXIT DROP");
	else if (S.field == F_MODE)
		bottom("MENU CHANGE|EXIT DROP");
	else
		bottom("MENU EDIT|EXIT DROP");
}

/* the clock: the date and time as typed over a template */
static void draw_clock(void)
{
	static const char TPL[] = "____-__-__ __:__";
	char b[22], now_b[22];
	unsigned n = len_of(S.clk), k = 0;

	info_line(S.first_clock ? "CLOCK NOT SET" : "SET THE UTC TIME", S.first_clock ? K_WARN : K_SOFT, 0, 0);
	ST7735S_FillRect(0, AREA_Y, LCD_WIDTH, (uint8_t)(AREA_END - AREA_Y), K_BG);
	label("NOW", (uint8_t)(AREA_Y + 2u), K_SOFT);
	clock_text(now_b);
	if (!now())
		LB_Put(now_b, "NOT SET");
	text(now_b, 28, (uint8_t)(AREA_Y + 2u), now() ? K_TEXT : K_WARN, K_BG);
	for (unsigned i = 0; TPL[i]; i++) {
		b[i] = TPL[i];
		if (TPL[i] == '_')
			b[i] = k < n ? S.clk[k] : k == n ? '_' : ' ', k++;
		b[i + 1u] = 0;
	}
	ST7735S_FillRect(2, (uint8_t)(AREA_Y + 18u), (uint8_t)(LCD_WIDTH - 4u), 42, K_ACCENT);
	ST7735S_FillRect(3, (uint8_t)(AREA_Y + 19u), (uint8_t)(LCD_WIDTH - 6u), 40, THEME_Mix(K_BG, K_BAR, 1, 2));
	b[10] = 0;                           /* the date, then the time, large */
	UI_PrintString(b, 4, (uint8_t)(AREA_Y + 22u), K_TEXT, THEME_Mix(K_BG, K_BAR, 1, 2), 2);
	UI_PrintString(b + 11, 34, (uint8_t)(AREA_Y + 40u), K_TEXT, THEME_Mix(K_BG, K_BAR, 1, 2), 2);
	if (n == 8u) {                       /* the last known date is there: the time is what is left */
		text("TYPE THE UTC TIME,", 2, (uint8_t)(AREA_Y + 64u), K_SOFT, K_BG);
		text("* TO CHANGE THE DATE", 2, (uint8_t)(AREA_Y + 74u), K_SOFT, K_BG);
	} else {
		text("YEAR MONTH DAY HOUR", 2, (uint8_t)(AREA_Y + 64u), K_SOFT, K_BG);
		text("MINUTE. OR BY CABLE", 2, (uint8_t)(AREA_Y + 74u), K_SOFT, K_BG);
	}
	bottom(S.first_clock ? "MENU SET|EXIT SKIP" : "MENU SET|* DEL");
}

/* asking first: in a box over the screen */
static void draw_ask(void)
{
	char b[24];
	uint16_t box = K_BG;

	ST7735S_FillRect(6, 44, (uint8_t)(LCD_WIDTH - 12u), 40, K_TX);
	ST7735S_FillRect(7, 45, (uint8_t)(LCD_WIDTH - 14u), 38, box);
	for (unsigned i = 0; i < 4u; i++)    /* the corners rounded off */
		ST7735S_FillRect((uint8_t)(i & 1u ? LCD_WIDTH - 7u : 6u), (uint8_t)(i & 2u ? 83u : 44u), 1, 1, K_BG);
	if (S.ask == ASK_DELETE) {
		LbEntry_t e;
		LB_Get(K->rec, rec_at(S.sel), &e);
		LB_Put(LB_Put(b, e.call), "?");
		text("DELETE", (uint8_t)((LCD_WIDTH - 36u) / 2u), 52, K_TEXT, box);
		text(b, (uint8_t)((LCD_WIDTH - 6u * len_of(b)) / 2u), 66, K_WARN, box);
	} else {
		text("DROP THIS", (uint8_t)((LCD_WIDTH - 54u) / 2u), 52, K_TEXT, box);
		text("CONTACT?", (uint8_t)((LCD_WIDTH - 48u) / 2u), 66, K_WARN, box);
	}
	bottom("MENU YES|EXIT NO");
}

static void draw(bool full)
{
	if (full || S.full) {
		S.full = false;
		S.redraw = true;
		S.bar_sig = ~0u;
		ST7735S_FillRect(0, 0, LCD_WIDTH, LCD_HEIGHT, K_BG);
	}
	draw_bar();
	if (!S.redraw)
		return;
	S.redraw = false;
	switch (S.view) {
	case V_FORM:  draw_form(); break;
	case V_VIEW:  draw_view(); break;
	case V_CLOCK: draw_clock(); break;
	default:      draw_list(); break;
	}
	if (S.ask)                           /* over the view it asks about */
		draw_ask();
}

/* ------------------------------------------------------------------ keys */
static uint8_t mode_of_vfo(void)
{
	if (gVfo.mod == MOD_AM || (gVfo.mod == MOD_AUTO && gVfo.freq >= 10800000u && gVfo.freq < 13700000u))
		return LB_AM;
	if (gVfo.mod == MOD_USB)
		return LB_USB;
	return gVfo.narrow ? LB_NFM : LB_FM;
}

static void type_text(char *buf, uint8_t max, TextKind_t kind)
{
	TEXT_Start(&S.te, buf, max, kind);
	S.typing = true;
}

static void form_open(void)
{
	memset(&S.e, 0, sizeof S.e);
	S.e.freq = gVfo.freq;
	S.e.mode = mode_of_vfo();
	S.e.rst_s = S.e.rst_r = 59;
	S.field = F_CALL;
	S.name_auto = false;
	go(V_FORM);
	type_text(S.e.call, LB_CALL, TEXT_NAME);   /* the call first: '/' on 1, checked when done */
}

/* the call is in: the name of the last contact with it, unless one was typed */
static void name_fill(void)
{
	char name[LB_NAME + 1u];

	if (S.e.name[0] && !S.name_auto)
		return;
	if (LB_NameOf(K->rec, count(), S.e.call, name)) {
		LB_Put(S.e.name, name);
		LB_Put(S.filled, name);
		S.name_auto = true;
	} else if (S.name_auto) {            /* filled for a call that has changed since */
		S.e.name[0] = 0;
		S.name_auto = false;
	}
}

static void form_save(void)
{
	int d;

	if (!LB_CallOk(S.e.call)) {
		say("TYPE A CALL SIGN", K_WARN);
		S.field = F_CALL;
		return;
	}
	if (full()) {
		say("LOG FULL: DELETE ONE", K_TX);
		return;
	}
	if (S.e.name[0] && !LB_Fits(K->rec, s_room, true)) {
		say("NO ROOM FOR A NAME", K_TX);   /* 32 bytes left, not 41: the contact fits without it */
		S.field = F_NAME;
		return;
	}
	S.e.time = now();
	d = LB_Dupe(K->rec, count(), S.e.call, S.e.freq, S.e.time);
	if (!LB_Add(K->rec, s_room, &S.e)) {
		say("LOG FULL: DELETE ONE", K_TX);
		return;
	}
	if (S.e.time > LB_Last(K->rec))
		LB_SetLast(K->rec, S.e.time);
	changed();
	S.sel = S.top = 0;
	go(V_LIST);
	{
		char b[22];
		LB_Put(LB_Put(b, "SAVED "), S.e.call);
		say(d >= 0 ? "SAVED. IT IS A DUPE" : b, d >= 0 ? K_WARN : K_RX);
	}
}

/* a digit field: the frequency (8 digits, the point after the third) or a report (2 or 3) */
static void digits_key(KEY_Code_t k)
{
	char *buf = S.field == F_FREQ ? S.freq : S.rst;
	unsigned n = len_of(buf), max = S.field == F_FREQ ? 8u : 3u;
	int d = KEY_Digit(k);

	if (k == KEY_STAR) {
		if (n)
			buf[n - 1u] = 0;
	} else if (k == KEY_EXIT)
		S.typing = false;
	else if (k == KEY_MENU) {
		if (S.field == F_FREQ) {
			uint32_t f = 0;
			if (!n) {
				S.typing = false;
				return;
			}
			for (unsigned i = 0; i < 8u; i++)
				f = f * 10u + (uint32_t)(i < n ? buf[i] - '0' : 0);
			if (f < LB_F_MIN || f > LB_F_MAX) {
				say("1 TO 1340 MHZ", K_WARN);
				return;
			}
			S.e.freq = f;
		} else {
			uint16_t v = LB_Rst(buf);
			if (n && !v) {
				say("59 OR 599: R1-5 S1-9", K_WARN);
				return;
			}
			*(S.field == F_SENT ? &S.e.rst_s : &S.e.rst_r) = v;
		}
		S.typing = false;
	} else if (d >= 0 && n < max) {
		buf[n] = (char)('0' + d);
		buf[n + 1u] = 0;
	}
}

static AppsResult_t form_key(KEY_Code_t k)
{
	if (S.typing && (S.field == F_CALL || S.field == F_NAME || S.field == F_NOTE)) {
		TextResult_t r;
		if (S.field == F_CALL && k == KEY_1 && !S.te.numbers) {   /* 1 is the / of a call */
			if (S.te.len < S.te.max) {
				S.e.call[S.te.len++] = '/';
				S.e.call[S.te.len] = 0;
			}
			S.te.tap_key = -1;
			return APPS_STAY;
		}
		r = TEXT_Key(&S.te, k, gAppsUptimeMs);
		if (r == TEXT_EDITING)
			return APPS_STAY;
		S.typing = false;
		S.bar_sig = ~0u;
		if (S.field == F_CALL && r == TEXT_CANCEL && !S.e.call[0]) {
			go(V_LIST);                  /* EXIT before a letter: no contact after all */
			return APPS_STAY;
		}
		if (S.field == F_CALL && S.e.call[0] && !LB_CallOk(S.e.call)) {
			say("A-Z 0-9 / ONLY", K_WARN);
			type_text(S.e.call, LB_CALL, TEXT_NAME);
			return APPS_STAY;
		}
		if (S.field == F_NAME && !LB_NameOk(S.e.name)) {
			say("A-Z 0-9 . - ONLY", K_WARN);
			type_text(S.e.name, LB_NAME, TEXT_NAME);
			return APPS_STAY;
		}
		if (S.field == F_CALL && S.e.call[0])
			name_fill();
		if (S.field == F_NAME && S.name_auto) {   /* changed: the user's, kept if the call changes */
			unsigned i = 0;
			while (S.e.name[i] && S.e.name[i] == S.filled[i])
				i++;
			S.name_auto = S.e.name[i] == S.filled[i];
		}
		if (S.field == F_CALL && r == TEXT_DONE && S.e.call[0]) {
			S.field = F_NAME;            /* MENU three times saves: the call, the name, then save */
			type_text(S.e.name, LB_NAME, TEXT_NAME);
		} else if (S.field == F_NAME && r == TEXT_DONE)
			S.field = F_SAVE;
		return APPS_STAY;
	}
	if (S.typing) {
		digits_key(k);
		return APPS_STAY;
	}
	switch (k) {
	case KEY_UP:
		S.field = (uint8_t)((S.field + F_ROWS - 1u) % F_ROWS);
		break;
	case KEY_DOWN:
		S.field = (uint8_t)((S.field + 1u) % F_ROWS);
		break;
	case KEY_EXIT:
		if (S.e.call[0])
			S.ask = ASK_DROP;
		else
			go(V_LIST);
		break;
	case KEY_MENU:
		switch (S.field) {
		case F_CALL: type_text(S.e.call, LB_CALL, TEXT_NAME); break;
		case F_NAME: type_text(S.e.name, LB_NAME, TEXT_NAME); break;
		case F_NOTE: type_text(S.e.note, LB_NOTE, TEXT_FREE); break;
		case F_MODE: S.e.mode = (uint8_t)((S.e.mode + 1u) % LB_MODES); break;
		case F_FREQ: S.freq[0] = 0; S.typing = true; break;
		case F_SENT: case F_RCVD: S.rst[0] = 0; S.typing = true; break;
		default:     form_save(); break;
		}
		break;
	default:
		break;
	}
	return APPS_STAY;
}

static void clock_key(KEY_Code_t k)
{
	unsigned n = len_of(S.clk);
	int d = KEY_Digit(k);

	if (k == KEY_EXIT) {
		go(V_LIST);
		if (S.first_clock && !now())
			say("NO TIME ON CONTACTS", K_WARN);
		S.first_clock = false;
	} else if (k == KEY_STAR) {
		if (n)
			S.clk[n - 1u] = 0;
	} else if (k == KEY_MENU) {
		LbDate_t t;
		uint32_t u;
		const char *c = S.clk;
		if (n < 12u) {
			say("ALL 12 DIGITS", K_WARN);
			return;
		}
		t.y = (uint16_t)((c[0] - '0') * 1000 + (c[1] - '0') * 100 + (c[2] - '0') * 10 + (c[3] - '0'));
		t.mo = (uint8_t)((c[4] - '0') * 10 + (c[5] - '0'));
		t.d = (uint8_t)((c[6] - '0') * 10 + (c[7] - '0'));
		t.h = (uint8_t)((c[8] - '0') * 10 + (c[9] - '0'));
		t.mi = (uint8_t)((c[10] - '0') * 10 + (c[11] - '0'));
		t.s = 0;
		u = LB_Unix(&t);
		if (!u || !clock_set(u)) {
			say("NOT A DATE 2020-2099", K_WARN);
			return;
		}
		S.first_clock = false;
		go(V_LIST);
		say("CLOCK SET", K_RX);
	} else if (d >= 0 && n < 12u) {
		S.clk[n] = (char)('0' + d);
		S.clk[n + 1u] = 0;
	}
}

static AppsResult_t key(KEY_Code_t k)
{
	unsigned n = count();

	if (S.leaving)
		return k == KEY_EXIT ? APPS_EXIT : APPS_STAY;   /* a second EXIT does not wait */
	S.redraw = true;
	if (S.say_ms && !S.typing)
		S.say_ms = 0;                    /* a key ends what was said */
	if (S.ask) {
		if (k == KEY_MENU && S.ask == ASK_DELETE) {
			LbEntry_t e;
			LB_Get(K->rec, rec_at(S.sel), &e);
			if (LB_Delete(K->rec, rec_at(S.sel))) {
				char b[22];
				changed();
				LB_Put(LB_Put(b, "DELETED "), e.call);
				go(V_LIST);
				say(b, K_DIM);
			}
		} else if (k == KEY_MENU)
			go(V_LIST);
		else if (k == KEY_EXIT) {
			S.ask = ASK_NONE;
			S.full = true;
		}
		return APPS_STAY;
	}
	switch (S.view) {
	case V_FORM:
		return form_key(k);
	case V_CLOCK:
		clock_key(k);
		return APPS_STAY;
	case V_VIEW:
		if (k == KEY_EXIT)
			go(V_LIST);
		else if (k == KEY_UP && S.sel)
			S.sel--;
		else if (k == KEY_DOWN && S.sel + 1u < n)
			S.sel++;
		else if (k == KEY_STAR)
			S.ask = ASK_DELETE;
		return APPS_STAY;
	default:
		break;
	}
	switch (k) {                         /* the list */
	case KEY_EXIT:
		if (K->dirty && s_store && !s_broken) {
			try_save();
			if (K->dirty) {              /* within 5 s of the last save: wait for the next */
				S.leaving = true;
				S.leave_ms = gAppsUptimeMs;
				say("SAVING...", K_WARN);
				return APPS_STAY;
			}
		}
		return APPS_EXIT;
	case KEY_UP:
		if (S.sel)
			S.sel--;
		break;
	case KEY_DOWN:
		if (S.sel + 1u < n)
			S.sel++;
		break;
	case KEY_MENU:
		if (full())
			say("LOG FULL: DELETE ONE", K_TX);
		else
			form_open();
		break;
	case KEY_1:
		if (n)
			go(V_VIEW);
		break;
	case KEY_STAR:
		if (n)
			S.ask = ASK_DELETE;
		break;
	case KEY_0:
		S.clk[0] = 0;
		S.first_clock = false;
		go(V_CLOCK);
		break;
	default:
		break;
	}
	return APPS_STAY;
}

/* ------------------------------------------------------------------ the cable: !app ... */
static bool word(const char **a, const char *w)
{
	const char *p = *a;

	while (*p == ' ')
		p++;
	while (*w && *p == *w)
		p++, w++;
	if (*w || (*p && *p != ' '))
		return false;
	*a = p;
	return true;
}

static bool at_end(const char *a)
{
	while (*a == ' ')
		a++;
	return !*a;
}

static bool mon(const char *a)
{
	char b[112];
	uint32_t v, first = 1, many;

	if (word(&a, "log")) {
		unsigned n = count();
		many = n;
		if (LB_Number(&a, &first) && !LB_Number(&a, &many))
			many = n;
		if (!first || !at_end(a))
			return false;
		for (uint32_t i = first - 1u; i < n && i - (first - 1u) < many; i++) {
			LbEntry_t e;
			LB_Get(K->rec, (unsigned)i, &e);
			LB_Line(b, (unsigned)i + 1u, &e);
			MON_Line(b);
		}
		LB_Uint(LB_Put(b, "@end "), n);
		MON_Line(b);
		return true;
	}
	if (word(&a, "time")) {
		if (at_end(a)) {
			LB_Uint(LB_Put(b, "@time "), now());
			MON_Line(b);
			return true;
		}
		if (!LB_Number(&a, &v) || !at_end(a) || !clock_set(v))
			return false;
		S.redraw = true;
		return true;
	}
	if (word(&a, "info") && at_end(a)) {
		char *o = LB_Put(b, "@info LOGBOOK " APP_VERSION " count ");
		o = LB_Uint(o, count());
		o = LB_Uint(LB_Put(o, " max "), most());
		o = LB_Uint(LB_Put(o, " room "), room());
		o = LB_Uint(LB_Put(o, " clock "), now());
		o = LB_Put(LB_Put(o, " store "), s_broken ? "unreadable" : s_store ? "flash" : "none");
		LB_Uint(LB_Put(o, " unsaved "), K->dirty);
		MON_Line(b);
		return true;
	}
	return false;
}

/* ------------------------------------------------------------------ the app */
static void enter(void)
{
	uint32_t len;
	uint8_t *p = SCRATCH_Get(&len);
	const StorageFeature_t *st = (const StorageFeature_t *)SYS_Feature(SYS_FEATURE_STORE, 1u);
	const ClockFeature_t *ck = (const ClockFeature_t *)SYS_Feature(SYS_FEATURE_CLOCK, 1u);
	const AwakeFeature_t *aw = (const AwakeFeature_t *)SYS_Feature(SYS_FEATURE_AWAKE, 1u);
	bool kept, moved = false;

	memset(&S, 0, sizeof S);
	K = (Keep_t *)(void *)p;
	kept = len >= sizeof *K && K->magic == KEEP_MAGIC && K->rec[4] <= LB_LIMIT && K->hash == keep_hash();
	if (!kept) {
		memset(K, 0, offsetof(Keep_t, rec));
		LB_Init(K->rec);
	}
	s_store = st && st->size >= offsetof(StorageFeature_t, save) + sizeof st->save ? st : 0;
	s_cap = APPDATA_MAX;
	if (s_store && s_store->rev >= 2u && s_store->size >= offsetof(StorageFeature_t, capacity) + sizeof st->capacity)
		s_cap = s_store->capacity();
	if (s_cap > APPDATA_CAPACITY)
		s_cap = APPDATA_CAPACITY;
	if (s_store && !s_cap)               /* no sectors for this app */
		s_store = 0;
	s_room = s_store ? s_cap : APPDATA_CAPACITY;
	s_clock = ck && ck->size >= sizeof *ck && ck->now && ck->set ? ck : 0;
	s_broken = false;
	if (!(kept && K->dirty && LB_Valid(K->rec, LB_Bytes(K->rec), s_room))) {
		/* the flash's record; changes it has not got yet stay as they are in the scratch RAM (kept and dirty) */
		uint32_t n = s_store ? s_store->load(KEEP_KEY, K->rec, s_cap) : 0;
		K->dirty = 0;
		if (n && LB_Migrate(K->rec, n, s_room) == 1) {
			K->dirty = 1;                /* a 1.0 record: saved in 1.1's layout below; the flash keeps 1.0's till then */
			moved = true;
		} else if (n && !LB_Valid(K->rec, n, s_room)) {
			s_broken = true;             /* ours, but not whole: shown, never saved over */
			LB_Init(K->rec);
		} else if (!n)
			LB_Init(K->rec);
	}
	seal();
	palette();
	s_try_ms = gAppsUptimeMs;
	s_prev_mon = gMonApp;
	gMonApp = mon;
	S.view = V_LIST;
	S.redraw = S.full = true;
	if (aw && aw->size >= sizeof *aw && aw->hold)
		aw->hold(true);                  /* no sleep while open: the system ends it when the app is left */
	if (!now()) {                        /* the clock first, from the last date known */
		S.view = V_CLOCK;
		S.first_clock = true;
		LB_Ymd(S.clk, LB_Last(K->rec));
	}
	if (moved) {
		char b[22];
		LB_Put(LB_Uint(LB_Put(b, "UPDATED: "), count()), " KEPT");
		say(b, K_RX);
	}
	if (K->dirty && s_store)
		try_save();                      /* what the flash did not get last time, or the 1.0 record in 1.1's layout */
}

static void leave(void)
{
	if (S.typing)
		TEXT_End();
	S.typing = false;
	try_save();                          /* refused within 5 s of the last: it waits in the scratch RAM */
	if (gMonApp == mon)
		gMonApp = s_prev_mon;
	s_prev_mon = 0;
	s_store = 0;
}

static AppsResult_t tick(bool full)
{
	uint32_t t = now();

	if (K->dirty && s_store && !s_broken && gAppsUptimeMs - s_try_ms >= 1000u) {
		try_save();
		if (!K->dirty && !S.leaving)
			S.redraw = true;
	}
	if (S.leaving && (!K->dirty || gAppsUptimeMs - S.leave_ms >= LEAVE_MS))
		return APPS_EXIT;
	if (S.say_ms && gAppsUptimeMs - S.say_ms >= SAY_MS && !S.leaving) {
		S.say_ms = 0;
		S.redraw = true;
	}
	if (S.view == V_CLOCK && S.first_clock && t && !S.ask) {   /* set over the cable meanwhile: not needed now */
		S.first_clock = false;
		go(V_LIST);
		say("CLOCK SET", K_RX);
	}
	if (t / 60u != S.shown_min) {        /* the clock on the screen, once a minute */
		S.shown_min = t / 60u;
		if (S.view != V_VIEW)
			S.redraw = true;
	}
	draw(full);
	return APPS_STAY;
}

USER_APP("LOGBOOK", enter, key, tick, leave,
	"MENU  NEW CONTACT\nUP/DN  PICK\n1  OPEN ONE\n*  DELETE\n0  SET CLOCK\nEXIT  LEAVE\n"
	"IN A NEW CONTACT\nUP/DN  FIELD\nMENU  EDIT/SAVE\n*  DELETE CHAR\nF  123/ABC\n1  / IN A CALL\n"
	"THE NAME FILLS IN\nFROM THE LAST ONE\nWITH THAT CALL\n"
	"TIMES ARE UTC FROM\nTHE RADIO CLOCK: 0\nOR THE CABLE SETS IT\nA CALL ON THE SAME\nBAND IN 24 H IS\nMARKED DUPE\n"
	"NO SLEEP WHILE OPEN");
