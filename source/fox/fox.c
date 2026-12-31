/* FOX HUNT: finding a transmitter on foot, on the selected side's frequency. Receive only: PTT closes it, as any app.
 *
 *   the level    large, in dBm, with the attenuator added back; the bar is what the chip reads now, so its room at the right
 *                says when to add attenuation
 *   the tone     higher and faster the stronger the signal, silent without one: no need to look at the screen
 *   ATT          the chip's gain held low in six steps (REG_7E, REG_13), as its own gain control hides the difference close by
 *   MARK         the level here is kept, and the level is then shown against it: STRONGER or WEAKER than at the last stop
 *   a fox that sends now and then: the last level stays, with how long it is quiet and when it is due
 *
 * The attenuation of each step is worked out from the chip's gain table (the OFF_ tables below). It is the datasheet's and UV-K5
 * firmware's, not measured on this radio: levels with ATT on are marked EST. Both registers are read when the app opens
 * and put back when it is left. The system writes them only for AM FIX (Bandit 1.26, an NRF radio on AM): it then holds the gain
 * itself and has it in the level already, so there is no attenuator here. */
#include "app/userapp.h"
#include "driver/bk4819.h"
#include "ui/level.h"

#define APP_VERSION "1.3"

#define REG_GAIN   0x13u
#define REG_AGC    0x7Eu
#define AGC_HOLD   0xB000u               /* bit 15: the gain is held; bits 12-14 = 3: at REG_13's */
#define AGC_MASK   0xF000u
#define AGC_HELD   0x8000u               /* as read: AM FIX has the gain */

#define SAMPLE_MS  50u
#define SHOW_MS    250u
#define SETTLE_MS  60u                   /* after a gain step the level is not read */
#define ON_N       2u                    /* readings over the gate: a signal */
#define OFF_N      8u                    /* and under it: gone */
#define GATE       96                    /* raw: -112 dBm */
#define GATE_OVER  12                    /* key 1: this much (6 dB) over the noise here */
#define GAP_MS     3000u                 /* quiet this long: the next signal is a new transmission */
#define SAY_MS     2500u
#define FULL_RAW   220                   /* -50 dBm at the chip: time for more attenuation */
#define HIST_N     62u

/* ------------------------------------------------------------------ the look: the system's (as LOGBOOK, RANGE) */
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
#define BIG_Y    28u
#define BAR_Y    50u
#define HIST_Y   62u
#define HIST_H   26u
#define ATT_Y    92u
#define SAY_Y    105u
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

/* ------------------------------------------------------------------ the attenuator */
/* REG_13: bits 8-9 LNA short, 5-7 LNA, 3-4 mixer, 0-2 PGA. What each setting takes off, dB */
static const uint8_t OFF_SHORT[4] = { 28, 24, 19, 0 }, OFF_LNA[8] = { 24, 19, 14, 9, 6, 4, 2, 0 },
                     OFF_MIX[4] = { 8, 6, 3, 0 }, OFF_PGA[8] = { 33, 27, 21, 15, 9, 6, 3, 0 };
#define G(s, l, m, p) (uint16_t)((s) << 8 | (l) << 5 | (m) << 3 | (p))
/* the front of the chip first: that is what a strong signal overloads */
static const uint16_t STEP[] = { 0, G(3, 3, 3, 4), G(3, 1, 3, 4), G(3, 0, 1, 4), G(3, 0, 0, 2), G(3, 0, 0, 0), G(0, 0, 0, 0) };
#define STEPS (sizeof STEP / sizeof STEP[0])

static uint16_t s_gain0, s_agc0;         /* the registers as they were */
static uint8_t  s_step;
static bool     s_can;                   /* the gain was read, and is ours to set: it can be put back */
static bool     s_fix;                   /* AM FIX sets it */
static uint16_t s_settle;

static int off_db(uint16_t g) { return OFF_SHORT[g >> 8 & 3u] + OFF_LNA[g >> 5 & 7u] + OFF_MIX[g >> 3 & 3u] + OFF_PGA[g & 7u]; }
static int att_db(void) { return s_step ? off_db(STEP[s_step]) - off_db(s_gain0) : 0; }

