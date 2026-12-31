/* RAILROAD: the analog VHF channels of the Association of American Railroads (AAR), receive only.
 * From UV-5R-Mini-Apps by MegaTheLEGEND and contributors (https://github.com/MegaTheLEGEND/UV-5R-Mini-Apps), where @TrimbleSoftware
 * made it after WEATHER. 1.2: the screen in Bandit's look; the channels, the scan and the squelch are as they were in 1.1.
 *
 * Channels, by the numbers railroads use, always three digits:
 *   001-006  159.570 to 160.200 MHz, no even steps (Canada, and some railroad trucking in the US)
 *   007-097  160.215 to 161.565 MHz, 15 kHz apart: the road and yard channels
 *   107-196  160.2225 to 161.5575 MHz, 15 kHz apart: the "splinter" channels half way between those, little used
 * 307 and up are the same frequencies with NXDN, a digital mode this app can't play.
 *
 * Opens scanning 001-097: a train talks now and then, so there is no strongest channel to look for, as WEATHER does. The
 * scan is silent, stops where the squelch opens, and goes on SCAN_STAY_MS after the signal went. From a splinter channel
 * * scans 107-196.
 *
 * Squelch, as in WEATHER: the radio's own setting (the selected side's, 0 to 9; 0 is always open, so it can't scan).
 * RADIO_Apply() is run once at 160.8 MHz, FM and narrow, so the system works out its thresholds and the filter; the chip's
 * squelch result (REG_0C bit 1) then decides, and the app only mutes the chip's audio (REG_47).
 *
 * Keys: 0-9 a channel (three digits, or fewer and a moment's wait), UP / DOWN the next one, or which way the scan goes (and
 * on from a signal it holds), * scan, stop, or on from a
 * signal, = held 1 s the monitor (squelch open until it is let go), EXIT back. PTT leaves and transmits on the selected
 * side as ever. */
#include "app/userapp.h"
#include "driver/bk4819.h"
#include "ui/level.h"

#define APP_VERSION "1.3"
#define APP_NEEDS   "SYS_Feature"

#define CH_FIRST  1u
#define CH_MAIN   97u                    /* the last of the main ones */
#define CH_SPLIT  107u                   /* the splinter ones: first, last */
#define CH_LAST   196u
#define FREQ_MID  16080000u              /* where the system works out its squelch thresholds */

static const uint32_t LOW[6] = { 15957000u, 15981000u, 15993000u, 16005000u, 16018500u, 16020000u };   /* 001-006 */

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

static uint8_t  s_ch;
static uint16_t s_level, s_ms;

#define SQ_SETTLE_MS 40u                 /* after tuning: the chip's answer is not believed yet */
#define SQ_WAIT_MS   100u                /* the scan: strong enough, but the squelch is not open yet: up to this long */
#define SQ_HANG_MS   100u                /* closed this long before the audio is muted */
#define EQ_HOLD_MS   1000u               /* = down this long: monitor */
#define SCAN_STAY_MS 3000u               /* after a signal: the answer comes on the same channel */
#define SCAN_MISS_MS 250u                /* the squelch opened for the scan and not again: a click, go on */
#define TYPE_MS      1500u               /* one or two digits typed and no more: that is the channel */

static uint8_t  s_sq;                    /* the radio's squelch level the chip is set to */
static uint16_t s_thr, s_bw, s_af;       /* REG_78 and REG_43 as the system set them, REG_47 with the audio on */
static uint32_t s_tuned, s_heard, s_eq_at;   /* gAppsUptimeMs: when tuned, when a signal was last there, when = went down */
static bool     s_open, s_eq, s_mon;     /* audio on; = is down; held long enough, monitoring */
static bool     s_scan, s_hop, s_got;    /* scanning; between channels, silent; a signal was heard on this one */
static bool     s_down;                  /* the scan goes down */
static uint8_t  s_typed[3], s_typed_n;
static uint32_t s_typed_at;
static bool     s_amp;                   /* the speaker's amplifier is on (RADIO_ProbeListen) */
static uint32_t s_quiet;                 /* since when nothing is heard */
#define AMP_MS 20000u                    /* that long: the amplifier off, it takes power all the time it is on */
static const LightFeature_t *s_light;
static const InputFeature_t *s_in;

