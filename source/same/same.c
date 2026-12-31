/* WX ALERT: the seven weather radio channels of the US (NOAA) and Canada, receive only, and the alerts NOAA Weather Radio
 * sends on them (SAME, 47 CFR 11.31). Since 1.1 it is WEATHER too, in its place (Bandit 1.25 builds WEATHER no more): the
 * same id (1), so BUTTON MAP's WEATHER, Bandit Control's Listen and its Weather panel find it.
 *
 * As WEATHER: it opens on the strongest channel; the receiver is held by RADIO_Probe*, the audio always on (no squelch: the
 * stations send all the time). 1-7 a channel (WX1-WX7), UP/DOWN the next one, * the strongest again (each read three times,
 * as WEATHER reads them), the level, and the seven channels' levels at the last look for Bandit Control (SYS_FEATURE_LIVE:
 * WEATHER's ~LA and ~LB lines and its "!go" letters c and s, field for field). PTT leaves and transmits on the side as ever.
 *
 * The alerts: the received sound comes from HEAR (SYS_FEATURE_HEAR, Bandit 1.25), from the receive-audio wire on a radio that
 * has one, else from the DAC's output. A header shows the event, who sent it, the areas (the state from its FIPS code, the
 * county as a number), when it was issued (Julian day, UTC) and for how long, and the sender; with the system's clock
 * (SYS_FEATURE_CLOCK, set by Bandit Control) how long ago, and when it is over. A warning or an emergency sounds a strong
 * pattern of beeps and lights the screen, a watch three beeps, anything else one; the beeps wait for the station's own 1050 Hz
 * tone to end. The end of message is shown too. MENU lists the last ten (MENU on one opens it, 0 clears them), kept in the
 * app's own record (SYS_FEATURE_STORE).
 *
 * After EXIT (SYS_FEATURE_STAY): the selected side is put on the channel (VFO, its receive tone off) and the app stays there as
 * its mode: the main screen shows WX ALERT, and an alert beeps, lights the screen and says the event on the bottom line. It
 * ends when the side's frequency changes or another app opens; 0 switches it off. An alert heard there waits in the scratch
 * RAM until the app is opened, which keeps it; switched off before that, it is lost.
 * A system without HEAR (before Bandit 1.25, which refuses id 1 anyway) shows "NEEDS BANDIT 1.25" and does nothing else. */
#include "app/userapp.h"
#include "app/scratch.h"
#include "app/keys.h"
#include "driver/bk4819.h"
#include "module/feature.h"
#include "app/live.h"
#include "ui/level.h"
#include <stddef.h>
#include "samedec.h"

/* small before fast: over 16 KB an app runs from another place of the flash (module/map.h MAP_BIG) */
#pragma clang attribute push(__attribute__((minsize)), apply_to = function)

void *malloc(size_t n);                  /* the app's heap (Bandit 1.18): freed again when the app goes */
void free(void *p);

#define APP_AUTHOR "@cvhviz"
#define APP_ID 1                         /* WEATHER's (web/lib/userapp.js MOVED; updater.c takes it from Bandit 1.25) */

/* ------------------------------------------------------------------ the channels: 162.400 + 25 kHz each, and their WX numbers */
#define NCH 7                            /* WX1 to WX7, as WEATHER has them */
static const uint32_t FREQ[NCH] = { 16255000u, 16240000u, 16247500u, 16242500u, 16245000u, 16250000u, 16252500u };
static uint32_t freq_of(unsigned ch) { return FREQ[ch % NCH]; }

static unsigned len_of(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static bool same_text(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}
static char *put(char *o, const char *s) { while (*s) *o++ = *s++; *o = 0; return o; }
static char *put2(char *o, unsigned v) { *o++ = (char)('0' + v / 10u % 10u); *o++ = (char)('0' + v % 10u); *o = 0; return o; }
static char *put3(char *o, unsigned v) { *o++ = (char)('0' + v / 100u % 10u); return put2(o, v); }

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
#define K_SOFT   C[THEME_COUNT]
#define K_SEL    C[THEME_COUNT + 1u]     /* a chosen row: the system's (island.c raised) */
static const ThemeFeature_t *s_tags, *s_keys;

#define INFO_Y   15u
#define AREA_END 114u
#define KEYS_Y   118u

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
	if (s_tags && (!s_tags->tag || !s_tags->tag_w))
		s_tags = 0;
	if (s_keys && !s_keys->keys)
		s_keys = 0;
}

static uint8_t tag_w(const char *s) { return s_tags ? s_tags->tag_w(s) : (uint8_t)(6u * len_of(s) + 3u); }

/* a badge, the system's where it has them; the x after it */
static uint8_t tag(uint8_t x, uint8_t y, const char *s, uint16_t fill, uint16_t fg, uint16_t around)
{
	uint8_t w = tag_w(s);

	if (x + w > LCD_WIDTH)
		return x;
	if (s_tags)
		return s_tags->tag(x, y, s, fill, fg, around);
	ST7735S_FillRect(x, y, w, 9, fill);
	UI_PrintString(s, (uint8_t)(x + 2), (uint8_t)(y + 1), fg, fill, 1);
	return (uint8_t)(x + w);
}

#define PG_OPS 40u
#include "page.h"

/* on the background; PG_FN: these are called from many places */
PG_FN void at(const char *s, uint8_t x, uint8_t y, uint16_t c) { PG_Text(s, x, y, c, K_BG, 1); }
PG_FN uint8_t badge(uint8_t x, uint8_t y, const char *s, uint16_t fill) { return PG_Tag(x, y, s, fill, K_BG, K_BG); }

static char     s_say[22];               /* a line on the bottom for a while, in place of the keys */
static uint16_t s_say_ms, s_say_color;

static void say(const char *t, uint16_t color)
{
	unsigned i = 0;
	for (; t[i] && i < 21u; i++)
		s_say[i] = t[i];
	s_say[i] = 0;
	s_say_ms = 3000;
	s_say_color = color;
}

