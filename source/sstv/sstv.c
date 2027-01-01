/* SSTV: Robot 36 and PD120 pictures, as the space station sends them (437.550 or 145.800 MHz), on the display and over Bluetooth LE to a
 * phone. It only receives: nothing here can key the transmitter.
 * From UV-5R-Mini-Apps by MegaTheLEGEND and contributors (https://github.com/MegaTheLEGEND/UV-5R-Mini-Apps), where @ok1cdj made it. 1.7:
 * the screens in Bandit's look, the settings in a list, and the sound from the system (SYS_FEATURE_HEAR, Bandit 1.25) in place of the
 * app's own handling of the converter and the DAC. The decoder and what goes to the phone are as they were in 1.6.
 *
 * The 24 kHz samples come into a ring in the interrupt and go through sstv_core.c; sstv_link.c makes the phone's frames and the display's
 * rows, sstv_ble.c sends them. The ring is emptied first in every tick and between the things a page draws; the display gets one row
 * of the picture a tick, and a row that finds the last one still waiting is left out. A sample never is.
 *
 * Screens: waiting (station, tuning, level, phone); the picture with how far it is; SETUP; HOW IT RUNS, for reports.
 * Keys: MENU the setup, V/M the next station (not in the middle of a picture), UP/DOWN 2.5 kHz up or down for the Doppler shift, six
 * digits a frequency in kHz, * clears the picture, EXIT back or leave. */
#include <stddef.h>
#include "app/userapp.h"
#include "app/apps.h"
#include "app/audiolink.h"
#include "app/input.h"
#include "driver/bk4819.h"
#include "driver/wire.h"
#include "module/feature.h"
#include "ui/level.h"
#include "sstv_ble.h"
#include "sstv_link.h"

#pragma clang attribute push(__attribute__((minsize)), apply_to = function)   /* the decoder is in a file of its own */

void *malloc(size_t n);
void free(void *p);

#define APP_VERSION "1.7"
#define APP_NEEDS "SYS_FEATURE_HEAR"

#define RING     4096u                   /* 170 ms */
#define EMPTY    (-32768)                /* a slot already read: a sample is (reading - 512) * 16, never this */
#define CHUNK    64u
#define F_ISS_U  43755000u               /* 10 Hz units */
#define F_ISS_V  14580000u
#define OFF_STEP 250                     /* 2.5 kHz */
#define OFF_MAX  1500                    /* 437.550 MHz from the ISS is up to 10 kHz off */
#define F_MIN    13000000u               /* what can be typed */
#define F_MAX    52000000u
#define KEEP_KEY 0x53533033u             /* "SS03": the layout of Keep_t */
#define TOP      12u                     /* the picture on the display: under the title */

enum { SRC_ISS_U, SRC_ISS_V, SRC_VFO, SRC_TYPED, SRC_N };
static const char *const SRC_LONG[SRC_N] = { "SPACE STATION, UHF", "SPACE STATION, VHF", "YOUR VFO", "TYPED FREQUENCY" };
static const char *const SRC_SHORT[SRC_N] = { "ISS 437", "ISS 145", "YOUR VFO", "TYPED" };

typedef struct {                         /* what the app keeps between openings */
	uint8_t  src, flat, large, down;     /* down: the receiver's sound turned down, 6 dB each */
	uint32_t typed;                      /* 10 Hz units, 0: none yet */
} Keep_t;

typedef struct {
	int16_t    ring[RING];
	Sstv_t     rx;
	SstvLink_t link;
	uint8_t    row[2u * SSTV_RGB_W];     /* a picture row for the display */
	uint8_t    colours[SSTV_KEEP_C];     /* of the kept picture; the last member: without the room for it the app does without */
} Mem_t;
_Static_assert(SSTV_KEEP_Y <= BLE_KEEP, "the kept picture's brightness is in Bluetooth's RAM");

enum { P_MAIN, P_SETUP, P_RUNS };
enum { R_STATION, R_FILTERS, R_PHONE, R_LEVEL, R_RUNS, R_N };
enum { PIC_NONE, PIC_COMES, PIC_DONE, PIC_LOST };