static void att_set(uint8_t step)
{
	s_step = step;
	if (step) {
		BK4819_WriteRegister(REG_GAIN, (uint16_t)((s_gain0 & 0xFC00u) | STEP[step]));
		BK4819_WriteRegister(REG_AGC, (uint16_t)((s_agc0 & ~AGC_MASK) | AGC_HOLD));
	} else {
		BK4819_WriteRegister(REG_AGC, s_agc0);
		BK4819_WriteRegister(REG_GAIN, s_gain0);
	}
	s_settle = SETTLE_MS;
}

/* ------------------------------------------------------------------ what is heard. Levels: half dB, 0 = -160 dBm */
static struct {
	int      now;                        /* at the chip, two readings' mean */
	int      last;
	int      sum;
	unsigned n;
	int      shown;                      /* at the chip, over SHOW_MS */
	int      level;                      /* the signal's, the attenuator added back; stays when it is gone */
	int      peak, mark;                 /* the same; 0: none */
	uint8_t  marks;
	int      gate;                       /* a level over it is a signal */
	bool     on, any;                    /* a signal now; one was heard */
	uint8_t  over, under;
	uint32_t on_ms, off_ms, every;       /* when it came, when it went, from one start to the next (0: not known) */
	int16_t  hist[HIST_N];               /* 0: no signal */
	uint32_t freq;
} S;
static bool     s_sound = true, s_draw;
static uint16_t s_sample, s_show, s_beep;    /* ms */
static char     s_say[22];
static uint16_t s_say_ms, s_say_color;

static int dbm(int v) { return v / 2 - 160; }

static void say(const char *t, uint16_t c)
{
	unsigned i = 0;

	for (; t[i] && i < 21u; i++)
		s_say[i] = t[i];
	s_say[i] = 0;
	s_say_ms = SAY_MS;
	s_say_color = c;
	s_draw = true;
}

static void fresh(void)                  /* a new hunt */
{
	int gate = S.gate ? S.gate : GATE;

	memset(&S, 0, sizeof S);
	S.gate = gate;
	S.freq = gVfo.freq;
	s_beep = 0;
	s_draw = true;
}

static void sample(void)
{
	int r = RADIO_Rssi();

	S.now = S.last ? (S.last + r) / 2 : r;
	S.last = r;
	S.sum += r;
	S.n++;
	if (S.now >= S.gate) {
		S.under = 0;
		if (S.over < ON_N)
			S.over++;
		if (S.over >= ON_N && !S.on) {
			uint32_t t = gAppsUptimeMs;
			if (S.any && t - S.off_ms >= GAP_MS)
				S.every = t - S.on_ms;
			if (!S.any || t - S.off_ms >= GAP_MS)
				S.on_ms = t;
			S.on = S.any = true;
			S.sum = r;                   /* the noise before it is not its level */
			S.n = 1;
			S.level = r + 2 * att_db();
			s_beep = 0;
			s_draw = true;
		}
	} else if (S.now < S.gate - 4) {
		S.over = 0;
		if (S.on && ++S.under >= OFF_N) {
			S.on = false;
			S.under = 0;
			S.off_ms = gAppsUptimeMs - OFF_N * SAMPLE_MS;
			s_draw = true;
		}
	}
}

static void show(void)                   /* every SHOW_MS */
{
	if (S.n)
		S.shown = S.sum / (int)S.n;
	S.sum = 0;
	S.n = 0;
	if (S.on && !S.under) {              /* not the readings as it goes */
		S.level = S.shown + 2 * att_db();
		if (S.level > S.peak)
			S.peak = S.level;
	}
	for (unsigned i = 1; i < HIST_N; i++)
		S.hist[i - 1u] = S.hist[i];
	S.hist[HIST_N - 1u] = (int16_t)(S.on ? S.level : 0);
	s_draw = true;
}