static void bottom(const char *keys)
{
	const char *what = s_say_ms ? s_say : keys;

	if (PG_Own(0, AREA_END, LCD_WIDTH, LCD_HEIGHT - AREA_END, pg_hash(what, s_say_ms ? s_say_color : 0u)))
		return;
	ST7735S_FillRect(0, AREA_END, LCD_WIDTH, (uint8_t)(LCD_HEIGHT - AREA_END), K_BG);
	if (s_say_ms)
		UI_PrintPadded(s_say, 1, KEYS_Y, s_say_color, K_BG, 21);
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
				b[k++] = *s == '_' ? ' ' : *s;
		b[k] = 0;
		UI_PrintPadded(b, 1, KEYS_Y, K_SOFT, K_BG, 21);
	}
}

/* ------------------------------------------------------------------ the alerts: newest first */
#define KEEP     10u
#define KEEP_KEY 0x32585741u             /* "AWX2": 1.1 keeps when each was heard */
#define F_EOM    1u                      /* its end of message came */
typedef struct {
	uint8_t flags, agree;                /* agree: how many of the bursts read the same, of votes */
	uint8_t votes, spare;
	uint32_t at;                         /* when it was heard, unix seconds (SYS_FEATURE_CLOCK); 0 not known */
	char    h[SAME_HDR_MAX + 1u];
} Alert_t;
typedef struct {
	uint32_t n;
	Alert_t  a[KEEP];
} List_t;

static List_t *s_list;                   /* malloc'd while open */
static const StorageFeature_t *s_store;
static uint32_t s_kept;                  /* the hash of what the flash has */
static bool     s_nostay;                /* 0: it closes on EXIT */
static uint8_t  s_ch;                    /* 0: WX1, 162.550 */

static uint32_t hash(const uint8_t *b, uint32_t n)
{
	uint32_t h = 2166136261u;
	while (n--)
		h = (h ^ *b++) * 16777619u;
	return h;
}

/* the system's clock (Bandit 1.25, set by Bandit Control): unix seconds, 0 not known */
static uint32_t now_unix(void)
{
	const ClockFeature_t *c = (const ClockFeature_t *)SYS_Feature(SYS_FEATURE_CLOCK, CLOCK_FEATURE_REV);
	return c && c->size >= offsetof(ClockFeature_t, now) + sizeof c->now && c->now ? c->now() : 0;
}

/* newest first; the newest's header again is not a new alert */
static bool add(List_t *l, const char *h, uint8_t agree, uint8_t votes)
{
	if (l->n && same_text(l->a[0].h, h))
		return false;
	for (unsigned i = KEEP - 1u; i; i--)
		l->a[i] = l->a[i - 1u];
	l->a[0].flags = 0;
	l->a[0].agree = agree;
	l->a[0].votes = votes;
	l->a[0].at = now_unix();
	{
		unsigned i = 0;
		for (; h[i] && i < SAME_HDR_MAX; i++)
			l->a[0].h[i] = h[i];
		l->a[0].h[i] = 0;
	}
	if (l->n < KEEP)
		l->n++;
	return true;
}

/* The record: [0] bit 0 closes on EXIT, [1] the channel, [2] how many, then each: flags, agree << 4 | votes, when it was
 * heard (4 bytes, the lowest first), length, the characters. As many of the newest as fit. */
#define REC_EACH 7u
#define REC_MAX (3u + KEEP * (REC_EACH + SAME_HDR_MAX))
static uint32_t pack(uint8_t *b, uint32_t max)
{
	uint32_t at = 3;
	unsigned k = 0;

	b[0] = s_nostay ? 1u : 0u;
	b[1] = s_ch;
	for (unsigned i = 0; s_list && i < s_list->n; i++) {
		const Alert_t *a = &s_list->a[i];
		uint32_t len = len_of(a->h);
		if (at + REC_EACH + len > max)
			break;
		b[at++] = a->flags;
		b[at++] = (uint8_t)(a->agree << 4 | (a->votes & 15u));
		for (unsigned j = 0; j < 4u; j++)
			b[at++] = (uint8_t)(a->at >> (8u * j));
		b[at++] = (uint8_t)len;
		for (uint32_t j = 0; j < len; j++)
			b[at++] = (uint8_t)a->h[j];
		k++;
	}
	b[2] = (uint8_t)k;
	return at;
}

static uint32_t room(void)
{
	uint32_t c = APPDATA_MAX;
	if (s_store && s_store->rev >= 2u && s_store->size >= offsetof(StorageFeature_t, capacity) + sizeof s_store->capacity)
		c = s_store->capacity();
	return c < REC_MAX ? c : REC_MAX;
}

static void load(void)
{
	const StorageFeature_t *st = (const StorageFeature_t *)SYS_Feature(SYS_FEATURE_STORE, 1u);
	uint8_t *b;
	uint32_t n, at = 3, max;

	s_store = st && st->size >= offsetof(StorageFeature_t, save) + sizeof st->save ? st : 0;
	s_list->n = 0;
	if (!s_store || !(b = malloc(max = room())))
		return;
	n = s_store->load(KEEP_KEY, b, max);
	if (n >= 3u) {
		s_nostay = (b[0] & 1u) != 0;
		s_ch = b[1] < NCH ? b[1] : 0;
		for (unsigned i = 0; i < b[2] && i < KEEP && at + REC_EACH <= n; i++) {
			Alert_t *a = &s_list->a[s_list->n];
			unsigned len = b[at + 6];
			if (len > SAME_HDR_MAX || at + REC_EACH + len > n)
				break;
			a->flags = b[at];
			a->agree = b[at + 1] >> 4;
			a->votes = b[at + 1] & 15u;
			a->at = (uint32_t)b[at + 2] | (uint32_t)b[at + 3] << 8 | (uint32_t)b[at + 4] << 16 | (uint32_t)b[at + 5] << 24;
			for (unsigned j = 0; j < len; j++)
				a->h[j] = (char)b[at + REC_EACH + j];
			a->h[len] = 0;
			at += REC_EACH + len;
			s_list->n++;
		}
	}
	s_kept = hash(b, pack(b, max));
	free(b);
}

static bool keep(void)                   /* false: the flash refused it */
{
	uint8_t *b;
	uint32_t n, h, max;

	if (!s_store || !(b = malloc(max = room())))
		return !s_store;
	n = pack(b, max);
	h = hash(b, n);
	if (h != s_kept && s_store->save(KEEP_KEY, b, n))
		s_kept = h;
	free(b);
	return h == s_kept;
}