static Mem_t *s_m;
static const HearFeature_t *s_hear;
static const StorageFeature_t *s_st;
static const InputFeature_t *s_in;
static bool     s_tuning;                /* UP and DOWN are the app's own: silent(), below */
static Keep_t   s_keep;
static bool     s_dirty;                 /* s_keep is not saved yet (a save is refused within 5 s of the last) */
static uint32_t s_freq, s_rd;            /* s_freq: without s_off */
static volatile uint32_t s_wr;
static int32_t  s_off;                   /* tuned away from it, 10 Hz units; not saved */
static uint16_t s_keep2b, s_keep48;
static bool     s_listen;
static uint8_t  s_page, s_sel;
static const char *s_why;
static char     s_entry[7];
static uint8_t  s_entry_n;
static bool     s_keeps;                 /* there is room to keep a picture */
static uint32_t s_try;                   /* when the sound was last asked for */
/* the picture */
static uint8_t  s_pic, s_mode;
static uint16_t s_pair, s_pairs, s_shown;   /* s_shown: rows of it so far */
static uint32_t s_pair_ms10;             /* a pair's length, 10 us */
static bool     s_phone, s_sent;         /* the phone listened all along; it has the whole picture */
static uint32_t s_dropped;               /* BLE_Dropped() as the picture began */
static bool     s_row, s_wipe;           /* a picture row waits; the picture's place is to be cleared */
static uint8_t  s_row_y;
static uint16_t s_again;                 /* the kept picture is drawn again from this row on; SSTV_RGB_H: no */
static uint32_t s_note_t;                /* the tuning is shown under the picture until then */
/* the level in the converter's steps, 0 to 1023: this second's sums from 432, and the last second's */
static int32_t  s_lv_sum;
static uint64_t s_lv_sq;
static uint32_t s_lv_n;
static uint16_t s_lv_lo, s_lv_hi, s_rest, s_rms, s_lo, s_hi;
static uint32_t s_t, s_status_t, s_start_t, s_cpu_t, s_page_t;
/* how it keeps up: the ring found full, picture rows left out, the longest time between drains (ms), the decoder's share of the
 * processor in percent, the samples a second and the fewest (0: none yet) */
static uint32_t s_ovr, s_left, s_gap, s_busy, s_got, s_rate, s_low;
static uint8_t  s_cpu;
/* The clock says how many samples should have come: s_lag of them are behind, s_least at the least (they come in blocks), s_due is the
 * clock's remainder. More than that are made up */
static int32_t  s_lag, s_least;
static uint32_t s_due;
static int16_t  s_held;                  /* the last sample */
static bool     s_filling;

static uint32_t ms_of(uint32_t raw) { return (uint32_t)((uint64_t)raw * 1000u / SYSTEM_TicksPerSec()); }
static void drain(void);

/* ------------------------------------------------------------------ the look (as WX ALERT) */
static unsigned len_of(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }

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


#define PG_OPS 32u
#include "page.h"

/* each of these may take some ms: the samples are read between them */
PG_FN void breathe(void) { if (s_listen && ms_of(SYSTEM_Raw() - s_t) >= 20u) drain(); }
PG_FN void at(const char *s, unsigned x, unsigned y, uint16_t c) { PG_Text(s, x, y, c, K_BG, 1); breathe(); }
PG_FN void right(const char *s, unsigned y, uint16_t c) { at(s, LCD_WIDTH - 2u - 6u * len_of(s), y, c); }
PG_FN void big(const char *s, unsigned y, uint16_t c) { PG_Text(s, 4, y, c, K_BG, 2); breathe(); }
PG_FN void badge(unsigned x, unsigned y, const char *s, uint16_t fill, uint16_t fg) { (void)PG_Tag((uint8_t)x, (uint8_t)y, s, fill, fg, K_BG); breathe(); }
PG_FN uint16_t grey(unsigned of) { return THEME_Mix(K_BG, K_DIM, 1u, of); }

static void bottom(const char *keys)
{
	if (PG_Own(0, 114, LCD_WIDTH, LCD_HEIGHT - 114u, pg_hash(keys, 0)))
		return;
	ST7735S_FillRect(0, 114, LCD_WIDTH, (uint8_t)(LCD_HEIGHT - 114u), K_BG);
	if (s_keys)
		s_keys->keys(keys);
	else
		UI_PrintPadded(keys, 1, KEYS_Y, K_SOFT, K_BG, 21);
	breathe();
}

static void meter(unsigned y, int dbm)   /* as RAILROAD's: 30 segments from red, weak, to green, strong. Only those that change */
{
	static int was;
	int lit = (dbm + 130) * 30 / 90;
	bool all = !PG_Own(4, y, 119, 8, 8);

	lit = lit < 0 ? 0 : lit > 30 ? 30 : lit;
	for (int i = 0; i < 30; i++)
		if (all || (i < lit) != (i < was))
			ST7735S_FillRect((uint8_t)(4 + 4 * i), (uint8_t)y, 3, 8,
			                 i >= lit ? grey(4) : LEVEL_Color(3 * i - 127, K_TX, K_WARN, K_RX));
	was = lit;
	breathe();
}

static void item(unsigned i, const char *l, const char *v)
{
	unsigned y = 16u + 19u * i;
	bool on = i == s_sel;
	uint16_t f = on ? K_ACCENT : grey(7);

	PG_Box(3, y, 122, 17, f, true);
	PG_Text(l, 8, y + 5u, K_TEXT, f, 1);
	PG_Text(v, 121u - 6u * len_of(v), y + 5u, on ? K_TEXT : K_SOFT, f, 1);
	breathe();
}