/* 300 to 2100 Hz over 60 dB from the gate, twice a second to seven times: at the chip, so a step of ATT brings it down again */
static void sound(void)
{
	int d = (S.now - S.gate) / 2;

	s_beep = s_beep > APP_TICK_MS ? (uint16_t)(s_beep - APP_TICK_MS) : 0;
	if (!s_sound || !S.on || S.under || s_settle || s_beep)
		return;
	d = d < 0 ? 0 : d > 60 ? 60 : d;
	RADIO_Beep((uint16_t)(300 + 30 * d), 60);
	s_beep = (uint16_t)(500 - 6 * d);
}

/* ------------------------------------------------------------------ drawing: only what changed */
#define SLOTS 12u
static char     s_was[SLOTS][22];
static uint16_t s_was_c[SLOTS];

static uint8_t  s_was_x[SLOTS], s_was_e[SLOTS];     /* from where to where */
static bool     s_new;                   /* the screen was cleared */

static bool changed(unsigned slot, const char *s, uint16_t c)
{
	bool same = s_was_c[slot] == c;
	unsigned i = 0;

	do {
		same = same && s_was[slot][i] == s[i];
		s_was[slot][i] = s[i];
	} while (s[i++] && i < 22u);
	s_was_c[slot] = c;
	return !same;
}

/* Letters over the ones before them, and only what is left over of those cleared: cleared first, they would blink */
static void put(unsigned slot, uint8_t x, uint8_t y, const char *s, uint16_t c)
{
	uint8_t ox = s_was_x[slot], oe = s_was_e[slot], n = (uint8_t)len_of(s), e = (uint8_t)(x + 6u * n);

	if (!changed(slot, s, c) && ox == x)
		return;
	if (n)
		text(x, y, s, c);
	if (oe > ox) {
		if (ox < x)
			clear(ox, y, (uint8_t)((oe < x ? oe : x) - ox), 8);
		if (oe > e)
			clear(ox > e ? ox : e, y, (uint8_t)(oe - (ox > e ? ox : e)), 8);
	}
	s_was_x[slot] = x;
	s_was_e[slot] = e;
}

static void put_right(unsigned slot, uint8_t y, const char *s, uint16_t c) { put(slot, (uint8_t)(LCD_WIDTH - 2u - 6u * len_of(s)), y, s, c); }

/* a badge of its own slot, from x on or up to x */
static void badge(unsigned slot, bool to, uint8_t x, uint8_t y, const char *s, uint16_t fill, uint16_t fg)
{
	uint8_t w = tag_w(s), ox = s_was_x[slot], ow = (uint8_t)(s_was_e[slot] - ox);

	if (!changed(slot, s, fill))
		return;
	x = to ? (uint8_t)(x - w) : x;
	if (ow > w)
		clear(to ? ox : (uint8_t)(x + w), (uint8_t)(y - 1u), (uint8_t)(ow - w), 11);
	tag(x, y, s, fill, fg);
	s_was_x[slot] = x;
	s_was_e[slot] = (uint8_t)(x + w);
}

static char *put_dbm(char *o, int v) { return PutInt(o, dbm(v)); }

static char *put_time(char *o, uint32_t ms)      /* 1:05 */
{
	uint32_t s = ms / 1000u;

	o = PutInt(o, (int)(s / 60u));
	*o++ = ':';
	*o++ = (char)('0' + s % 60u / 10u);
	*o++ = (char)('0' + s % 10u);
	*o = 0;
	return o;
}

static void put_s(char *b, int d)        /* S9 = -93 dBm, 6 dB each */
{
	int s = d >= -93 ? 9 : 9 - (-93 - d + 5) / 6, over = (d + 93) / 10 * 10;

	*b++ = 'S';
	*b++ = (char)('0' + (s < 0 ? 0 : s));
	*b = 0;
	if (d >= -83)
		PutInt(Put(b, "+"), over > 60 ? 60 : over);
}

static void draw_bar(void)
{
	const char *t = S.on ? "RX" : S.any ? "HOLD" : "WAIT";
	uint16_t c = S.on ? K_RX : K_WARN;

	if (s_new)
		UI_TitleBar("FOX HUNT", "");
	badge(0, true, UI_BAR_RIGHT_END - 1u, 1, t, c, K_BG);
}