/* ------------------------------------------------------------------ what the mode heard, kept for the app in the scratch RAM
 * A mode may not write the flash, and the app's RAM is cleared when it opens; the scratch RAM outlives both until another app,
 * the remote's picture or the power switch takes it: the hash says so. Half way into it, clear of TEXT's box at its end. */
#define BOX_MAGIC 0x32425857u            /* "WXB2" */
typedef struct {
	uint32_t magic, hash;
	List_t   l;
} Box_t;
static Box_t *s_box;

static uint32_t box_hash(void) { return hash((const uint8_t *)&s_box->l, sizeof s_box->l); }
static void box_seal(void) { s_box->magic = BOX_MAGIC; s_box->hash = box_hash(); }

static void box_find(void)
{
	uint32_t len;
	uint8_t *p = SCRATCH_Get(&len);

	s_box = (Box_t *)(void *)(p + ((len / 2u) & ~3u));
	if (s_box->magic != BOX_MAGIC || s_box->hash != box_hash() || s_box->l.n > KEEP)
		memset(s_box, 0, sizeof *s_box);
}

static void box_take(void)               /* onto the list, oldest first, so the newest ends on top */
{
	for (unsigned i = s_box->l.n; i--; )
		if (add(s_list, s_box->l.a[i].h, s_box->l.a[i].agree, s_box->l.a[i].votes)) {
			s_list->a[0].flags = s_box->l.a[i].flags;
			s_list->a[0].at = s_box->l.a[i].at;
		}
}

/* ------------------------------------------------------------------ the sound: HEAR's 24 kHz to 8 kHz, in its interrupt */
#define RING 2048u                       /* 256 ms */
static const HearFeature_t *s_hear;      /* 0: the system has no HEAR (before Bandit 1.25) */
static int16_t *s_ring;
static volatile uint32_t s_wn;           /* samples written, ever */
static uint32_t s_rn;                    /* and read */
static int32_t  s_sum;
static uint8_t  s_k3, s_src;
static uint32_t s_try;
static SameDec_t *s_dec;

static void tap(const int16_t *x, uint32_t n)
{
	int16_t *r = s_ring;
	uint32_t w = s_wn;
	int32_t sum = s_sum;
	unsigned k = s_k3;

	if (!r)
		return;
	for (uint32_t i = 0; i < n; i++) {
		sum += x[i];
		if (++k == 3u) {
			int32_t v = sum >> 2;
			r[w++ & (RING - 1u)] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
			sum = 0;
			k = 0;
		}
	}
	s_sum = sum;
	s_k3 = (uint8_t)k;
	s_wn = w;
}

static bool sound_start(void)            /* the buffers; false: no room */
{
	s_ring = malloc(RING * sizeof(int16_t));
	s_dec = malloc(sizeof(SameDec_t));
	if (!s_ring || !s_dec)
		return false;
	SAME_Init(s_dec);
	s_wn = s_rn = 0;
	s_sum = 0;
	s_k3 = 0;
	s_try = 0;
	s_src = 0;
	return true;
}

static void sound_end(void)
{
	if (s_hear)
		s_hear->stop();                  /* before the ring goes: the tap is not called after this */
	s_src = 0;
	free(s_ring);
	free(s_dec);
	s_ring = 0;
	s_dec = 0;
}

/* each tick: hearing, started again if it stopped (a second apart), and what came, decoded */
static unsigned sound_tick(void)
{
	unsigned ev = 0;
	uint32_t w;

	if (!s_hear || !s_ring || !s_dec)
		return 0;
	s_src = s_hear->source();
	if (!s_src && (!s_try || gAppsUptimeMs - s_try >= 1000u)) {
		s_try = gAppsUptimeMs | 1u;
		s_sum = 0;
		s_k3 = 0;
		s_rn = s_wn;
		s_src = s_hear->start(tap);
	}
	w = s_wn;
	if (w - s_rn > RING) {               /* behind by more than the ring: the oldest are lost */
		s_rn = w - RING / 2u;
	}
	while (s_rn != w) {
		uint32_t from = s_rn & (RING - 1u), n = w - s_rn;
		if (n > RING - from)
			n = RING - from;
		ev |= SAME_Feed(s_dec, s_ring + from, n);
		s_rn += n;
	}
	return ev;
}

/* ------------------------------------------------------------------ beeps: away from 1050 Hz and the two tones */
typedef struct { uint16_t hz, ms, gap; } Note_t;
static const Note_t STRONG[] = {
	{ 1320, 160, 50 }, { 880, 160, 50 }, { 1320, 160, 50 }, { 880, 160, 50 }, { 1320, 160, 50 }, { 880, 160, 400 },
	{ 1320, 160, 50 }, { 880, 160, 50 }, { 1320, 160, 50 }, { 880, 160, 50 }, { 1320, 160, 50 }, { 880, 160, 400 },
	{ 1320, 160, 50 }, { 880, 160, 50 }, { 1320, 160, 50 }, { 880, 160, 50 }, { 1320, 160, 50 }, { 880, 400, 0 },
};
static const Note_t WATCH[] = { { 1320, 200, 150 }, { 1320, 200, 150 }, { 1320, 200, 0 } };
static const Note_t ONE[] = { { 1320, 250, 0 } };
static const Note_t *s_notes;
static uint8_t  s_note_n, s_note_i;
static uint32_t s_note_at;

static void beeps(const Note_t *n, uint8_t count)
{
	s_notes = n;
	s_note_n = count;
	s_note_i = 0;
	s_note_at = gAppsUptimeMs;
}
#define BEEPS(t) beeps(t, (uint8_t)(sizeof t / sizeof t[0]))

static void beep_tick(void)
{
	if (!s_notes || (int32_t)(gAppsUptimeMs - s_note_at) < 0)
		return;
	if (s_note_i >= s_note_n) {
		s_notes = 0;
		return;
	}
	RADIO_Beep(s_notes[s_note_i].hz, s_notes[s_note_i].ms);
	s_note_at = gAppsUptimeMs + s_notes[s_note_i].ms + s_notes[s_note_i].gap;
	s_note_i++;
}