/* ------------------------------------------------------------------ what the decoder gives */
void SSTV_Out(uint8_t type, const uint8_t *frame, unsigned n)
{
	if (type == SSTV_T_START)
		s_start_t = SYSTEM_Ms();
	BLE_Frame(type, frame, n);
}

void SSTV_OutRow(uint16_t row, const uint8_t *p)
{
	if (!row) {
		s_wipe = true;
		s_again = SSTV_RGB_H;
	}
	s_shown = (uint16_t)(row + 1u);
	if (s_row) {
		s_left++;
		return;
	}
	memcpy(s_m->row, p, sizeof s_m->row);
	s_row_y = (uint8_t)(TOP + row);
	s_row = true;
}

static void decoder(uint8_t id)          /* from the start, in the format chosen */
{
	SSTV_Init(&s_m->rx, s_keep.large ? SSTV_PD_W : SSTV_RGB_W);
	SSTV_LinkInit(&s_m->link, s_keep.large ? SSTV_F_PACK : SSTV_F_RGB565, id);
}

static void no_picture(void)
{
	s_pic = PIC_NONE;
	s_shown = 0;
	s_row = s_wipe = false;
	s_again = SSTV_RGB_H;
}

static void keep(void)                   /* at 128 points a picture is kept and sent from there */
{
	bool on = s_keeps && !s_keep.large;
	uint8_t *y = BLE_Deep(!on);

	SSTV_Stop(&s_m->rx);                 /* after that: its END goes into the new queue */
	SSTV_LinkKeep(y, on ? s_m->colours : 0);
}

static void watch(void)                  /* every tick: is there a picture, how far is it, has the phone got it */
{
	const SstvMode_t *m = s_m->rx.m;

	if (m) {
		if (s_pic != PIC_COMES || s_m->rx.pair < s_pair) {   /* a new one, perhaps right after the last */
			s_pic = PIC_COMES;
			s_shown = 0;
			s_wipe = true;
			s_again = SSTV_RGB_H;
			s_mode = m->mode;
			s_pairs = m->pairs;
			s_pair_ms10 = m->period * m->turns;
			s_phone = BLE_Listening();
			s_dropped = BLE_Dropped();
			s_sent = false;
			if (s_entry_n == 0 && s_page == P_MAIN)
				s_page_t = 0;
		}
		s_pair = s_m->rx.pair;
	} else if (s_pic == PIC_COMES)
		s_pic = s_pair + 3u >= s_pairs ? PIC_DONE : PIC_LOST;
	if (!BLE_Listening() || BLE_Dropped() != s_dropped)
		s_phone = false;
	if (s_pic > PIC_COMES && !s_sent)
		s_sent = s_m->link.ky ? BLE_Listening() && !s_m->link.pics : s_phone && BLE_Idle();
}

/* ------------------------------------------------------------------ the receiver */
static bool typable(uint32_t f) { return f >= F_MIN && f <= F_MAX; }

static void filters(void)                /* REG_2B bits 10, 9, 8: receive high-pass, low-pass, de-emphasis off; REG_48 bits 10-11: 0, -6, -12, -18 dB */
{
	unsigned g = (s_keep48 >> 10 & 3u) + s_keep.down;

	BK4819_WriteRegister(0x2B, s_keep.flat ? (uint16_t)(s_keep2b | 0x0700u) : s_keep2b);
	BK4819_WriteRegister(0x48, (uint16_t)((s_keep48 & ~0x0C00u) | (g > 3u ? 3u : g) << 10));
}

static void listen_at(void)
{
	Modulation_t mod = gVfo.mod;

	gVfo.mod = MOD_FM;                   /* a side on AM would be heard as AM here */
	RADIO_ProbeListen((uint32_t)((int32_t)s_freq + s_off));
	gVfo.mod = mod;
	filters();                           /* it may have set REG_2B */
}

static void step(int32_t by)             /* the decoder is left alone: it bridges the few ms without a signal */
{
	if (s_off + by > OFF_MAX || s_off + by < -OFF_MAX)
		return;
	s_off += by;
	s_note_t = SYSTEM_Ms() + 2500u;
	listen_at();
}

/* A key's beep takes the DAC's output, where the sound is read, and two rows of the picture are lost. A claimed key has none: so UP and
 * DOWN are claimed while a picture comes, as they are pressed again and again in a pass. They come as edges then, not to key() */
