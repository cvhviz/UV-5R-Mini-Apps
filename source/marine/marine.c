/* Open-UV5R-Mini: MARINE (ENABLE_APP_MARINE): the VHF marine channels (ITU Radio Regulations, appendix 18), receive
 * only. The receiver is held by RADIO_Probe*, with a squelch of the app's own.
 *
 * Channel n is 156.050 MHz + 50 kHz a channel (1-28) or 156.025 + 50 kHz (60-88): the ship's side. On the two-way
 * (duplex) channels the coast station is 4.6 MHz higher; = changes the side.
 *
 * Keys: two digits a channel, UP / DOWN the next, * channel 16, = ship or coast, MENU the squelch, EXIT back. PTT leaves and transmits
 * on the selected side as ever.
 *
 * From UV-5R-Mini-Apps by MegaTheLEGEND and contributors (https://github.com/MegaTheLEGEND/UV-5R-Mini-Apps). 1.4: the
 * screen in Bandit's look, and the squelch; the channels are as they were. */
#include "app/userapp.h"
#include "app/app.h"
#include "app/keys.h"
#include "driver/bk4819.h"
#include "driver/st7735s.h"
#include "radio/radio.h"
#include "ui/helper.h"
#include "ui/screen_main.h"
#include "ui/status.h"
#include "ui/theme.h"
#include "ui/level.h"

#define APP_VERSION "1.5"

/* ------------------------------------------------------------------ the look: the system's (as LOGBOOK, RANGE, FOX HUNT) */
static uint16_t C[THEME_COUNT + 1u];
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
#define K_SOFT   C[THEME_COUNT]          /* labels: INFO a quarter of the way to TEXT */
static const ThemeFeature_t *s_tags, *s_keys;

#define INFO_Y   15u
#define KEYS_Y   118u

static void palette(void)
{
	const ThemeFeature_t *t = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 1u);
	static const uint16_t DEF[THEME_COUNT] = { THEME_DEFAULT_BG, THEME_DEFAULT_BAR, THEME_DEFAULT_TEXT, THEME_DEFAULT_DIM,
		THEME_DEFAULT_FAINT, THEME_DEFAULT_ACCENT, THEME_DEFAULT_INFO, THEME_DEFAULT_RX, THEME_DEFAULT_TX, THEME_DEFAULT_WARN };

	for (unsigned i = 0; i < THEME_COUNT; i++)
		C[i] = t && t->size >= 8u && t->get ? t->get(i) : DEF[i];
	K_SOFT = THEME_Mix(K_INFO, K_TEXT, 1, 4);
	s_tags = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 4u);
	s_keys = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 5u);
	if (s_tags && (!s_tags->tag || !s_tags->tag_w))
		s_tags = 0;
	if (s_keys && !s_keys->keys)
		s_keys = 0;
}