/* The beeps wait for the station's own 1050 Hz tone to end (15 s at most), or 2 s when none comes: the radio plays the
 * tone itself, and on a radio without the wire a beep takes the DAC's output, so nothing is heard while it sounds. */
static uint8_t  s_alarm;                 /* the level waiting to be beeped; 0 none */
static bool     s_tone;                  /* the 1050 Hz tone is on now */
static uint32_t s_alarm_at, s_alarm_max;

static void alarm(unsigned level)        /* a header: the screen lit now, the beeps soon */
{
	uint32_t now = gAppsUptimeMs;

	APP_Notify();                        /* the screen lit, the green LED */
	if (level > s_alarm)
		s_alarm = (uint8_t)level;
	s_alarm_max = now + 15000u;
	s_alarm_at = s_tone ? s_alarm_max : now + 2000u;
}

static void alarm_tone(bool on)
{
	s_tone = on;
	if (s_alarm)
		s_alarm_at = on ? s_alarm_max : gAppsUptimeMs;
}

static void alarm_tick(void)
{
	uint32_t now = gAppsUptimeMs;

	if (!s_alarm || ((int32_t)(now - s_alarm_at) < 0 && (int32_t)(now - s_alarm_max) < 0))
		return;
	if (s_alarm >= 3u)
		BEEPS(STRONG);
	else if (s_alarm == 2u)
		BEEPS(WATCH);
	else
		BEEPS(ONE);
	s_alarm = 0;
}

/* ------------------------------------------------------------------ an alert in words */
static const char *level_word(unsigned level, const char *ev)
{
	if (ev[2] == 'T' || (ev[0] == 'D' && ev[1] == 'M' && ev[2] == 'O'))
		return "TEST";
	return level >= 3u ? (ev[2] == 'E' || ev[2] == 'I' || ev[2] == 'N' || ev[2] == 'M' ? "EMERGENCY" : "WARNING")
	     : level == 2u ? "WATCH" : ev[2] == 'S' ? "STATEMENT" : "MESSAGE";
}

static uint16_t level_color(unsigned level) { return level >= 3u ? K_TX : level == 2u ? K_WARN : K_INFO; }

static const char *event_name(const SameMsg_t *m)
{
	static char b[22];
	const char *n = SAME_EventName(m->event);
	if (n)
		return n;
	put(put(b, "EVENT "), m->event);
	return b;
}

/* one area: "OH 173", "OH ALL", "ALL US", a part of it "OH 173/NW"; ss 2 digits of the FIPS code */
static char *area_text(char *o, const char *a)
{
	static const char *const PART[10] = { "", "NW", "N", "NE", "W", "C", "E", "SW", "S", "SE" };
	unsigned st = (unsigned)(a[1] - '0') * 10u + (unsigned)(a[2] - '0');
	unsigned co = (unsigned)(a[3] - '0') * 100u + (unsigned)(a[4] - '0') * 10u + (unsigned)(a[5] - '0');
	const char *s = SAME_State(st);

	if (!st && !co)
		return put(o, "ALL US");
	if (s)
		o = put(o, s);
	else {
		o = put(o, "ST");
		o = put2(o, st);
	}
	*o++ = ' ';
	o = co ? put3(o, co) : put(o, "ALL");
	if (a[0] != '0')
		o = put(put(o, "/"), PART[a[0] - '0']);
	return o;
}

/* the areas in lines of up to 21 characters; how many lines */
static unsigned area_lines(const SameMsg_t *m, char (*l)[22], unsigned max)
{
	unsigned n = 0, at = 0;
	char one[12];

	for (unsigned i = 0; i < m->n; i++) {
		unsigned w = (unsigned)(area_text(one, m->area[i]) - one);
		if (at && at + 1u + w > 21u) {
			n++;
			at = 0;
		}
		if (n >= max)
			return n;
		if (at)
			l[n][at++] = ' ';
		for (unsigned j = 0; j < w; j++)
			l[n][at++] = one[j];
		l[n][at] = 0;
	}
	return at ? n + 1u : n;
}

/* "18:29Z" */
static char *hhmm(char *o, unsigned min)
{
	o = put2(o, min / 60u % 24u);
	*o++ = ':';
	o = put2(o, min % 60u);
	*o++ = 'Z';
	*o = 0;
	return o;
}

/* ------------------------------------------------------------------ the screens */
enum { V_MAIN, V_ALERT, V_LIST };
static uint8_t  s_view, s_sel, s_top, s_area_top;
static bool     s_redraw, s_needs, s_mode, s_as_mode, s_exit;
static uint16_t s_level, s_ms;
static uint8_t  s_looks;                 /* how often all seven were looked at (~LB) */
static uint16_t s_all[NCH];              /* their levels then */

static void draw_bar(void)
{
	const char *right;
	uint16_t fill = K_DIM;

	if (s_needs)
		right = "1.25", fill = K_WARN;
	else if (s_tone)
		right = "TONE", fill = K_TX;
	else if (s_src)
		right = "RX", fill = K_RX;       /* receive only, and hearing */
	else
		right = "WAIT", fill = K_WARN;   /* the sound not had yet (tried again each second) */
	if (!PG_Own(0, 0, LCD_WIDTH, 0, 8))
		UI_TitleBar("WX ALERT", "");
	badge((uint8_t)(UI_BAR_RIGHT_END - 1u - tag_w(right)), 1, right, fill);
}

static void draw_needs(void)
{
	at("NEEDS BANDIT 1.25", 13, 40, K_WARN);
	at("THIS SYSTEM CANNOT", 10, 60, K_SOFT);
	at("GIVE APPS THE SOUND", 7, 71, K_SOFT);
	at("IT RECEIVES", 31, 82, K_SOFT);
	bottom("|EXIT LEAVE");
}