#define TUNE_KEYS (INPUT_BIT(KEY_UP) | INPUT_BIT(KEY_DOWN))
static void silent(void)
{
	bool want = s_pic == PIC_COMES && s_page == P_MAIN && !s_entry_n;
	InputEdge_t e[4];
	uint8_t n;

	if (!s_in)
		return;
	if (want != s_tuning) {
		if (s_tuning)
			s_in->release(TUNE_KEYS);
		s_tuning = want && s_in->claim(TUNE_KEYS);
		while (s_in->edges(e, 4))        /* from before */
			;
	}
	while (s_tuning && (n = s_in->edges(e, 4)) != 0)
		for (uint8_t i = 0; i < n; i++)
			if (e[i].down && (e[i].contact == KEY_UP || e[i].contact == KEY_DOWN)) {
				step(e[i].contact == KEY_UP ? OFF_STEP : -OFF_STEP);
				s_page_t = 0;
			}
}

static void tune(void)
{
	s_off = 0;
	s_freq = s_keep.src == SRC_VFO ? gVfo.freq : s_keep.src == SRC_TYPED ? s_keep.typed : s_keep.src == SRC_ISS_V ? F_ISS_V : F_ISS_U;
	if (!s_listen)
		return;
	SSTV_Stop(&s_m->rx);
	decoder(s_m->link.id);               /* a picture before goes on to the phone */
	no_picture();
	listen_at();
}

static void save(void)
{
	s_dirty = s_st && s_st->save(KEEP_KEY, &s_keep, sizeof s_keep) != sizeof s_keep;
}

static void station(void)                /* the next one */
{
	s_keep.src = (uint8_t)((s_keep.src + 1u) % SRC_N);
	if (s_keep.src == SRC_TYPED && !s_keep.typed)
		s_keep.src = 0;
	tune();
	save();
}

static void digit(int d)                 /* the sixth makes a frequency in kHz */
{
	uint32_t khz = 0;

	if (s_entry_n >= 6u)                 /* one that was refused */
		s_entry_n = 0;
	s_entry[s_entry_n++] = (char)('0' + d);
	s_entry[s_entry_n] = 0;
	if (s_entry_n < 6u)
		return;
	for (unsigned i = 0; i < 6u; i++)
		khz = khz * 10u + (uint32_t)(s_entry[i] - '0');
	if (!typable(khz * 100u))
		return;                          /* it stays, in red */
	s_entry_n = 0;
	s_keep.typed = khz * 100u;
	s_keep.src = SRC_TYPED;
	tune();
	save();
}

/* ------------------------------------------------------------------ the sound */
static void level_clear(void)
{
	s_lv_sum = 0;
	s_lv_sq = 0;
	s_lv_n = 0;
	s_lv_lo = 1023;
	s_lv_hi = 0;
}

static void level(const int16_t *x, unsigned n)
{
	for (unsigned i = 0; i < n; i++) {
		int32_t v = x[i] / 16 + 512, d = v - 432;
		s_lv_sum += d;
		s_lv_sq += (uint32_t)(d * d);
		if (v < s_lv_lo) s_lv_lo = (uint16_t)v;
		if (v > s_lv_hi) s_lv_hi = (uint16_t)v;
	}
	s_lv_n += n;
}

static void level_done(void)             // once a second
{
	int32_t mean;
	uint32_t var, r = 0;

	if (s_lv_n) {
		mean = s_lv_sum / (int32_t)s_lv_n;
		var = (uint32_t)(s_lv_sq / s_lv_n) - (uint32_t)(mean * mean);
		while ((r + 1u) * (r + 1u) <= var && r < 1023u)
			r++;
		s_rest = (uint16_t)(432 + mean);
		s_rms = (uint16_t)r;
		s_lo = s_lv_lo;
		s_hi = s_lv_hi;
	}
	level_clear();
}

static void tap(const int16_t *x, uint32_t n)   /* in the interrupt: only copy */
{
	uint32_t w = s_wr;

	for (uint32_t i = 0; i < n; i++) {
		s_m->ring[w] = x[i];
		w = (w + 1u) % RING;
	}
	s_wr = w;
}

static void sound(void)                  /* begun, and begun again a second after something took it */
{
	if (s_hear->source() || (s_try && gAppsUptimeMs - s_try < 1000u))
		return;
	s_try = gAppsUptimeMs | 1u;
	for (unsigned i = 0; i < RING; i++)
		s_m->ring[i] = EMPTY;
	s_rd = s_wr = 0;
	s_filling = false;
	(void)s_hear->start(tap);
}