static void draw_big(void)
{
	char b[22], u[8];
	uint16_t c = !S.any ? K_DIM : S.on ? K_TEXT : K_DIM;
	uint8_t x;

	if (S.any)
		put_dbm(b, S.level);
	else
		Put(b, "--");
	x = (uint8_t)(6u + 12u * len_of(b));
	if (s_step)
		Put(u, "EST");
	else if (S.any)
		put_s(u, dbm(S.level));
	else
		u[0] = 0;
	if (changed(1, b, c)) {
		UI_PrintString(b, 4, BIG_Y, c, K_BG, 2);
		uint8_t end = (uint8_t)(x - 2u);
		if (s_was_e[1] > end)            /* fewer digits */
			clear(end, BIG_Y, (uint8_t)(s_was_e[1] - end), 16);
		s_was_e[1] = end;
		for (unsigned k = 0; k < 2u; k++) {      /* more: over the start of the units, which are not to be cleared there */
			unsigned u = k ? 7u : 2u;
			if (s_was_x[u] < end)
				s_was_x[u] = end;
			if (s_was_e[u] < end)
				s_was_e[u] = end;
		}
	}
	put(7, x, BIG_Y, "DBM", K_SOFT);
	put(2, x, BIG_Y + 9u, u, s_step ? K_WARN : K_SOFT);
	/* against the mark */
	{
		int d = (S.level - S.mark) / 2;
		const char *w = d >= 2 ? "STRONGER" : d <= -2 ? "WEAKER" : "SAME";
		c = d >= 2 ? K_RX : d <= -2 ? K_TX : K_TEXT;
		b[0] = 0;
		if (S.mark && S.any)
			Put(PutInt(Put(b, d > 0 ? "+" : ""), d), " DB");
		put_right(3, BIG_Y, b[0] ? w : "", c);
		put_right(8, BIG_Y + 9u, b, c);
	}
}

static void draw_level(void)             /* as WX ALERT's: 30 segments from red, weak, to green, strong. Those that change */
{
	static int was;
	int lit = S.n || S.shown ? (dbm(S.shown) + 130) * 30 / 90 : 0;

	lit = lit < 0 ? 0 : lit > 30 ? 30 : lit;
	for (int i = 0; i < 30; i++)
		if (s_new || (i < lit) != (i < was))
			ST7735S_FillRect((uint8_t)(4 + 4 * i), BAR_Y, 3, 8,
			                 i >= lit ? THEME_Mix(K_BG, K_DIM, 1u, 4u) : LEVEL_Color(3 * i - 127, K_TX, K_WARN, K_RX));
	was = lit;
}

static void draw_hist(void)
{
	static uint8_t was_h[HIST_N];
	static uint16_t was_c[HIST_N];
	int top = -70;                       /* 60 dB high; up when the signal is */

	for (unsigned i = 0; i < HIST_N; i++)
		if (S.hist[i] && dbm(S.hist[i]) > top)
			top = dbm(S.hist[i]);
	for (unsigned i = 0; i < HIST_N; i++) {
		int d = dbm(S.hist[i]), h = S.hist[i] ? (d - top + 60) * (int)HIST_H / 60 : 0;
		uint8_t x = (uint8_t)(2u + 2u * i);
		uint16_t c;
		h = !S.hist[i] ? 0 : h < 1 ? 1 : h > (int)HIST_H ? (int)HIST_H : h;
		c = h ? LEVEL_Color(d, K_TX, K_WARN, K_RX) : K_BG;
		if (!s_new && was_h[i] == h && was_c[i] == c)
			continue;
		if (!s_new && h < was_h[i])
			clear(x, (uint8_t)(HIST_Y + HIST_H - was_h[i]), 2, (uint8_t)(was_h[i] - h));
		if (h)
			ST7735S_FillRect(x, (uint8_t)(HIST_Y + HIST_H - (unsigned)h), 2, (uint8_t)h, c);
		was_h[i] = (uint8_t)h;
		was_c[i] = c;
	}
	if (s_new)
		ST7735S_FillRect(2, HIST_Y + HIST_H, 124, 1, THEME_Mix(K_BG, K_DIM, 1, 3));
}

