// SAT: hear FM satellites with the Doppler shift followed through the pass. After the Doppler firmware for the UV-K5. Receive only.
//
// From UV-5R-Mini-Apps by MegaTheLEGEND and contributors (https://github.com/MegaTheLEGEND/UV-5R-Mini-Apps). 1.3: the a screen to
// choose and one for the pass, in Bandit's look, a squelch, and 4 and 6 for the highest angle, as the system keeps # for F. The orbits
// are as they were.
#include "app/userapp.h"
#include "driver/bk4819.h"
#include "ui/level.h"

#define APP_VERSION "1.4"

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


// Press MENU as the satellite rises: the rest of the pass is worked out from its height and how high it will get. Pass
// times and that elevation come from a phone or a web page: the radio has no clock and no orbits.
static const struct { char name[10]; uint32_t down, up; uint16_t tone, km; } SAT[] = {   // 10 Hz; tone 0.1 Hz
	{ "ISS FM",   43780000u, 14599000u,  670, 420 },
	{ "ISS APRS", 14582500u,         0,    0, 420 },
	{ "SO-50",    43679500u, 14585000u,  670, 690 },
	{ "AO-123",   43540000u, 14585000u,  670, 520 },
	{ "PO-101",   14590000u, 43750000u, 1413, 600 },
};
#define SATS ((int)(sizeof SAT / sizeof SAT[0]))
#define RE 6371.0f               // km
#define PI 3.14159265f

static uint8_t  s_sat, s_el;     // s_el: highest elevation in degrees
static bool     s_run, s_redraw;
static uint32_t s_t0, s_next, s_heard;
static int32_t  s_shift;         // 10 Hz

static float sinf_(float x)
{
	float x2;

	while (x > PI)
		x -= 2 * PI;
	while (x < -PI)
		x += 2 * PI;
	if (x > PI / 2)
		x = PI - x;
	else if (x < -PI / 2)
		x = -PI - x;
	x2 = x * x;
	return x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72))));
}
static float cosf_(float x) { return sinf_(x + PI / 2); }
static float sqrtf_(float v)
{
	float r = v > 1 ? v : 1;

	for (int i = 0; i < 24; i++)
		r = (r + v / r) / 2;
	return r;
}
// the angle whose cosine is c, 0 to pi / 2
static float acosf_(float c)
{
	float lo = 0, hi = PI / 2;

	for (int i = 0; i < 24; i++) {
		float m = (lo + hi) / 2;
		if (cosf_(m) > c)
			lo = m;
		else
			hi = m;
	}
	return (lo + hi) / 2;
}

// the pass: half its length in seconds; the shift of the downlink (10 Hz) and the elevation, t seconds from the middle
static float half_pass(float *near_, float *w)
{
	float r = RE + SAT[s_sat].km, el = s_el * PI / 180;
	float n = acosf_(RE / r * cosf_(el)) - el;         // how far from us its track goes by, at the Earth's centre

	*near_ = cosf_(n < 0 ? 0 : n);
	*w = sqrtf_(398600.0f / r) / r;                    // rad/s
	return acosf_(RE / r / *near_) / *w;
}
static int32_t shift(float t, float nr, float w, int *el)
{
	float r = RE + SAT[s_sat].km, c = nr * cosf_(w * t);
	float d = sqrtf_(RE * RE + r * r - 2 * RE * r * c);
	float v = RE * r * nr * sinf_(w * t) * w / d;      // km/s, away from us
	float s = (r * c - RE) / d;                        // sine of the elevation

	*el = s <= 0 ? 0 : (int)((PI / 2 - acosf_(s)) * 180 / PI + 0.5f);
	return (int32_t)(-v / 299792.458f * (float)SAT[s_sat].down);
}

/* ------------------------------------------------------------------ the squelch: the app's own, as the receiver is held by RADIO_Probe* */
/* Quiet, the chip still receives and only its sound is off (REG_47 bits 8-11); after AMP_MS of that the speaker's amplifier is off too
 * (RADIO_ProbeListen(0)), as on the main screen: it takes power all the time it is on. The app says that the receiver is its own
 * (USER_APP_RX), or the system would then take it to the radio's own frequency. It opens on a level some dB over the noise here,
 * with the chip's noise reading (REG_65) under the limit the radio's own squelch has (REG_4F: open 50, close 55). 0: always open. */