static void fill(uint32_t raw, unsigned got, bool lost)  // raw: the time since the last drain, which gave got samples
{
	int16_t x[CHUNK];
	uint64_t due;
	int32_t miss;

	if (lost) {                          // after an overflow, from the start
		s_filling = false;
		return;
	}
	if (!s_filling) {
		s_filling = true;
		s_lag = s_least = 0;
		s_due = 0;
		return;
	}
	due = (uint64_t)raw * WIRE_RATE + s_due;
	s_due = (uint32_t)(due % SYSTEM_TicksPerSec());
	s_lag += (int32_t)(due / SYSTEM_TicksPerSec()) - (int32_t)got;
	if (s_lag < s_least)
		s_least = s_lag;
	miss = s_lag - s_least - (int32_t)WIRE_BLOCK;    // a block may be under way
	if (miss < 8)
		return;
	s_lag -= miss;
	for (unsigned i = 0; i < CHUNK; i++)
		x[i] = s_held;
	for (; miss > 0; miss -= (int32_t)CHUNK)
		SSTV_Feed(&s_m->rx, x, miss < (int32_t)CHUNK ? (unsigned)miss : CHUNK);
}

static void drain(void)
{
	int16_t *r = s_m->ring, x[CHUNK];
	uint32_t now = SYSTEM_Raw(), raw = now - s_t, gap = ms_of(raw), used, all;
	unsigned n, got = 0;
	bool lost;

	s_t = now;
	if (gap > s_gap)
		s_gap = gap;
	do {
		for (n = 0; n < CHUNK && r[s_rd] != EMPTY; n++) {
			x[n] = r[s_rd];
			r[s_rd] = EMPTY;
			s_rd = (s_rd + 1u) % RING;
		}
		SSTV_Feed(&s_m->rx, x, n);
		if (s_page == P_RUNS)
			level(x, n);
		if (n)
			s_held = x[n - 1u];
		got += n;
	} while (n == CHUNK && got < RING);
	lost = got >= RING || gap * (WIRE_RATE / 1000u) >= RING;   // the wire went round the ring: samples lost
	if (lost)
		s_ovr++;
	fill(raw, got, lost);
	used = SYSTEM_Raw() - now;
	s_busy += used;
	s_got += got;
	all = now - s_cpu_t;
	if (all >= SYSTEM_TicksPerSec()) {
		s_cpu = (uint8_t)(s_busy / (all / 100u));
		s_rate = (uint32_t)((uint64_t)s_got * SYSTEM_TicksPerSec() / all);
		if (!s_low || s_rate < s_low)
			s_low = s_rate;
		s_busy = s_got = 0;
		level_done();
		s_cpu_t = now;
	}
}

static void phone(void)
{
	uint32_t now = SYSTEM_Ms();
	uint8_t f[SSTV_WIRE_MAX];
	bool more, joined;

	more = SSTV_LinkSend(BLE_Room(), BLE_Idle());
	BLE_Fast(s_keep.large || (more && SSTV_State(&s_m->rx) == SSTV_S_WAIT));   // what is left of a picture: nothing to disturb
	BLE_Tick();
	joined = BLE_Joined();
	if (joined)
		SSTV_LinkAgain();
	if (joined || now - s_start_t >= 5000u) {
		SSTV_LinkStart();
		s_start_t = now;
	}
	if (now - s_status_t >= 1000u) {
		s_status_t = now;
		if (BLE_Listening()) {
			int dbm = RADIO_ProbeLevel() / 2 - 160;
			SSTV_Out(SSTV_T_STATUS, f, SSTV_Status(f, SSTV_State(&s_m->rx), (int8_t)(dbm < -128 ? -128 : dbm > 127 ? 127 : dbm), SSTV_Snr(&s_m->rx)));
		}
	}
}

/* ------------------------------------------------------------------ opening and leaving */
static void enter(void)
{
	const HearFeature_t *h = (const HearFeature_t *)SYS_Feature(SYS_FEATURE_HEAR, HEAR_FEATURE_REV);
	const StorageFeature_t *st = (const StorageFeature_t *)SYS_Feature(SYS_FEATURE_STORE, 1);
	const AwakeFeature_t *aw = (const AwakeFeature_t *)SYS_Feature(SYS_FEATURE_AWAKE, AWAKE_FEATURE_REV);
	const InputFeature_t *in = (const InputFeature_t *)SYS_Feature(SYS_FEATURE_INPUT, INPUT_FEATURE_REV);
	uint32_t size = sizeof *s_m;

	s_in = in && in->size >= sizeof(InputFeature_t) ? in : 0;
	s_tuning = false;
	s_listen = s_dirty = false;
	s_page = P_MAIN;
	s_sel = 0;
	s_why = 0;
	s_entry_n = s_cpu = 0;
	s_ovr = s_left = s_gap = s_busy = s_got = s_rate = s_low = 0;
	s_held = 0;
	s_try = s_note_t = s_page_t = 0;
	s_rest = s_rms = s_lo = s_hi = 0;
	s_sent = false;
	no_picture();
	level_clear();
	palette();
	s_st = st && st->size >= sizeof(StorageFeature_t) ? st : 0;
	if (!s_st || s_st->load(KEEP_KEY, &s_keep, sizeof s_keep) != sizeof s_keep || s_keep.src >= SRC_N || s_keep.flat > 1u || s_keep.large > 1u
	    || s_keep.down > 3u || (s_keep.typed && !typable(s_keep.typed)) || (s_keep.src == SRC_TYPED && !s_keep.typed))
		memset(&s_keep, 0, sizeof s_keep);
	s_hear = h && h->size >= offsetof(HearFeature_t, count) + sizeof h->count ? h : 0;
	if (!s_hear) {
		s_why = "NEEDS BANDIT 1.25";
		return;
	}
	s_m = (Mem_t *)malloc(size);
	s_keeps = s_m != 0;
	if (!s_m) {
		size = offsetof(Mem_t, colours);
		s_m = (Mem_t *)malloc(size);
	}
	if (!s_m) {
		s_why = "NO MEMORY";
		return;
	}
	memset(s_m, 0, size);
	if (aw && aw->hold)
		aw->hold(true);
	decoder((uint8_t)SYSTEM_Raw());      /* an id the phone has not just seen: it would go on with that picture */
	(void)BLE_Start();                   /* before the samples run: it takes a while. Without it the display still works */
	keep();

	RADIO_ProbeBegin();
	s_keep2b = BK4819_ReadRegister(0x2B);
	s_keep48 = BK4819_ReadRegister(0x48);
	s_listen = true;
	tune();
	sound();
	s_t = s_cpu_t = SYSTEM_Raw();
}