static bool valid(unsigned c) { return (c >= CH_FIRST && c <= CH_MAIN) || (c >= CH_SPLIT && c <= CH_LAST); }

static uint32_t freq(unsigned c)
{
	if (c <= 6u)
		return LOW[c - 1u];
	return c <= CH_MAIN ? 16021500u + (c - 7u) * 1500u : 16022250u + (c - CH_SPLIT) * 1500u;
}

/* the next one, round the ends */
static uint8_t step(unsigned c, bool up)
{
	do
		c = up ? (c >= CH_LAST ? CH_FIRST : c + 1u) : (c <= CH_FIRST ? CH_LAST : c - 1u);
	while (!valid(c));
	return (uint8_t)c;
}

/* the channel and its frequency: all that changes from one channel of the scan to the next */
static void draw_ch(void)
{
	char b[22], *o = Put(b, "AAR ");

	for (unsigned i = 0, d = 100; i < 3u; i++, d /= 10u)
		*o++ = !s_typed_n ? (char)('0' + s_ch / d % 10u) : i < s_typed_n ? (char)('0' + s_typed[i]) : '_';
	*o = 0;
	big(1, 28, b, s_typed_n ? K_WARN : K_ACCENT, "");
	UI_FormatFreq(b, freq(s_ch));
	big(2, 49, b, K_TEXT, "");
}

static void draw(bool full)
{
	int level;
	char b[22];
	const char *badge = s_mon ? "MON" : s_open ? "RX" : s_hop ? "SCAN" : s_scan ? "HOLD" : "QUIET";
	bool dim = badge[0] == 'Q';

	if (full) {
		all_again();
		keys("* SCAN|= MONITOR");
	}
	title("RAILROAD", badge, dim ? THEME_Mix(K_BG, K_DIM, 1, 3) : s_open ? K_RX : s_hop ? K_INFO : K_WARN, dim ? K_TEXT : K_BG);
	PutInt(Put(b, "SQ "), s_sq);
	pill(1, false, 4, 102, b, s_sq ? K_INFO : K_WARN, K_BG);
	pill(2, true, LCD_WIDTH - 4u, 102, !s_sq ? "SQ 0: NO SCAN" : !s_scan ? "" : s_down ? "SCAN DOWN" : "SCAN UP",
	     THEME_Mix(K_BG, K_DIM, 1, 3), K_TEXT);
	row(0, INFO_Y, s_ch >= CH_SPLIT ? "BETWEEN CHANNELS" : s_ch <= 6u ? "MOSTLY CANADA" : "ROAD AND YARD", K_SOFT, "", K_SOFT);
	draw_ch();
	level = steady((int)s_level / 2 - 160);
	Put(PutInt(b, level), " DBM");
	row(3, 76, "SIGNAL", K_SOFT, b, K_TEXT);
	level_bar(88, 8, level);
}

/* the whole receiver on this channel with the speaker's amplifier on. It takes the power off the chip's audio output for a moment, and
 * with the amplifier on already that is a pop: so only when that is off */
static void listen(void)
{
	Modulation_t mod = gVfo.mod;

	gVfo.mod = MOD_FM;                   /* a selected side on AM would be heard as AM here */
	RADIO_ProbeListen(freq(s_ch));
	gVfo.mod = mod;
	s_af = BK4819_ReadRegister(0x47);
	s_amp = true;
	BK4819_WriteRegister(0x43, s_bw);    /* ProbeListen's filter is the wide one: too wide for channels 7.5 kHz apart */
	BK4819_WriteRegister(0x78, s_thr);
}

/* the audio and the green LED where s_open says */
static void apply(void)
{
	s_quiet = gAppsUptimeMs;
	if (s_open && !s_amp) {
		listen();
		s_tuned = s_heard = gAppsUptimeMs;   /* the chip begins again: its squelch is asked when it has settled */
	}
	if (s_amp)
		BK4819_WriteRegister(0x47, s_open ? s_af : (uint16_t)(s_af & ~0x0F00u));   /* bits 8-11: the source, 0 = mute */
	if (s_light)
		s_light->led(false, s_open);
}