/* WEATHER's: the level and its dBm, 30 segments from red, weak, to green, strong. Only what changed; all of it: they are not there */
static void draw_level(bool all)
{
	static int was, was_lit;
	char b[12], *o;
	int dbm = (int)s_level / 2 - 160, lit;

	if (!all && dbm <= was + 1 && dbm >= was - 1)      /* one dB up and down again is not worth a drawing */
		dbm = was;
	lit = (dbm + 130) * 30 / 90;
	lit = lit < 0 ? 0 : lit > 30 ? 30 : lit;
	if (all || dbm != was) {
		o = APPS_PutInt(b, dbm);
		put(o, " dBm");
		UI_PrintPadded(b, 74, 52, K_TEXT, K_BG, 8);
	}
	if (all)                             /* something else may have been there: between them too */
		ST7735S_FillRect(4, 63, 119, 8, K_BG);
	for (int i = 0; i < 30; i++)
		if (all || (i < lit) != (i < was_lit))
			ST7735S_FillRect((uint8_t)(4 + 4 * i), 63, 3, 8,
			                 i >= lit ? THEME_Mix(K_BG, K_DIM, 1u, 4u) : LEVEL_Color(3 * i - 127, K_TX, K_WARN, K_RX));
	was = dbm;
	was_lit = lit;
}

/* the newest alert, on one line under the channels */
static void draw_last(void)
{
	SameMsg_t m;

	if (s_list->n && SAME_Parse(s_list->a[0].h, &m)) {
		unsigned lv = SAME_Level(m.event);
		char t[18];
		const char *nm = event_name(&m);
		unsigned k = 0;
		uint8_t x = badge(4, 102, m.event, level_color(lv));
		for (; nm[k] && k < 16u; k++)
			t[k] = nm[k];
		t[k] = 0;
		at(t, (uint8_t)(x + 3u), 103, s_list->a[0].flags & F_EOM ? K_DIM : K_TEXT);
	} else
		at("NO ALERTS HEARD", 4, 103, K_DIM);
}

/* WEATHER's station: WX tag, NOAA / CANADA, the frequency large, the level, the seven channels; and the newest alert */
static void draw_main(void)
{
	char b[22];
	uint8_t x = 4;

	b[0] = 'W'; b[1] = 'X'; b[2] = (char)('1' + s_ch); b[3] = 0;
	(void)badge(4, 16, b, K_ACCENT);
	at("NOAA / CANADA", 40, 17, K_SOFT);
	UI_FormatFreq(b, freq_of(s_ch));
	b[7] = 0;                            /* "162.475": the channels need three places */
	PG_Text(b, 4, 28, K_TEXT, K_BG, 2);
	(void)PG_Tag(85, 34, "MHz", K_BG, K_SOFT, K_BG);
	at("SIGNAL", 4, 52, K_SOFT);
	{
		bool there = PG_Own(74, 52, 48, 8, 16);
		draw_level(!PG_Own(4, 63, 119, 8, 16) || !there);
	}
	at("CHANNEL", 4, 80, K_SOFT);
	for (int i = 0; i < NCH; i++) {
		b[0] = (char)('1' + i);
		b[1] = 0;
		x = (uint8_t)(PG_Tag(x, 90, b, i == s_ch ? K_ACCENT : THEME_Mix(K_BG, K_DIM, 1u, 3u), i == s_ch ? K_BG : K_TEXT, K_BG) + 3u);
	}
	draw_last();
	bottom("* BEST|MENU ALERTS");
}