static void leave(void)
{
	if (s_dirty)
		save();
	if (s_hear)
		s_hear->stop();                  /* before the ring goes */
	if (s_listen) {
		BK4819_WriteRegister(0x2B, s_keep2b);
		BK4819_WriteRegister(0x48, s_keep48);
		RADIO_ProbeEnd();
	}
	if (s_in && s_tuning)
		s_in->release(TUNE_KEYS);
	s_tuning = s_listen = false;
	s_in = 0;
	free(s_m);                           /* before Bluetooth goes: it may be from Bluetooth's heap */
	s_m = 0;
	BLE_Stop();
	s_hear = 0;
	s_st = 0;
}

/* ------------------------------------------------------------------ keys */
static void change(void)                 /* MENU in the setup */
{
	if (s_sel == R_RUNS) {
		s_page = P_RUNS;
		return;
	}
	if (s_sel == R_STATION) {
		station();
		return;
	}
	if (s_sel == R_FILTERS)
		s_keep.flat = !s_keep.flat;
	else if (s_sel == R_LEVEL)
		s_keep.down = (uint8_t)((s_keep.down + 1u) & 3u);
	else {
		s_keep.large = !s_keep.large;
		keep();                          /* a picture under way ends */
		decoder(s_m->link.id);
		no_picture();
	}
	filters();
	save();
}

static void main_again(void)             /* the picture too, as far as it is kept */
{
	s_page = P_MAIN;
	if (s_pic == PIC_NONE)
		return;
	s_wipe = true;
	s_again = 0;
	if (!s_m->link.ky && s_pic != PIC_COMES)
		no_picture();                    /* in large it goes to the phone and is not kept */
}

static AppsResult_t key(KEY_Code_t k)
{
	int d = KEY_Digit(k);

	s_page_t = 0;                        /* shown at once */
	if (!s_listen)
		return k == KEY_ACT_EXIT ? APPS_EXIT : APPS_STAY;
	if (k == KEY_ACT_EXIT) {
		if (s_entry_n) {
			s_entry_n = 0;               /* the digits go, the app stays */
			main_again();
		} else if (s_page == P_RUNS)
			s_page = P_SETUP;
		else if (s_page == P_SETUP)
			main_again();
		else
			return APPS_EXIT;
		return APPS_STAY;
	}
	if (s_page == P_RUNS) {
		if (k == KEY_STAR)
			s_ovr = s_left = s_gap = s_low = 0;
		return APPS_STAY;
	}
	if (s_page == P_SETUP) {
		if (k == KEY_UP || k == KEY_DOWN)
			s_sel = (uint8_t)((s_sel + (k == KEY_UP ? R_N - 1u : 1u)) % R_N);
		else if (k == KEY_MENU)
			change();
		return APPS_STAY;
	}
	if (d >= 0)
		digit(d);
	else if (s_entry_n)
		return APPS_STAY;
	else if (k == KEY_UP || k == KEY_DOWN)
		step(k == KEY_UP ? OFF_STEP : -OFF_STEP);
	else if (k == KEY_MENU)
		s_page = P_SETUP;
	else if (k == KEY_VM && s_pic != PIC_COMES)
		station();
	else if (k == KEY_STAR)
		no_picture();                    /* one that comes goes on for the phone, and its next rows are shown */
	return APPS_STAY;
}