static unsigned len_of(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static uint8_t tag_w(const char *s) { return s_tags ? s_tags->tag_w(s) : (uint8_t)(6u * len_of(s) + 3u); }

static uint8_t tag(uint8_t x, uint8_t y, const char *s, uint16_t fill, uint16_t fg)
{
	uint8_t w = tag_w(s);

	if (x + w > LCD_WIDTH)
		return x;
	if (s_tags)
		return s_tags->tag(x, y, s, fill, fg, K_BG);
	ST7735S_FillRect(x, y, w, 9, fill);
	UI_PrintString(s, (uint8_t)(x + 2), (uint8_t)(y + 1), fg, fill, 1);
	return (uint8_t)(x + w);
}

static void text(uint8_t x, uint8_t y, const char *s, uint16_t c) { UI_PrintString(s, x, y, c, K_BG, 1); }
static void right(uint8_t y, const char *s, uint16_t c) { text((uint8_t)(LCD_WIDTH - 2u - 6u * len_of(s)), y, s, c); }
static void clear(uint8_t x, uint8_t y, uint8_t w, uint8_t h) { ST7735S_FillRect(x, y, w, h, K_BG); }

static void keys(const char *k)
{
	clear(0, 115, LCD_WIDTH, (uint8_t)(LCD_HEIGHT - 115u));
	if (s_keys)
		s_keys->keys(k);
	else {                               /* the words, '|' as two spaces */
		char b[22];
		unsigned n = 0;
		for (; *k && n < 20u; k++)
			if (*k == '|')
				b[n++] = ' ', b[n++] = ' ';
			else
				b[n++] = *k;
		b[n] = 0;
		UI_PrintPadded(b, 1, KEYS_Y, K_SOFT, K_BG, 21);
	}
}

/* Nothing is cleared and then drawn again: that is seen as a blink. Letters are drawn over the ones before them (their cells
 * have a background), and only what is left over beside them is cleared. */
#define ROWS 8u
static char     s_was[ROWS][2][22];
static uint16_t s_was_c[ROWS][2];
static struct { uint32_t sig; uint8_t x, w; } s_pill[4];
static int8_t   s_lit;
static bool     s_bar;

/* keeps s; true: it is not what was drawn. *n: how many letters that had */
static bool changed(unsigned r, unsigned k, const char *s, uint16_t c, unsigned *n)
{
	bool same = s_was_c[r][k] == c;
	unsigned i = 0;

	*n = len_of(s_was[r][k]);
	do {
		same = same && s_was[r][k][i] == s[i];
		s_was[r][k][i] = s[i];
	} while (s[i++] && i < 22u);
	s_was_c[r][k] = c;
	return !same;
}

/* a row: what at the left, what at the right */
static void row(unsigned n, uint8_t y, const char *l, uint16_t lc, const char *r, uint16_t rc)
{
	unsigned had, len = len_of(l);

	if (changed(n, 0, l, lc, &had)) {
		if (had > len)
			clear((uint8_t)(2u + 6u * len), y, (uint8_t)(6u * (had - len)), 8);
		text(2, y, l, lc);
	}
	len = len_of(r);
	if (changed(n, 1, r, rc, &had)) {
		if (had > len)
			clear((uint8_t)(LCD_WIDTH - 2u - 6u * had), y, (uint8_t)(6u * (had - len)), 8);
		right(y, r, rc);
	}
}

static void big(unsigned n, uint8_t y, const char *s, uint16_t c, const char *unit)
{
	unsigned had, len = len_of(s), end, was;

	if (!changed(n, 0, s, c, &had))
		return;
	UI_PrintString(s, 4, y, c, K_BG, 2);
	if (had == len)
		return;
	end = 4u + 12u * len;                /* the unit moves with it */
	was = 7u + 12u * had + 6u * len_of(unit);
	if (was > end)
		clear((uint8_t)end, y, (uint8_t)((was > LCD_WIDTH ? LCD_WIDTH : was) - end), 16);
	if (unit[0])
		text((uint8_t)(end + 3u), (uint8_t)(y + 7u), unit, K_SOFT);
}

/* badge n, from x on, or up to x at the right; "" for none */
static void pill(unsigned n, bool to, uint8_t x, uint8_t y, const char *s, uint16_t fill, uint16_t fg)
{
	uint32_t sig = 2166136261u ^ fill;
	uint8_t  w = s[0] ? tag_w(s) : 0, was = s_pill[n].w, from = s_pill[n].x;

	for (const char *p = s; *p; p++)
		sig = (sig ^ (uint8_t)*p) * 16777619u;
	if (sig == s_pill[n].sig)
		return;
	x = to ? (uint8_t)(x - w) : x;
	if (was > w)
		clear(to ? from : (uint8_t)(x + w), (uint8_t)(y - 1u), (uint8_t)(was - w), 11);
	if (w)
		tag(x, y, s, fill, fg);
	s_pill[n].sig = sig;
	s_pill[n].x = x;
	s_pill[n].w = w;
}

static void all_again(void)
{
	clear(0, 0, LCD_WIDTH, LCD_HEIGHT);
	for (unsigned i = 0; i < ROWS; i++)
		s_was[i][0][0] = s_was[i][1][0] = 1, s_was[i][0][1] = s_was[i][1][1] = 0;   /* no text starts so */
	memset(s_pill, 0, sizeof s_pill);
	s_lit = -1;
	s_bar = false;
}

static void title(const char *name, const char *badge, uint16_t fill, uint16_t fg)
{
	if (!s_bar)
		UI_TitleBar(name, "");
	s_bar = true;
	pill(0, true, UI_BAR_RIGHT_END - 1u, 1, badge, fill, fg);
}

/* as WX ALERT's: 30 segments from red, weak, to green, strong. Only those that change */
static void level_bar(uint8_t y, uint8_t h, int dbm)
{
	int lit = (dbm + 130) * 30 / 90;

	lit = lit < 0 ? 0 : lit > 30 ? 30 : lit;
	for (int i = 0; i < 30; i++)
		if (s_lit < 0 || (i < lit) != (i < s_lit))
			ST7735S_FillRect((uint8_t)(4 + 4 * i), y, 3, h,
			                 i >= lit ? THEME_Mix(K_BG, K_DIM, 1u, 4u) : LEVEL_Color(3 * i - 127, K_TX, K_WARN, K_RX));
	s_lit = (int8_t)lit;
}

/* the level as it is written: the first digit that dances is not worth a drawing */
static int steady(int dbm)
{
	static int was;

	if (dbm > was + 1 || dbm < was - 1 || s_lit < 0)
		was = dbm;
	return was;
}


static uint8_t  s_ch, s_typed, s_typed_n;
static bool     s_coast;
static uint16_t s_ms;

/* ------------------------------------------------------------------ the squelch: the app's own, as the receiver is held by RADIO_Probe* */
/* Quiet, the chip still receives and only its sound is off (REG_47 bits 8-11); after AMP_MS of that the speaker's amplifier is off too
 * (RADIO_ProbeListen(0)), as on the main screen: it takes power all the time it is on. The app says that the receiver is its own
 * (USER_APP_RX), or the system would then take it to the radio's own frequency. It opens on a level some dB over the noise here,
 * with the chip's noise reading (REG_65) under the limit the radio's own squelch has (REG_4F: open 50, close 55). 0: always open. */
#define SQ_MOST   5u
#define REG_AF    0x47u
#define AF_BITS   0x0F00u
#define SQ_MS     50u
#define AMP_MS    20000u                 /* not sooner: the sound is there at once while people talk by turns */
#define SQ_NOISE_OPEN  50u
#define SQ_NOISE_CLOSE 55u
#define SQ_FLOOR  80                     /* -120 dBm: what the noise is taken for at first */
#define KEEP_KEY  0x31515331u            /* the level kept: "1SQ1" */

static struct {
	uint8_t  level, kept;
	bool     open, on, amp;              /* heard; the receiver is set up; the amplifier is on */
	uint8_t  in, out;
	uint16_t af;                         /* REG_47 with the sound on */
	uint32_t freq, next, quiet;          /* quiet: since when */
	int      raw, floor;                 /* half dB from -160 dBm; the noise in 16ths of that */
} Q;
static const LightFeature_t *s_light;

static int sq_dbm(void) { return Q.raw / 2 - 160; }

/* the receiver on f, with the sound on or off. The whole set-up (RADIO_ProbeListen) takes the power off the chip's audio output for a
 * moment, which the speaker's amplifier makes a pop of: so only when it has to be. From one channel to the next that output stays on, as the
 * system does it (BK4819_RxRetune). */
static void sq_whole(uint32_t f)
{
	uint8_t mod = gVfo.mod;

	gVfo.mod = MOD_FM;                   /* a side on AM would be heard as AM here */
	RADIO_ProbeListen(f);
	gVfo.mod = mod;
	Q.af = BK4819_ReadRegister(REG_AF);
	Q.amp = true;
}

static void sq_sound(void)
{
	if (Q.amp)
		BK4819_WriteRegister(REG_AF, Q.open ? Q.af : (uint16_t)(Q.af & ~AF_BITS));
	if (s_light)
		s_light->led(false, Q.open);     /* the green LED is for what is heard, not lit all the time */
}

static void sq_listen(uint32_t f)
{
	if (!Q.on || (Q.open && !Q.amp))
		sq_whole(f);
	else {
		BK4819_SetFrequency(f);
		BK4819_WriteRegister(0x30, 0x0200);
		BK4819_WriteRegister(0x30, 0xBFF1);
	}
	Q.on = true;
	sq_sound();
	Q.next = gAppsUptimeMs + SQ_MS;
}

static void sq_open(bool on)
{
	Q.open = on;
	Q.in = Q.out = 0;
	Q.quiet = gAppsUptimeMs;
	if (on && !Q.amp)
		sq_whole(Q.freq);
	sq_sound();
}

/* to f; afresh: another station, so quiet until it is heard */
static void sq_tune(uint32_t f, bool afresh)
{
	Q.freq = f;
	if (afresh) {
		if (Q.open && Q.level) {
			Q.open = false;
			sq_sound();
		}
		Q.floor = SQ_FLOOR * 16;
		Q.open = Q.level == 0;
		Q.in = Q.out = 0;
		Q.quiet = gAppsUptimeMs;
	}
	sq_listen(f);
	if (afresh)
		Q.raw = BK4819_GetRSSI();
}

/* true: it opened or closed */
static bool sq_tick(void)
{
	int r, over;
	unsigned noise;

	if ((int32_t)(gAppsUptimeMs - Q.next) < 0)
		return false;
	Q.next = gAppsUptimeMs + SQ_MS;
	r = BK4819_GetRSSI();
	if (Q.amp && !Q.open && gAppsUptimeMs - Q.quiet >= AMP_MS) {
		RADIO_ProbeListen(0);
		Q.amp = false;
	}
	noise = BK4819_ReadRegister(0x65) & 0x7Fu;
	Q.raw = (Q.raw * 3 + r + 2) / 4;
	if (!Q.level) {
		if (Q.open)
			return false;
		sq_open(true);
		return true;
	}
	over = r - Q.floor / 16 - 6 * (int)Q.level;     /* 3 dB a level */
	if (!Q.open) {
		if (noise > SQ_NOISE_CLOSE)          /* noise alone: it is learned */
			Q.floor += (r * 16 - Q.floor) / 16;
		Q.in = over >= 0 && noise < SQ_NOISE_OPEN ? (uint8_t)(Q.in + 1u) : 0;
		if (Q.in < 2u)
			return false;
		sq_open(true);
		return true;
	}
	Q.out = over < -4 || noise > SQ_NOISE_CLOSE ? (uint8_t)(Q.out + 1u) : 0;
	if (Q.out < 5u)
		return false;
	sq_open(false);
	return true;
}

static const StorageFeature_t *sq_store(void)
{
	const StorageFeature_t *st = (const StorageFeature_t *)SYS_Feature(SYS_FEATURE_STORE, 1u);

	return st && st->load && st->save ? st : 0;
}

static void sq_begin(uint8_t level)
{
	const StorageFeature_t *st = sq_store();

	Q.level = level;
	if (st && st->load(KEEP_KEY, &level, 1) == 1u && level <= SQ_MOST)
		Q.level = level;
	Q.kept = Q.level;
	Q.on = Q.amp = Q.open = false;
	s_light = (const LightFeature_t *)SYS_Feature(SYS_FEATURE_LIGHT, 1);
	RADIO_ProbeBegin();
}

static void sq_end(void)
{
	const StorageFeature_t *st = sq_store();

	RADIO_ProbeListen(0);
	RADIO_ProbeEnd();
	if (st && Q.level != Q.kept)
		(void)st->save(KEEP_KEY, &Q.level, 1);
}

static void sq_next(void)
{
	Q.level = (uint8_t)((Q.level + 1u) % (SQ_MOST + 1u));
	if (Q.open != (Q.level == 0))
		sq_open(Q.level == 0);
}

static char *sq_name(char *b)
{
	return Q.level ? PutInt(Put(b, "SQ "), Q.level) : Put(b, "SQ OFF");
}

static bool valid(int c) { return (c >= 1 && c <= 28) || (c >= 60 && c <= 88); }
static bool duplex(int c) { return c <= 5 || c == 7 || (c >= 18 && c <= 66) || c >= 78; }

static uint32_t freq(void)
{
	uint32_t f = s_ch < 60u ? 15605000u + (s_ch - 1u) * 5000u : 15602500u + (s_ch - 60u) * 5000u;

	return s_coast && duplex(s_ch) ? f + 460000u : f;
}

static const char *what(void)
{
	switch (s_ch) {
	case 6:  return "SHIP TO SHIP, SAFETY";
	case 9:  return "CALLING (US)";
	case 13: return "BRIDGE TO BRIDGE";
	case 16: return "DISTRESS AND CALLING";
	case 22: return "COAST GUARD (US)";
	case 70: return "DIGITAL CALLING";
	case 75:
	case 76: return "GUARD FOR 16";
	case 87:
	case 88: return s_coast ? "SHIP AIS DATA" : "";
	default: return duplex(s_ch) ? "SHIP AND COAST" : "ONE FREQUENCY";
	}
}

static void draw(bool full)
{
	uint16_t grey = THEME_Mix(K_BG, K_DIM, 1, 3);
	char b[24], u[24];
	bool two = duplex(s_ch);
	int dbm;

	if (full) {
		all_again();
		keys("* 16|= SIDE|MENU SQ");
	}
	dbm = steady(sq_dbm());
	title("MARINE", Q.open ? "RX" : "QUIET", Q.open ? K_RX : grey, Q.open ? K_BG : K_TEXT);
	row(0, INFO_Y, what(), s_ch == 16 ? K_WARN : K_SOFT, "", K_SOFT);
	b[0] = 'C';
	b[1] = 'H';
	b[2] = ' ';
	b[3] = s_typed_n ? (char)('0' + s_typed) : (char)('0' + s_ch / 10u);
	b[4] = s_typed_n ? '_' : (char)('0' + s_ch % 10u);
	b[5] = 0;
	big(1, 29, b, s_typed_n ? K_WARN : K_ACCENT, "");
	pill(1, true, LCD_WIDTH - 2u, 33, !two ? "SIMPLEX" : s_coast ? "COAST" : "SHIP",
	     !two ? grey : s_coast ? K_ACCENT : K_INFO, two ? K_BG : K_TEXT);
	APPS_FormatMhz(b, freq());
	big(2, 51, b, K_TEXT, "MHZ");
	Put(PutInt(b, dbm), " DBM");
	row(3, 78, "SIGNAL", K_SOFT, b, K_TEXT);
	sq_name(u);
	pill(2, false, 4, 102, u, Q.level ? K_INFO : K_WARN, K_BG);
	level_bar(89, 8, dbm);
}

static void tune(void)
{
	s_typed_n = 0;
	sq_tune(freq(), true);
}

static void enter(void)
{
	palette();
	sq_begin(2);
	s_ch = 16;
	tune();
}

static void leave(void) { sq_end(); }

static AppsResult_t key(KEY_Code_t k)
{
	int d = KEY_Digit(k);

	if (d >= 0) {
		if (!s_typed_n) {
			s_typed = (uint8_t)d;
			s_typed_n = 1;
		} else {
			d += s_typed * 10;
			if (valid(d))
				s_ch = (uint8_t)d;
			tune();
		}
	} else if (k == KEY_ACT_EXIT) {
		if (!s_typed_n)
			return APPS_EXIT;
		s_typed_n = 0;
	} else if (k == KEY_ACT_UP || k == KEY_ACT_DOWN) {
		do
			s_ch = (uint8_t)((s_ch + (k == KEY_ACT_UP ? 1u : 88u)) % 89u);
		while (!valid(s_ch));
		tune();
	} else if (k == KEY_STAR) {
		s_ch = 16;
		tune();
	} else if (k == KEY_ACT_MENU) {
		sq_next();
	} else if (k == KEY_EQUALS) {
		s_coast = !s_coast;
		tune();
	}
	draw(false);
	return APPS_STAY;
}

static AppsResult_t tick(bool full)
{
	bool now = (s_ms = (uint16_t)(s_ms + APP_TICK_MS)) >= 250u;

	if (now)
		s_ms = 0;
	if (sq_tick() || now || full)
		draw(full);
	return APPS_STAY;
}

USER_APP_RX("MARINE", enter, key, tick, leave,
	"0-9  CHANNEL\nUP/DN  NEXT\n*  CHANNEL 16\n=  SHIP/COAST\nMENU  SQUELCH\nEXIT  LEAVE\nTWO SIDES:\n"
	"ON TWO-WAY CHANNELS THE COAST SENDS 4.6 MHZ HIGHER.");