static void draw_rows(void)
{
	char b[22], *o;
	uint32_t t = gAppsUptimeMs;
	uint16_t c;

	/* the frequency, and the highest */
	APPS_FormatMhz(b, gVfo.freq);
	o = b + len_of(b);
	*o = 0;
	put(4, 2, INFO_Y, b, K_SOFT);
	b[0] = 0;
	if (S.peak)
		put_dbm(Put(b, "PEAK "), S.peak);
	put_right(9, INFO_Y, b, K_SOFT);
	/* the attenuator, and the fox's times */
	b[0] = 0;
	c = K_SOFT;
	if (S.on && S.every)
		put_time(Put(b, "EVERY "), S.every);
	else if (S.any && !S.on) {
		uint32_t due = S.on_ms + S.every;
		if (S.every && (int32_t)(due - t) > 0)
			put_time(Put(b, "NEXT "), due - t + 999u);
		else
			put_time(Put(b, "QUIET "), t - S.off_ms);
	}
	{
		char a[22];
		bool more = S.on && S.shown >= FULL_RAW && s_can && s_step + 1u < STEPS;
		uint16_t fill = more ? K_WARN : s_step ? K_INFO : THEME_Mix(K_BG, K_DIM, 1, 3);
		if (s_step)
			PutInt(Put(a, "ATT "), att_db());
		else
			Put(a, "ATT OFF");
		badge(5, false, 4, ATT_Y, a, fill, more || s_step ? K_BG : K_TEXT);
		put_right(6, ATT_Y + 1u, b, c);
	}
}

static void draw_say(void)               /* what was just said, or the mark */
{
	char b[22];
	uint16_t c = s_say_color;

	b[0] = 0;
	if (s_say_ms)
		Put(b, s_say);
	else if (S.on && S.shown >= FULL_RAW && s_can && s_step + 1u < STEPS)
		Put(b, "STRONG: UP ADDS ATT"), c = K_WARN;
	else if (S.mark)
		put_dbm(Put(PutInt(Put(b, "MARK "), S.marks), ": "), S.mark), c = K_SOFT;
	put_right(11, SAY_Y, !s_sound && (!b[0] || c == K_SOFT) && !s_say_ms ? "NO TONE" : "", K_WARN);
	put(10, 2, SAY_Y, b, c);
}

static void draw(bool full)
{
	if (full) {
		clear(0, 0, LCD_WIDTH, LCD_HEIGHT);
		for (unsigned i = 0; i < SLOTS; i++) {
			s_was[i][0] = 1;             /* no text starts so: everything is drawn */
			s_was_x[i] = s_was_e[i] = 0;
		}
	}
	s_new = full;
	draw_bar();
	if (!full && !s_draw)
		return;
	s_draw = false;
	draw_big();
	draw_level();
	draw_hist();
	draw_rows();
	draw_say();
	if (full)
		keys("UP/DN ATT|MENU MARK");
	s_new = false;
}

/* ------------------------------------------------------------------ the app */
/* Walking with it, the radio does not go to sleep and its screen stays lit. That takes power: only for AWAKE_MS after the last key or
 * signal. Asleep, the radio still listens, and a signal wakes it */
#define AWAKE_MS 300000u
static const AwakeFeature_t *s_awake;
static bool     s_held;
static uint32_t s_awake_at;

static void awake(void)
{
	s_awake_at = gAppsUptimeMs;
	if (s_awake && !s_held)
		s_awake->hold(true);
	s_held = true;
}

static void awake_tick(void)
{
	if (S.on)
		awake();
	else if (s_held && gAppsUptimeMs - s_awake_at >= AWAKE_MS) {
		s_held = false;
		if (s_awake)
			s_awake->hold(false);
	}
}