/* ------------------------------------------------------------------ the pages */
static char *offset(char *o)             /* "+7.5 KHZ" */
{
	int32_t a = s_off < 0 ? -s_off : s_off;

	*o++ = s_off < 0 ? '-' : '+';
	o = PutInt(o, (int)(a / 100));
	*o++ = '.';
	*o++ = (char)('0' + a / 10 % 10);
	return Put(o, " KHZ");
}

static void head(const char *name, const char *b, uint16_t fill, uint16_t fg)
{
	if (!PG_Own(0, 0, LCD_WIDTH, 0, pg_hash(name, 0)))
		UI_TitleBar(name, "");
	if (b)
		badge(UI_BAR_RIGHT_END - 1u - tag_w(b), 1, b, fill, fg);
}

static void page_wait(void)
{
	char b[22];
	static int dbm;
	int now = RADIO_ProbeLevel() / 2 - 160;
	bool tone = SSTV_State(&s_m->rx) == SSTV_S_TONE;
	const char *ph = !BLE_On() ? "NO BLUETOOTH" : BLE_Listening() ? "PHONE OK" : BLE_Linked() ? "PHONE JOINING" : "NO PHONE";

	if (now > dbm + 1 || now < dbm - 1)
		dbm = now;
	head("SSTV", tone ? "TONE" : "WAITING", tone ? K_WARN : grey(3), tone ? K_BG : K_TEXT);
	at(SRC_LONG[s_keep.src], 2, 15, K_SOFT);
	UI_FormatFreq(b, s_freq);
	big(b, 28, K_ACCENT);
	if (s_off) {
		offset(Put(b, "TUNED "));
		at(b, 4, 48, K_WARN);
	}
	at("SIGNAL", 2, 62, K_SOFT);
	Put(PutInt(b, dbm), " DBM");
	right(b, 62, K_TEXT);
	meter(73, dbm);
	badge(4, 88, ph, BLE_Listening() ? K_RX : grey(3), BLE_Listening() ? K_BG : K_TEXT);
	badge(LCD_WIDTH - 4u - tag_w(s_keep.large ? "LARGE" : "SMALL"), 88, s_keep.large ? "LARGE" : "SMALL", grey(3), K_TEXT);
	at(s_hear->source() ? "NO PICTURE YET" : "NO SOUND: BUSY", 2, 102, s_hear->source() ? K_DIM : K_WARN);
	bottom("MENU SET|V/M NEXT");
}

static void page_type(void)
{
	char b[8];
	bool bad = s_entry_n == 6u;

	head("SSTV", "TYPE", K_WARN, K_BG);
	at("YOUR FREQUENCY", 2, 15, K_SOFT);
	for (unsigned i = 0, n = 0; i < 6u; i++) {
		if (i == 3u)
			b[n++] = '.';
		b[n++] = i < s_entry_n ? s_entry[i] : '_';
		b[n] = 0;
	}
	big(b, 32, bad ? K_TX : K_WARN);
	at("130 TO 520 MHZ", 4, 54, bad ? K_TX : K_DIM);
	bottom("0-9 TYPE|EXIT CANCEL");
}

static void page_pic(void)
{
	char b[22], *o;
	unsigned p = s_pairs ? (unsigned)s_pair * 100u / s_pairs : 0, left;
	bool comes = s_pic == PIC_COMES;
	uint16_t c = s_pic == PIC_LOST ? K_WARN : K_RX;

	p = s_pic == PIC_DONE || p > 100u ? 100u : p;
	head("SSTV", comes ? "RX" : s_pic == PIC_DONE ? "DONE" : "CUT OFF", comes ? K_RX : s_pic == PIC_DONE ? K_INFO : K_WARN, K_BG);
	if (!PG_Own(0, TOP, LCD_WIDTH, SSTV_RGB_H, 8))
		s_wipe = true;
	PG_Box(4, 112, 120, 3, grey(4), false);
	if (p)
		PG_Box(4, 112, 120u * p / 100u, 3, c, false);
	if (s_note_t > SYSTEM_Ms()) {
		offset(Put(b, "TUNED "));
		at(b, 2, 118, K_WARN);
	} else if (comes) {
		o = Put(b, s_mode == SSTV_M_PD120 ? "PD120 " : "ROBOT ");
		Put(PutInt(o, (int)p), "%");
		at(b, 2, 118, K_TEXT);
		left = s_pairs > s_pair ? (unsigned)((uint64_t)(s_pairs - s_pair) * s_pair_ms10 / 100000u) : 0;
		o = PutInt(b, (int)(left / 60u));
		*o++ = ':';
		*o++ = (char)('0' + left % 60u / 10u);
		*o++ = (char)('0' + left % 10u);
		Put(o, " LEFT");
		right(b, 118, K_SOFT);
	} else {
		at(s_sent ? "SENT TO PHONE" : BLE_Listening() && s_m->link.ky ? "SENDING" : BLE_Listening() && s_phone ? "SENDING" : "NOT ON PHONE",
		   2, 118, s_sent ? K_RX : K_TEXT);
		right("* CLEAR", 118, K_SOFT);
	}
}