#define SQ_MOST   5u
#define REG_AF    0x47u
#define AF_BITS   0x0F00u
#define SQ_MS     50u
#define JUMP_MS   400u
#define AMP_MS    20000u                 /* not sooner: the sound is there at once while people talk by turns */
#define SQ_UHF    20000000u              /* another front end from here on */
#define SQ_NOISE_OPEN  50u
#define SQ_NOISE_CLOSE 55u
#define SQ_FLOOR  80                     /* -120 dBm: what the noise is taken for at first */
#define KEEP_KEY  0x31515331u            /* the level kept: "1SQ1" */

static struct {
	uint8_t  level, kept;
	bool     open, on, uhf, amp;         /* heard; the receiver is set up; its front end; the amplifier is on */
	uint8_t  in, out;
	uint16_t af;                         /* REG_47 with the sound on */
	uint32_t freq, next, quiet;          /* quiet: since when */
	uint32_t jump;                       /* not 0: to the other front end then */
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
	bool uhf = f >= SQ_UHF;

	if (!Q.on || (Q.open && !Q.amp))
		sq_whole(f);
	else if (uhf != Q.uhf) {             /* another front end is a whole set-up too: the amplifier off meanwhile, and that waits for the */
		Q.jump = gAppsUptimeMs + JUMP_MS;    /* key's beep, which has it on */
		if (Q.amp)
			BK4819_WriteRegister(REG_AF, (uint16_t)(Q.af & ~AF_BITS));
		return;
	} else {
		BK4819_SetFrequency(f);
		BK4819_WriteRegister(0x30, 0x0200);
		BK4819_WriteRegister(0x30, 0xBFF1);
	}
	Q.on = true;
	Q.uhf = uhf;
	Q.jump = 0;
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
	if (Q.jump) {
		if ((int32_t)(gAppsUptimeMs - Q.jump) < 0)
			return false;
		(void)RADIO_ProbeRssi(Q.freq, 1000);
		Q.amp = false;
		Q.jump = 0;
		Q.uhf = Q.freq >= SQ_UHF;
		if (Q.open)
			sq_whole(Q.freq);
		sq_sound();
		return false;
	}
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

static void listen(uint32_t f, bool afresh)
{
	f = (f + 50u) / 100u * 100u;                       // 1 kHz is near enough for FM
	if (f != s_heard || afresh) {
		s_heard = f;
		sq_tune(f, afresh);
	}
}

static bool s_afresh, s_newpage;

static void enter(void)
{
	palette();
	sq_begin(1);                                       // satellites are weak
	s_el = 45;
	s_run = false;
	s_heard = 0;
	s_redraw = s_afresh = s_newpage = true;
}

static void leave(void) { sq_end(); }

static AppsResult_t key(KEY_Code_t k)
{
	if (k == KEY_ACT_EXIT) {
		if (!s_run)
			return APPS_EXIT;
		s_run = false;
		s_newpage = s_afresh = true;
	} else if (k == KEY_ACT_MENU) {
		s_run = !s_run;
		s_newpage = true;
		s_afresh = !s_run;
		s_t0 = gAppsUptimeMs;
	} else if (k == KEY_ACT_UP || k == KEY_ACT_DOWN) {
		if (!s_run) {                              // a list: UP is the one above
			s_sat = (uint8_t)((s_sat + (k == KEY_ACT_UP ? SATS - 1 : 1)) % SATS);
			s_afresh = true;
		}
	} else if (k == KEY_STAR)
		sq_next();
	else if (k == KEY_6 && !s_run && s_el < 90)
		s_el += 5;
	else if (k == KEY_4 && !s_run && s_el > 10)
		s_el -= 5;
	else if (k == KEY_3)                               // it rose later, it rose earlier
		s_t0 += 5000;
	else if (k == KEY_1)
		s_t0 -= 5000;
	s_next = 0;
	s_redraw = true;
	return APPS_STAY;
}

static char *clock(char *o, int s)
{
	o = PutInt(o, s / 60);
	o = Put(o, ":");
	if (s % 60 < 10)
		o = Put(o, "0");
	return PutInt(o, s % 60);
}

// ------------------------------------------------------------------ before the pass: which satellite, how high it gets
static void line(uint8_t y, bool on, const char *l, const char *r)
{
	uint16_t bg = on ? THEME_Mix(THEME_Mix(K_BG, K_ACCENT, 1, 8), K_TEXT, 1, 4) : K_BG;
	uint8_t  a = (uint8_t)(6u + 6u * len_of(l)), b = (uint8_t)(122u - 6u * len_of(r));

	UI_PrintString(l, 6, (uint8_t)(y + 2), K_TEXT, bg, 1);
	UI_PrintString(r, b, (uint8_t)(y + 2), on ? K_TEXT : K_SOFT, bg, 1);
	ST7735S_FillRect(3, y, 122, 1, bg);            // the rest of it round the letters, the corners left out
	ST7735S_FillRect(2, (uint8_t)(y + 1), 124, 1, bg);
	ST7735S_FillRect(2, (uint8_t)(y + 2), 4, 8, bg);
	ST7735S_FillRect(a, (uint8_t)(y + 2), (uint8_t)(b - a), 8, bg);
	ST7735S_FillRect(122, (uint8_t)(y + 2), 4, 8, bg);
	ST7735S_FillRect(2, (uint8_t)(y + 10), 124, 1, bg);
	ST7735S_FillRect(3, (uint8_t)(y + 11), 122, 1, bg);
}

static void draw_choose(bool all, int secs)
{
	static int was = -1;
	char b[22], r[22];

	for (int i = 0; i < SATS; i++)
		if (all || (was != s_sat && (i == s_sat || i == was))) {
			APPS_FormatMhz(b, SAT[i].down);
			line((uint8_t)(15 + 13 * i), i == s_sat, SAT[i].name, b);
		}
	was = s_sat;
	Put(PutInt(r, s_el), " DEG");
	row(0, 82, "HIGHEST ANGLE", K_SOFT, r, K_TEXT);
	clock(r, secs);
	row(1, 93, "PASS LASTS", K_SOFT, r, K_TEXT);
	row(2, 104, "START WHEN IT RISES", K_SOFT, "", K_SOFT);
}

// ------------------------------------------------------------------ the pass: its way over the sky, from rise to set
#define SKY_X 14
#define SKY_W 100
#define SKY_Y 87                                           // the horizon

static uint8_t s_way[26];                                  // its height at every fourth of the 100 steps, from the top of the screen

static int way_y(int i) { return SKY_Y - 3 - (int)((float)(16 + 14 * s_el / 90) * sinf_(PI * (float)i / 100.0f) * 0.9f); }
static int way_x(int i) { return SKY_X + SKY_W * i / 100; }
static uint16_t way_c(int i, int part) { return i <= part ? K_ACCENT : THEME_Mix(K_BG, K_DIM, 1, 2); }
static void way_dot(int i, int part) { ST7735S_FillRect((uint8_t)way_x(4 * i), s_way[i], 2, 2, way_c(4 * i, part)); }

// the satellite: 6 x 6 without its corners, from x - 2, y - 2, and not over the horizon
static bool in_sat(int x, int y, int sx, int sy)
{
	int dx = x - sx + 2, dy = y - sy + 2;

	return y < SKY_Y && dx >= 0 && dx < 6 && dy >= 0 && dy < 6 && !((dx == 0 || dx == 5) && (dy == 0 || dy == 5));
}

static void draw_sky(bool all, int part, int el)           // part: of 100, how far through
{
	static int was_part, was_el;
	int sx = way_x(part), sy = way_y(part), ox = way_x(was_part), oy = way_y(was_part);
	char b[22];

	if (all)
		for (int i = 0; i <= 25; i++)
			s_way[i] = (uint8_t)way_y(4 * i);
	if (all || was_part != part) {
		for (int i = 0; i <= 25; i++)
			if (all || (4 * i <= part) != (4 * i <= was_part))
				way_dot(i, part);
		ST7735S_FillRect((uint8_t)(sx - 2), (uint8_t)(sy - 1), 6, 4, K_WARN);
		ST7735S_FillRect((uint8_t)(sx - 1), (uint8_t)(sy - 2), 4, (uint8_t)(sy + 4 > SKY_Y ? SKY_Y - sy + 2 : 6), K_WARN);
		for (int k = 0; k < 36 && !all; k++) {     // where it was and is not: the way again, or nothing
			int x = ox - 2 + k % 6, y = oy - 2 + k / 6;
			uint16_t c = K_BG;
			if (!in_sat(x, y, ox, oy) || in_sat(x, y, sx, sy))
				continue;
			for (int i = 0; i <= 25; i++)
				if ((unsigned)(x - way_x(4 * i)) < 2u && (unsigned)(y - s_way[i]) < 2u)
					c = way_c(4 * i, part);
			ST7735S_FillRect((uint8_t)x, (uint8_t)y, 1, 1, c);
		}
		was_part = part;
	}
	if (all)
		ST7735S_FillRect(4, SKY_Y, 120, 1, THEME_Mix(K_BG, K_DIM, 1, 2));
	if (all || was_el != el) {
		int was = was_el < 10 ? 5 : 6, n;
		Put(PutInt(b, el), " DEG");
		n = (int)len_of(b);
		if (!all && n != was)
			clear((uint8_t)(65 - 3 * was), SKY_Y - 9, (uint8_t)(6 * was), 8);
		text((uint8_t)(65 - 3 * n), SKY_Y - 9, b, K_TEXT);
		was_el = el;
	}
}

static void draw_pass(bool all, int left, int secs, int el)
{
	char b[22], r[22], *o;
	int part = secs > 0 ? 100 - 100 * left / secs : 0, level = steady(sq_dbm());
	unsigned had;

	clock(Put(r, "LEFT "), left);
	row(0, INFO_Y, SAT[s_sat].name, K_ACCENT, r, K_TEXT);
	APPS_FormatMhz(b, s_heard);
	big(1, 26, b, K_TEXT, "MHZ");
	o = Put(r, s_shift >= 0 ? "+" : "");
	Put(PutInt(o, (int)(s_shift / 100)), " KHZ");
	row(2, 45, "DOPPLER", K_SOFT, r, K_SOFT);
	draw_sky(all, part < 0 ? 0 : part > 100 ? 100 : part, el);
	Put(PutInt(r, level), " DBM");
	row(6, 93, "", K_SOFT, r, K_TEXT);
	if (all)                                       // after the row, which clears its left end
		(void)tag(4, 92, "*", K_ACCENT, K_BG);
	sq_name(b);
	Put(b + len_of(b), Q.level ? "  " : "");       // as long as SQ OFF
	if (changed(5, 0, b, Q.level ? K_TEXT : K_WARN, &had))
		text((uint8_t)(4u + tag_w("*") + 3u), 93, b, Q.level ? K_TEXT : K_WARN);
	level_bar(105, 6, level);
}

static AppsResult_t tick(bool full)
{
	float nr, w, hp;
	int el = 0, left = 0;
	bool turned = sq_tick();

	if (!full && !s_redraw && !turned && (!s_run || gAppsUptimeMs < s_next))
		return APPS_STAY;                          // before a pass nothing moves by itself
	s_next = gAppsUptimeMs + 500;
	s_redraw = false;
	hp = half_pass(&nr, &w);
	s_shift = 0;
	if (s_run) {
		float t = (float)(int32_t)(gAppsUptimeMs - s_t0) / 1000.0f;
		if (t < 0)
			t = 0;
		left = (int)(2 * hp - t);
		if (left <= 0) {
			s_run = false;
			s_newpage = s_afresh = true;
			RADIO_Beep(800, 200);
		} else
			s_shift = shift(t - hp, nr, w, &el);
	}
	if (!s_run)
		s_shift = shift(-hp, nr, w, &el);          // where it will come up
	listen((uint32_t)((int32_t)SAT[s_sat].down + s_shift), s_afresh);
	s_afresh = false;
	full = full || s_newpage;
	s_newpage = false;
	if (full) {
		all_again();
		keys(s_run ? "1/3 TIME|MENU STOP" : "4/6 ANGLE|MENU START");
	}
	if (Q.open)
		title("SAT", "RX", K_RX, K_BG);
	else
		title("SAT", "QUIET", THEME_Mix(K_BG, K_DIM, 1, 3), K_TEXT);
	if (s_run)
		draw_pass(full, left, (int)(2 * hp), el);
	else
		draw_choose(full, (int)(2 * hp));
	return APPS_STAY;
}

USER_APP_RX("SAT", enter, key, tick, leave,
	"UP/DN  SATELLITE\n4 6  ANGLE\nMENU  START/STOP\n*  SQUELCH\nEXIT  STOP/LEAVE\nBEFORE A PASS:\n"
	"A PHONE APP SAYS WHEN IT RISES AND ITS HIGHEST ANGLE.\nSET THE ANGLE, START AS IT RISES.\n"
	"IN A PASS:\n1  5 S EARLIER\n3  5 S LATER");