/* ------------------------------------------------------------------ times, with the system's clock */
/* days since 1970-01-01 of 1 January of year y (H. Hinnant's days_from_civil) */
static int32_t jan1(int32_t y)
{
	int32_t yy = y - 1, era = yy / 400, yoe = yy - era * 400, doy = 306, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

static int32_t year_of(int32_t days)     /* the year a day since 1970 is in */
{
	int32_t y = 1970 + days / 366;
	while (jan1(y + 1) <= days)
		y++;
	return y;
}

/* when it was issued, unix seconds, from its Julian day and time: in the year of now, or the year before if that is in the
 * future by more than a day; 0 without the clock */
static uint32_t issued_unix(const SameMsg_t *m, uint32_t now)
{
	int32_t d = (int32_t)(now / 86400u), y = year_of(d), t = jan1(y) + (int32_t)m->day - 1;

	if (!now)
		return 0;
	if (t > d + 1)
		t = jan1(y - 1) + (int32_t)m->day - 1;
	return (uint32_t)t * 86400u + m->hh * 3600u + m->mm * 60u;
}

/* "12M AGO", "3H AGO", "2D AGO", "NOW" */
static char *ago(char *o, uint32_t s)
{
	if (s < 60u)
		return put(o, "NOW");
	o = APPS_PutInt(o, (int)(s < 3600u ? s / 60u : s < 172800u ? s / 3600u : s / 86400u));
	return put(o, s < 3600u ? "M AGO" : s < 172800u ? "H AGO" : "D AGO");
}

/* an event name in up to two lines of 21, broken between words */
static unsigned name_lines(const char *s, char (*l)[22])
{
	unsigned n = len_of(s), cut = n;

	if (n <= 21u) {
		put(l[0], s);
		return 1;
	}
	for (unsigned i = 0; i <= 21u; i++)
		if (s[i] == ' ')
			cut = i;
	if (cut > 21u)
		cut = 21u;
	for (unsigned i = 0; i < cut; i++)
		l[0][i] = s[i];
	l[0][cut] = 0;
	s += cut + (s[cut] == ' ');
	{
		unsigned i = 0;
		for (; s[i] && i < 21u; i++)
			l[1][i] = s[i];
		l[1][i] = 0;
	}
	return 2;
}

static unsigned s_area_n;                /* lines of areas of the alert shown */

static void draw_alert(void)
{
	const Alert_t *a = &s_list->a[s_sel];
	SameMsg_t m;
	char b[22], *o, l[8][22];
	unsigned lv, n, end;
	uint32_t now, sent;
	bool over;
	uint8_t x, y;

	if (!SAME_Parse(a->h, &m)) {
		at("NOT READABLE", 4, 30, K_WARN);
		bottom("|EXIT BACK");
		return;
	}
	lv = SAME_Level(m.event);
	x = badge(4, 15, level_word(lv, m.event), level_color(lv));
	x = PG_Tag((uint8_t)(x + 3u), 15, m.org, THEME_Mix(K_BG, K_DIM, 1, 3), K_TEXT, K_BG);
	if (a->flags & F_EOM)
		x = badge((uint8_t)(x + 3u), 15, "ENDED", K_RX);
	n = name_lines(event_name(&m), l);
	for (unsigned i = 0; i < n; i++)
		at(l[i], 4, (uint8_t)(27u + 10u * i), lv >= 3u ? K_TX : K_TEXT);
	y = 49;
	at("FROM", 4, y, K_SOFT);
	at(SAME_OrgName(m.org), 34, y, K_TEXT);
	y = (uint8_t)(y + 10u);
	at("BY", 4, y, K_SOFT);
	at(m.sender, 34, y, K_TEXT);
	o = APPS_PutInt(b, a->agree);        /* how many of the bursts read the same, of how many */
	*o++ = '/';
	APPS_PutInt(o, a->votes);
	at(b, (uint8_t)(LCD_WIDTH - 4u - 6u * len_of(b)), y, K_SOFT);
	y = (uint8_t)(y + 10u);
	now = now_unix();
	sent = issued_unix(&m, now);
	if (sent && sent <= now + 300u) {    /* the clock is known: "18:29Z 12M AGO" */
		o = hhmm(b, m.hh * 60u + m.mm);
		*o++ = ' ';
		ago(o, now > sent ? now - sent : 0u);
	} else {
		o = put(b, "DAY ");
		o = put3(o, m.day);
		*o++ = ' ';
		hhmm(o, m.hh * 60u + m.mm);
		sent = 0;
	}
	at("SENT", 4, y, K_SOFT);
	at(b, 34, y, K_TEXT);
	y = (uint8_t)(y + 10u);
	over = sent && now >= sent + m.purge_min * 60u;
	o = APPS_PutInt(b, (int)(m.purge_min / 60u));
	*o++ = ':';
	o = put2(o, m.purge_min % 60u);
	o = put(o, " TO ");
	end = m.hh * 60u + m.mm + m.purge_min;
	o = hhmm(o, end);
	if (end >= 24u * 60u) {              /* a day or more later */
		*o++ = '+';
		APPS_PutInt(o, (int)(end / (24u * 60u)));
	}
	at(over ? "OVER" : "FOR", 4, y, over ? K_DIM : K_SOFT);
	at(b, 34, y, over ? K_DIM : K_TEXT);
	y = (uint8_t)(y + 11u);
	s_area_n = area_lines(&m, l, 8);
	if (s_area_top + 2u > s_area_n)
		s_area_top = (uint8_t)(s_area_n > 2u ? s_area_n - 2u : 0u);
	for (unsigned i = 0; i < 2u && s_area_top + i < s_area_n; i++)
		at(l[s_area_top + i], 4, (uint8_t)(y + 10u * i), K_TEXT);
	bottom(s_area_n > 2u ? "UP/DN AREAS|EXIT BACK" : "|EXIT BACK");
}

#define ROWS 6u
#define ROW_H 14u                       /* a badge is 11 high: 1 clear of it in the row, and a gap to the next */
static void draw_list(void)
{
	char b[22];

	at("ALERTS HEARD", 4, INFO_Y, K_SOFT);
	APPS_PutInt(b, (int)s_list->n);
	at(b, (uint8_t)(LCD_WIDTH - 4u - 6u * len_of(b)), INFO_Y, K_SOFT);
	if (!s_list->n) {
		at("NONE YET", 40, 60, K_DIM);
		bottom("|EXIT BACK");
		return;
	}
	if (s_sel < s_top)
		s_top = s_sel;
	if (s_sel >= s_top + ROWS)
		s_top = (uint8_t)(s_sel - ROWS + 1u);
	for (unsigned r = 0; r < ROWS && s_top + r < s_list->n; r++) {
		unsigned i = s_top + r;
		uint8_t y = (uint8_t)(26u + ROW_H * r);
		bool on = i == s_sel;
		uint16_t bg = on ? K_SEL : K_BG;
		SameMsg_t m;

		if (on)
			PG_Box(2, y, LCD_WIDTH - 4u, 13, bg, true);
		if (!SAME_Parse(s_list->a[i].h, &m)) {
			PG_Text("?", 4, (uint8_t)(y + 3u), K_WARN, bg, 1);
			continue;
		}
		{
			unsigned lv = SAME_Level(m.event);
			const char *nm = event_name(&m);
			char t[16];
			unsigned k = 0;
			if (s_tags)
				PG_Tag(4, (uint8_t)(y + 2u), m.event, level_color(lv), K_BG, bg);
			else {
				PG_Box(4, y + 2u, 21, 9, level_color(lv), false);
				PG_Text(m.event, 6, (uint8_t)(y + 3u), K_BG, level_color(lv), 1);
			}
			for (; nm[k] && k < 15u; k++)
				t[k] = nm[k];
			t[k] = 0;
			PG_Text(t, 31, (uint8_t)(y + 3u), K_TEXT, bg, 1);
		}
	}
	bottom("MENU OPEN|0 CLR|EXIT");
}

static void draw(bool full)
{
	static uint32_t was;
	uint32_t bar = s_needs | s_tone << 1 | (s_src != 0) << 2;

	if (full) {
		PG_Reset();
		ST7735S_FillRect(0, 0, LCD_WIDTH, LCD_HEIGHT, K_BG);
	}
	if (!full && !s_redraw && bar == was)
		return;
	was = bar;
	s_redraw = false;
	PG_Begin();
	draw_bar();
	if (s_needs)
		draw_needs();
	else if (s_view == V_ALERT && s_list->n)
		draw_alert();
	else if (s_view == V_LIST)
		draw_list();
	else
		draw_main();
	PG_End();
}

/* ------------------------------------------------------------------ the receiver, as WEATHER holds it */
static uint16_t s_af, s_hush;            /* REG_47 with the sound on; ms it stays off yet after a tuning */
static bool     s_on;                    /* the receiver is set up (RADIO_ProbeListen) */

/* From one channel to the next the chip's audio output keeps its power (the system's BK4819_RxRetune), and the sound is off for a
 * moment: the whole set-up again would be a pop in the speaker each time. */
static void tune(int ch)
{
	s_ch = (uint8_t)((ch + NCH) % NCH);
	if (!s_on) {
		const LightFeature_t *light = (const LightFeature_t *)SYS_Feature(SYS_FEATURE_LIGHT, 1);
		Modulation_t mod = gVfo.mod;
		gVfo.mod = MOD_FM;               /* a side on AM would be heard as AM here */
		RADIO_ProbeListen(FREQ[s_ch]);
		gVfo.mod = mod;
		s_af = BK4819_ReadRegister(0x47);
		s_on = true;
		if (light)                       /* the station is there all the time: a lit LED says nothing and takes power */
			light->led(false, false);
	} else {
		BK4819_WriteRegister(0x47, (uint16_t)(s_af & ~0x0F00u));
		BK4819_SetFrequency(FREQ[s_ch]);
		BK4819_WriteRegister(0x30, 0x0200);
		BK4819_WriteRegister(0x30, 0xBFF1);
		s_hush = 60;
	}
	s_level = RADIO_ProbeLevel();
	s_redraw = true;
}

static void hush_tick(void)
{
	if (s_hush && !(s_hush = s_hush > APP_TICK_MS ? (uint16_t)(s_hush - APP_TICK_MS) : 0))
		BK4819_WriteRegister(0x47, s_af);
}

/* WEATHER's look: each channel read three times, 40 ms to settle the first time, summed (one read 20 ms after a hop often
 * picked a channel of noise). Half a second in which nothing is heard: what came meanwhile is let go. */
static void look(bool best)
{
	uint16_t sum[NCH] = { 0 };
	int ch = 0;

	RADIO_ProbeListen(0);
	s_on = false;
	s_hush = 0;
	(void)RADIO_ProbeRssi(FREQ[0], 20000);           /* the VHF front end on before the first counts */
	for (int round = 0; round < 3; round++)
		for (int i = 0; i < NCH; i++) {
			SYSTEM_WatchdogClear();
			sum[i] = (uint16_t)(sum[i] + RADIO_ProbeRssi(FREQ[i], round ? 15000 : 40000));
		}
	for (int i = 0; i < NCH; i++) {
		if (sum[i] > sum[ch])
			ch = i;
		s_all[i] = (uint16_t)(sum[i] / 3u);
	}
	s_looks++;
	tune(best ? ch : s_ch);
	s_rn = s_wn;                         /* the sound of the look, not a station's */
}

/* ------------------------------------------------------------------ Bandit Control (SYS_FEATURE_LIVE), as WEATHER says it */
static const LiveFeature_t *s_live;

static void live(void)                   /* ~LA: the frequency, its level in dBm, the channel 1-7 */
{
	s_live->num((int32_t)FREQ[s_ch]);
	s_live->num((int)s_level / 2 - 160);
	s_live->num(s_ch + 1);
}

static void live_more(void)              /* ~LB: how often all seven were looked at, and their levels then */
{
	s_live->num(s_looks);
	for (int i = 0; i < NCH; i++)
		s_live->num((int)s_all[i] / 2 - 160);
}

static bool act(char what, int32_t v)    /* "!go": c a channel 1-7, s look at all seven, 0 and stay, 1 and go to the best */
{
	if (what == 'c' && v >= 1 && v <= NCH)
		tune((int)v - 1);
	else if (what == 's' && (v == 0 || v == 1))
		look(v == 1);
	else
		return false;
	return true;
}

static void live_on(bool on)
{
	if (!on) {
		if (s_live)
			s_live->app(0);
		s_live = 0;
		return;
	}
	if ((s_live = (const LiveFeature_t *)SYS_Feature(SYS_FEATURE_LIVE, 2u)) != 0) {
		s_live->app(live);
		s_live->go(act);
		if (s_live->rev >= 3u)
			s_live->more(live_more);
	}
}

/* ------------------------------------------------------------------ what was heard */
static void heard_open(unsigned ev)      /* with the app open */
{
	SameMsg_t m;

	if (ev & SAME_HEADER && SAME_Parse(s_dec->out, &m)) {
		if (add(s_list, s_dec->out, s_dec->agree, s_dec->votes)) {
			s_sel = 0;
			s_area_top = 0;
			s_view = V_ALERT;
			alarm(SAME_Level(m.event));
		}
		s_redraw = true;
	}
	if (ev & SAME_BAD)
		say("ALERT NOT READABLE", K_WARN);
	if (ev & SAME_TONE) {
		alarm_tone(true);
		say("1050 HZ ALERT TONE", K_TX);
		APP_Notify();
	}
	if (ev & SAME_TONE_END)
		alarm_tone(false);
	if (ev & SAME_EOM) {
		if (s_list->n && !(s_list->a[0].flags & F_EOM)) {
			s_list->a[0].flags |= F_EOM;
			s_redraw = true;
		}
		say("END OF MESSAGE", K_RX);
	}
	if (ev)
		s_redraw = true;
}

static void heard_mode(unsigned ev)      /* as the main screen's mode */
{
	SameMsg_t m;

	if (ev & SAME_HEADER && SAME_Parse(s_dec->out, &m) && add(&s_box->l, s_dec->out, s_dec->agree, s_dec->votes)) {
		unsigned lv = SAME_Level(m.event);
		box_seal();
		APP_ModeSay(event_name(&m), lv >= 3u ? K_TX : K_WARN);
		alarm(lv);
	}
	if (ev & SAME_TONE) {
		if (!s_alarm)                    /* else the event's name stays on the line */
			APP_ModeSay("WX ALERT TONE", K_TX);
		alarm_tone(true);
		APP_Notify();
	}
	if (ev & SAME_TONE_END)
		alarm_tone(false);
	if (ev & SAME_EOM && s_box->l.n) {
		s_box->l.a[0].flags |= F_EOM;
		box_seal();
		APP_ModeSay("WX END OF MESSAGE", K_RX);
	}
}

/* ------------------------------------------------------------------ as the main screen's mode (APP_Stay) */
static void mode_end(void)
{
	if (!s_mode)
		return;
	sound_end();
	s_mode = false;
}

static void mode_tick(bool run)
{
	if (!run) {
		mode_end();
		return;
	}
	if (!BK4819_ReadRegister(BK4819_REG_30))   /* the sleep's duty cycle turned the receiver off: on again (as TEXT) */
		RADIO_Apply();
	heard_mode(sound_tick());
	alarm_tick();
	beep_tick();
}

/* ------------------------------------------------------------------ the app */
static void enter(void)
{
	const HearFeature_t *h = (const HearFeature_t *)SYS_Feature(SYS_FEATURE_HEAR, HEAR_FEATURE_REV);

	palette();
	s_hear = h && h->size >= offsetof(HearFeature_t, count) + sizeof h->count ? h : 0;
	s_needs = !s_hear;
	s_exit = false;
	s_as_mode = gAppMode != 0;
	s_notes = 0;
	s_alarm = 0;
	s_tone = false;
	if (s_needs)                         /* before Bandit 1.25: the notice and nothing else */
		return;
	if (gAppMode) {                      /* as the main screen's mode: leave() follows at once */
		box_find();
		s_mode = sound_start();
		if (!s_mode)
			sound_end();
		return;
	}
	s_list = malloc(sizeof *s_list);
	if (!s_list || !sound_start()) {
		sound_end();
		s_needs = true;                  /* no room: shown as the notice would be, which says nothing wrong */
		return;
	}
	load();
	box_find();
	box_take();
	s_view = V_MAIN;
	s_sel = s_top = s_area_top = 0;
	s_tone = false;
	s_ms = 0;
	s_redraw = true;
	live_on(true);
	RADIO_ProbeBegin();
	look(true);                          /* as WEATHER: on the strongest */
}

static void leave(void)
{
	if (s_as_mode) {
		if (!s_mode || !APP_Background(mode_tick))
			mode_end();
		return;
	}
	if (s_needs) {
		free(s_list);
		s_list = 0;
		return;
	}
	live_on(false);
	sound_end();
	s_on = false;
	s_hush = 0;
	RADIO_ProbeListen(0);
	RADIO_ProbeEnd();
	if (keep() && s_box->l.n) {          /* the flash has them now */
		s_box->l.n = 0;
		box_seal();
	}
	free(s_list);
	s_list = 0;
	if (s_exit && !s_nostay) {           /* EXIT: it goes on as the side's mode, on the channel */
		const StayFeature_t *st = (const StayFeature_t *)SYS_Feature(SYS_FEATURE_STAY, STAY_FEATURE_REV);
		if (st && st->size >= sizeof *st && st->stay && APP_TuneFreq(freq_of(s_ch))) {
			if (gVfo.rx_tone) {          /* the stations send no tone */
				gVfo.rx_tone = 0;
				RADIO_Apply();
			}
			st->stay(true);
		}
	}
}

static AppsResult_t key(KEY_Code_t k)
{
	int d = KEY_Digit(k);

	if (s_needs)
		return k == KEY_ACT_EXIT ? APPS_EXIT : APPS_STAY;
	s_redraw = true;
	s_say_ms = 0;
	if (s_view == V_ALERT) {
		if (k == KEY_ACT_EXIT)
			s_view = s_list->n > 1u ? V_LIST : V_MAIN;
		else if (k == KEY_ACT_UP && s_area_top)
			s_area_top--;
		else if (k == KEY_ACT_DOWN && s_area_top + 2u < s_area_n)
			s_area_top++;
		else if (k == KEY_ACT_MENU)
			s_view = V_LIST;
		return APPS_STAY;
	}
	if (s_view == V_LIST) {
		if (k == KEY_ACT_EXIT)
			s_view = V_MAIN;
		else if (k == KEY_ACT_UP && s_sel)
			s_sel--;
		else if (k == KEY_ACT_DOWN && s_sel + 1u < s_list->n)
			s_sel++;
		else if (k == KEY_ACT_MENU && s_list->n) {
			s_view = V_ALERT;
			s_area_top = 0;
		} else if (d == 0) {
			s_list->n = 0;
			s_sel = s_top = 0;
			say("LIST CLEARED", K_SOFT);
		}
		return APPS_STAY;
	}
	if (k == KEY_ACT_EXIT) {
		s_exit = true;
		return APPS_EXIT;
	}
	if (d >= 1 && d <= NCH)              /* as WEATHER: WX1 to WX7, the next one, the strongest */
		tune(d - 1);
	else if (k == KEY_ACT_UP)
		tune(s_ch + 1);
	else if (k == KEY_ACT_DOWN)
		tune(s_ch - 1);
	else if (k == KEY_STAR)
		look(true);
	else if (k == KEY_ACT_MENU) {
		s_view = V_LIST;
		s_sel = s_top = 0;
	} else if (k == KEY_0) {
		bool can = SYS_Feature(SYS_FEATURE_STAY, STAY_FEATURE_REV) != 0;
		s_nostay = can && !s_nostay;
		say(!can ? "NO STAY ON THIS SYSTEM" : s_nostay ? "CLOSES ON EXIT" : "LISTENS AFTER EXIT", K_SOFT);
	}
	return APPS_STAY;
}

static AppsResult_t tick(bool full)
{
	if (s_needs) {
		if (full)
			draw(true);
		return APPS_STAY;
	}
	hush_tick();
	heard_open(sound_tick());
	alarm_tick();
	beep_tick();
	if (s_say_ms) {
		s_say_ms = s_say_ms > APP_TICK_MS ? (uint16_t)(s_say_ms - APP_TICK_MS) : 0;
		if (!s_say_ms)
			s_redraw = true;
	}
	if ((s_ms = (uint16_t)(s_ms + APP_TICK_MS)) >= 250u) {
		s_ms = 0;
		s_level = RADIO_ProbeLevel();
		if (s_view == V_MAIN && !full && !s_redraw)
			draw_level(false);
	}
	draw(full);
	return APPS_STAY;
}

#pragma clang attribute pop

USER_APP_RX("WX ALERT", enter, key, tick, leave,
	"1-7  CHANNEL\nUP/DN  NEXT\n*  STRONGEST\nMENU  ALERTS\n0  LISTEN ON\nEXIT  BACK/LEAVE\nALERTS HEARD:\nMENU  OPEN\n0  CLEAR\n"
	"LISTEN ON:\nAFTER EXIT THE RADIO STAYS ON THE CHANNEL AND WATCHES FOR ALERTS, UNTIL A NEW FREQUENCY OR APP.");