static void page_setup(void)
{
	static const char *const DOWN[4] = { "FULL", "-6 DB", "-12 DB", "-18 DB" };
	bool comes = s_pic == PIC_COMES;

	head("SETUP", comes ? "RX" : 0, K_RX, K_BG);
	item(R_STATION, "STATION", SRC_SHORT[s_keep.src]);
	item(R_FILTERS, "FILTERS", s_keep.flat ? "FLAT" : "NORMAL");
	item(R_PHONE, "PHONE PICTURE", s_keep.large ? "LARGE" : "SMALL");
	item(R_LEVEL, "SOUND LEVEL", DOWN[s_keep.down]);
	item(R_RUNS, "HOW IT RUNS", ">");
	bottom("MENU SET|EXIT BACK");
}

static void stat(unsigned i, const char *l, uint32_t v, const char *unit, bool bad)
{
	char b[22];

	Put(PutInt(b, (int)v), unit);
	at(l, 2, 15u + 12u * i, K_SOFT);
	right(b, 15u + 12u * i, bad ? K_WARN : K_TEXT);
}

static void page_runs(void)
{
	head("HOW IT RUNS", 0, 0, 0);
	stat(0, "SAMPLES", s_rate, " /S", s_rate < 23800u);
	stat(1, "FEWEST", s_low, " /S", s_low < 23800u);
	stat(2, "PROCESSOR", s_cpu, " %", s_cpu > 85u);
	stat(3, "LONGEST GAP", s_gap, " MS", s_gap > 120u);
	stat(4, "SOUND LOST", s_ovr, "", s_ovr != 0);
	stat(5, "ROWS SKIPPED", s_left, "", false);
	stat(6, "PHONE LOST", BLE_Dropped(), "", false);
	stat(7, "SOUND SWING", (uint32_t)(s_hi - s_lo), "", s_hi >= 1020u || (s_hi && s_lo < 4u));
	bottom("* ZERO|EXIT BACK");
}

static void page(void)
{
	PG_Begin();
	if (s_page == P_SETUP)
		page_setup();
	else if (s_page == P_RUNS)
		page_runs();
	else if (s_entry_n)
		page_type();
	else if (s_pic != PIC_NONE)
		page_pic();
	else
		page_wait();
	PG_End();
}

static void put_row(unsigned y)
{
	ST7735S_SetWindow(0, (uint8_t)y, SSTV_RGB_W, 1);
	for (unsigned i = 0; i < SSTV_RGB_W; i++)
		ST7735S_PushPixel((uint16_t)(s_m->row[2u * i] | s_m->row[2u * i + 1u] << 8));
	ST7735S_End();
}

static void picture(void)                /* one thing a tick */
{
	if (s_wipe) {
		s_wipe = false;
		ST7735S_FillRect(0, TOP, LCD_WIDTH, SSTV_RGB_H, K_BG);
	} else if (s_row) {
		s_row = false;
		put_row(s_row_y);
	} else if (s_again < s_shown && SSTV_LinkRow(s_again, s_m->row))
		put_row(TOP + s_again++);
	else
		s_again = SSTV_RGB_H;
}

static AppsResult_t tick(bool full)
{
	if (full) {
		ST7735S_FillRect(0, 0, LCD_WIDTH, LCD_HEIGHT, K_BG);
		PG_Reset();
		s_page_t = 0;
	}
	if (!s_m || !s_listen) {
		if (full) {
			UI_TitleBar("SSTV", "");
			UI_PrintString(s_why, 2, 20, K_WARN, K_BG, 1);
		}
		return APPS_STAY;
	}
	if (full && s_page == P_MAIN && s_pic != PIC_NONE) {
		s_wipe = true;
		s_again = 0;
	}
	sound();
	drain();
	watch();
	silent();
	phone();
	if (s_dirty)
		save();
	if (s_page != P_MAIN || s_entry_n || s_pic == PIC_NONE)
		s_row = false;                   /* not shown now; main_again() */
	else if (s_page_t)                   /* 0: the page is drawn first, and a row waits for it */
		picture();
	if (!s_page_t || SYSTEM_Ms() - s_page_t >= 250u) {
		s_page_t = SYSTEM_Ms() | 1u;
		page();
	}
	return APPS_STAY;
}

#pragma clang attribute pop

USER_APP_RX("SSTV", enter, key, tick, leave,
            "MENU  SETTINGS\nV/M  NEXT STATION\nUP/DN  TUNE 2.5 KHZ\n0-9  TYPE KHZ\n*  CLEAR PICTURE\nEXIT  BACK/LEAVE\nROBOT 36 AND PD120\nRECEIVES ONLY");