static void enter(void)
{
	const AwakeFeature_t *a = (const AwakeFeature_t *)SYS_Feature(SYS_FEATURE_AWAKE, AWAKE_FEATURE_REV);

	palette();
	APP_OwnSide();
	s_gain0 = BK4819_ReadRegister(REG_GAIN);
	s_agc0 = BK4819_ReadRegister(REG_AGC);
	/* no gain at all, or all ones, is a failed read: put back, it would leave the radio deaf */
	s_can = (s_gain0 & 0x3FFu) != 0 && s_gain0 != 0xFFFFu && s_agc0 != 0xFFFFu;
	s_fix = s_can && (s_agc0 & AGC_HELD);
	s_can = s_can && !s_fix;
	s_step = 0;
	s_settle = 0;
	s_say_ms = 0;
	s_sample = s_show = 0;
	S.gate = 0;
	fresh();
	s_awake = a && a->size >= sizeof *a && a->hold ? a : 0;
	s_held = false;
	awake();
}

static void leave(void)
{
	if (s_step)
		att_set(0);
}

static AppsResult_t key(KEY_Code_t k)
{
	char b[22];

	awake();

	switch (k) {
	case KEY_ACT_EXIT:
		return APPS_EXIT;
	case KEY_ACT_UP:
	case KEY_ACT_DOWN:
		if (!s_can) {
			say(s_fix ? "AM FIX SETS THE GAIN" : "NO ATTENUATOR HERE", K_WARN);
			break;
		}
		if (k == KEY_ACT_UP ? s_step + 1u < STEPS : s_step != 0) {
			att_set((uint8_t)(k == KEY_ACT_UP ? s_step + 1u : s_step - 1u));
			S.last = S.sum = 0;
			S.n = 0;
			S.over = S.under = 0;
			s_draw = true;
		} else
			say(s_step ? "ATT: ALL OF IT IS ON" : "ATT IS OFF", K_SOFT);
		break;
	case KEY_ACT_MENU:
		if (!S.any) {
			say("NOTHING HEARD YET", K_WARN);
			break;
		}
		S.mark = S.level;
		S.marks = (uint8_t)(S.marks < 99u ? S.marks + 1u : 99u);
		s_draw = true;
		break;
	case KEY_STAR:
		s_sound = !s_sound;
		say(s_sound ? "TONE ON" : "TONE OFF", K_SOFT);
		break;
	case KEY_1:                          /* the noise here: only what is over it counts */
		if (S.shown + GATE_OVER > 255)
			break;
		S.gate = S.shown + GATE_OVER;
		S.on = false;
		S.over = S.under = 0;
		Put(put_dbm(Put(b, "HEARS OVER "), S.gate), " DBM");
		say(b, K_SOFT);
		break;
	case KEY_0:
		fresh();
		say("NEW HUNT", K_SOFT);
		break;
	default:
		break;
	}
	return APPS_STAY;
}

static AppsResult_t tick(bool full)
{
	if (gVfo.freq != S.freq) {           /* the side was tuned over the cable */
		S.gate = 0;
		fresh();
	}
	if (s_settle)
		s_settle = s_settle > APP_TICK_MS ? (uint16_t)(s_settle - APP_TICK_MS) : 0;
	else if ((s_sample = (uint16_t)(s_sample + APP_TICK_MS)) >= SAMPLE_MS) {
		s_sample = 0;
		sample();
	}
	if ((s_show = (uint16_t)(s_show + APP_TICK_MS)) >= SHOW_MS) {
		s_show = 0;
		show();
	}
	if (s_say_ms) {
		s_say_ms = s_say_ms > APP_TICK_MS ? (uint16_t)(s_say_ms - APP_TICK_MS) : 0;
		s_draw = s_draw || !s_say_ms;
	}
	awake_tick();
	sound();
	draw(full);
	return APPS_STAY;
}

USER_APP_RX("FOX HUNT", enter, key, tick, leave,
	"UP/DN  ATTENUATOR\nMENU  MARK LEVEL\n*  TONE ON/OFF\n1  SET NOISE\n0  NEW HUNT\nEXIT  LEAVE\nHUNTING:\n"
	"THE TONE RISES WITH THE SIGNAL.\nWHEN THE BAR IS FULL, ADD ATTENUATION.");