/* the chip to this channel, its audio output left on (the system's BK4819_RxRetune): nothing is heard of it */
static void move(void)
{
	if (s_amp)
		BK4819_WriteRegister(0x47, (uint16_t)(s_af & ~0x0F00u));
	BK4819_SetFrequency(freq(s_ch));
	BK4819_WriteRegister(0x30, 0x0200);
	BK4819_WriteRegister(0x30, 0xBFF1);
	s_tuned = gAppsUptimeMs;
}

/* on a channel, to hear it */
static void tune(unsigned ch)
{
	s_ch = (uint8_t)ch;
	s_hop = s_got = false;
	move();
	s_heard = s_tuned;
	s_open = !s_sq || s_mon;             /* muted until the chip says there is a signal */
	apply();
	s_level = BK4819_GetRSSI();
}

/* the scan's next channel, without a sound; scan_tick looks at the squelch when it has settled */
static void hop(void)
{
	bool split = s_ch >= CH_SPLIT;
	uint8_t lo = split ? CH_SPLIT : CH_FIRST, hi = split ? CH_LAST : CH_MAIN;

	if (s_down)
		s_ch = s_ch == lo ? hi : (uint8_t)(s_ch - 1u);
	else
		s_ch = s_ch == hi ? lo : (uint8_t)(s_ch + 1u);
	if (s_open) {                        /* * pressed on a signal */
		s_quiet = gAppsUptimeMs;
		if (s_light)
			s_light->led(false, false);
	}
	s_hop = true;
	s_got = s_open = false;
	move();
	SYSTEM_DelayUs(1000);
	s_level = BK4819_GetRSSI();
}

/* The receiver, and the system's thresholds and narrow filter for these channels: gVfo is borrowed for one RADIO_Apply()
 * and put back. That comes before ProbeBegin, which sets the chip to FM again whatever the side is on. With squelch 0 it
 * also leaves the radio "receiving", which would keep the screen lit. */
static void begin(void)
{
	uint32_t f = gVfo.freq;
	uint8_t mod = gVfo.mod;
	bool narrow = gVfo.narrow;

	RADIO_ProbeEnd();
	gVfo.freq = FREQ_MID;
	gVfo.mod = MOD_FM;
	gVfo.narrow = true;
	RADIO_Apply();
	gVfo.freq = f;
	gVfo.mod = mod;
	gVfo.narrow = narrow;
	s_thr = BK4819_ReadRegister(0x78);
	s_bw = BK4819_ReadRegister(0x43);
	s_sq = gVfo.squelch;
	RADIO_ProbeBegin();
	s_amp = false;
	(void)RADIO_ProbeRssi(freq(s_ch), 1000);     /* the front end for the band */
	BK4819_WriteRegister(0x43, s_bw);
	BK4819_WriteRegister(0x78, s_thr);
}

static void squelch_tick(void)
{
	uint32_t now = gAppsUptimeMs;

	if (s_eq) {
		s_eq = (s_in->down() & INPUT_BIT(KEY_EQUALS)) != 0;
		if (s_eq)
			s_mon = now - s_eq_at >= EQ_HOLD_MS;
		else if (s_mon)
			s_mon = s_open = false;      /* the squelch decides again, at once */
	}
	if (!s_sq || s_mon)
		s_open = true;
	else if (now - s_tuned >= SQ_SETTLE_MS) {
		if (BK4819_ReadRegister(0x0C) & 0x0002u) {
			s_open = s_got = true;
			s_heard = now;
		} else if (now - s_heard >= SQ_HANG_MS)
			s_open = false;
	}
}

static void scan_tick(void)
{
	uint32_t now = gAppsUptimeMs;

	if (!s_hop) {                        /* on a signal, or it just went */
		if (now - s_heard >= (s_got ? SCAN_STAY_MS : SCAN_MISS_MS))
			hop();
	} else if (now - s_tuned >= SQ_SETTLE_MS) {
		if (BK4819_ReadRegister(0x0C) & 0x0002u)
			tune(s_ch);
		else if (now - s_tuned >= SQ_WAIT_MS || (BK4819_ReadRegister(0x67) & 0x01FFu) < s_thr >> 8)
			hop();                       /* REG_67 the level, REG_78's high byte the one that opens, both in half dB */
	}
}

/* no more scanning: on this channel, heard */
static void stay(void)
{
	bool was = s_hop;

	s_scan = false;
	if (was)
		tune(s_ch);
}

static void scan(void)
{
	if (!s_sq)                           /* always open: it would stop at the first one */
		return;
	s_scan = true;
	hop();
}

static void typed_end(void)
{
	unsigned c = 0;

	for (unsigned i = 0; i < s_typed_n; i++)
		c = c * 10u + s_typed[i];
	s_typed_n = 0;
	if (valid(c))
		tune(c);
}

static void enter(void)
{
	palette();
	s_light = (const LightFeature_t *)SYS_Feature(SYS_FEATURE_LIGHT, 1);
	s_in = (const InputFeature_t *)SYS_Feature(SYS_FEATURE_INPUT, INPUT_FEATURE_REV);
	s_ms = 0;
	s_eq = s_mon = s_scan = s_down = false;
	s_typed_n = 0;
	s_ch = 7;
	begin();
	tune(7);
	scan();
}

static void leave(void)
{
	RADIO_ProbeListen(0);
	RADIO_ProbeEnd();
}

static AppsResult_t key(KEY_Code_t k)
{
	int d = KEY_Digit(k);

	s_eq = s_mon = false;                /* another key ends the monitor */
	if (d >= 0) {
		stay();
		s_typed[s_typed_n++] = (uint8_t)d;
		s_typed_at = gAppsUptimeMs;
		if (s_typed_n == 3u)
			typed_end();
	} else if (s_typed_n) {              /* any other key: not that channel after all */
		s_typed_n = 0;
	} else if (k == KEY_ACT_EXIT)
		return APPS_EXIT;
	else if (k == KEY_ACT_UP || k == KEY_ACT_DOWN) {
		if (!s_scan)
			tune(step(s_ch, k == KEY_ACT_UP));
		else {
			s_down = k == KEY_ACT_DOWN;
			if (!s_hop)                  /* between channels: the one it is on is looked at first, so none is left out */
				hop();
		}
	} else if (k == KEY_STAR) {
		if (s_scan && s_hop)
			stay();
		else
			scan();                      /* also on from a signal the scan is on */
	} else if (k == KEY_EQUALS && s_in) {   /* squelch_tick sees how long it is held */
		stay();
		s_eq = true;
		s_eq_at = gAppsUptimeMs;
	}
	draw(false);
	return APPS_STAY;
}

static AppsResult_t tick(bool full)
{
	bool was = s_open, mon = s_mon, hopping = s_hop, typing = s_typed_n != 0;
	uint8_t ch = s_ch;
	bool now = (s_ms = (uint16_t)(s_ms + APP_TICK_MS)) >= 250u;

	if (gVfo.squelch != s_sq) {          /* changed while the app is open */
		begin();
		if (!s_sq)
			s_scan = false;
		tune(s_ch);
	}
	if (typing && gAppsUptimeMs - s_typed_at >= TYPE_MS)
		typed_end();
	if (!s_hop) {
		bool o = s_open;

		squelch_tick();
		if (o != s_open)
			apply();
	}
	if (s_scan)
		scan_tick();
	if (s_amp && !s_open && gAppsUptimeMs - s_quiet >= AMP_MS) {
		RADIO_ProbeListen(0);
		s_amp = false;
	}
	if (now) {
		s_ms = 0;
		if (!s_hop)
			s_level = BK4819_GetRSSI();
	}
	if (now || full || was != s_open || mon != s_mon || hopping != s_hop || typing != (s_typed_n != 0))
		draw(full);
	else if (ch != s_ch)                 /* the scan went on: every channel is shown, while the next one settles */
		draw_ch();
	return APPS_STAY;
}

/* _RX: a call on the selected side doesn't come over it. The scan needs that: the system's look at that side once a second
 * (RADIO_ProbePeek) would tune the chip away between two channels. */
USER_APP_RX("RAILROAD", enter, key, tick, leave,
	"0-9  CHANNEL\nUP/DN  NEXT, SCAN WAY\n*  SCAN / GO ON\nHOLD =  MONITOR\nEXIT  LEAVE\nCHANNELS:\n"
	"001-097 AND 107-196. DIGITAL (NXDN) ONES CAN'T BE HEARD.");
