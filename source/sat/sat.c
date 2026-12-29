// SAT: hear FM satellites with the Doppler shift followed through the pass. After the Doppler firmware for the UV-K5. Receive only.
//
// From UV-5R-Mini-Apps by MegaTheLEGEND and contributors (https://github.com/MegaTheLEGEND/UV-5R-Mini-Apps). 1.3: the a screen to
// choose and one for the pass, in Bandit's look, a squelch, and 4 and 6 for the highest angle, as the system keeps # for F. The orbits
// are as they were.
#include "app/userapp.h"
#include "driver/bk4819.h"
#include "ui/level.h"

#define APP_VERSION "1.3"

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

/* a row, drawn when its words changed: what at the left, what at the right */
#define ROWS 8u
static char     s_was[ROWS][2][22];
static uint16_t s_was_c[ROWS][2];

static void row(unsigned n, uint8_t y, const char *l, uint16_t lc, const char *r, uint16_t rc)
{
	const char *p[2] = { l, r };
	uint16_t c[2] = { lc, rc };
	bool same = true;

	for (unsigned k = 0; k < 2u; k++) {
		unsigned i = 0;
		same = same && s_was_c[n][k] == c[k];
		do {
			same = same && s_was[n][k][i] == p[k][i];
			s_was[n][k][i] = p[k][i];
		} while (p[k][i++] && i < 22u);
		s_was_c[n][k] = c[k];
	}
	if (same)
		return;
	clear(0, (uint8_t)(y - 1u), LCD_WIDTH, 10);
	if (l[0])
		text(2, y, l, lc);
	if (r[0])
		right(y, r, rc);
}

static void big(unsigned n, uint8_t y, const char *s, uint16_t c, const char *unit)
{
	bool same = s_was_c[n][0] == c;
	unsigned i = 0;

	do {
		same = same && s_was[n][0][i] == s[i];
		s_was[n][0][i] = s[i];
	} while (s[i++] && i < 22u);
	s_was_c[n][0] = c;
	if (same)
		return;
	clear(0, y, LCD_WIDTH, 17);
	UI_PrintString(s, 4, y, c, K_BG, 2);
	text((uint8_t)(7u + 12u * len_of(s)), (uint8_t)(y + 7u), unit, K_SOFT);
}

static void all_again(void)
{
	clear(0, 0, LCD_WIDTH, LCD_HEIGHT);
	for (unsigned i = 0; i < ROWS; i++)
		s_was[i][0][0] = s_was[i][1][0] = 1;   /* no text starts so */
}

static void title(const char *name, const char *badge, uint16_t fill, uint16_t fg)
{
	UI_TitleBar(name, "");
	tag((uint8_t)(UI_BAR_RIGHT_END - 1u - tag_w(badge)), 1, badge, fill, fg);
}

/* as WX ALERT's: 30 segments from red, weak, to green, strong */
static void level_bar(uint8_t y, uint8_t h, int dbm)
{
	int lit = (dbm + 130) * 30 / 90;

	for (int i = 0; i < 30; i++)
		ST7735S_FillRect((uint8_t)(4 + 4 * i), y, 3, h,
		                 i >= lit ? THEME_Mix(K_BG, K_DIM, 1u, 4u) : LEVEL_Color(3 * i - 127, K_TX, K_WARN, K_RX));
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
/* Quiet, the app still listens (RADIO_ProbeListen: with that off the system takes the receiver to the radio's own frequency, to
 * watch it for calls) and only the chip's sound is off (REG_47 bits 8-11). It opens on a level some dB over the noise here, with the chip's
 * noise reading (REG_65) under the limit the radio's own squelch has (REG_4F: open 50, close 55). 0: always open. */
#define SQ_MOST   5u
#define REG_AF    0x47u
#define AF_BITS   0x0F00u
#define SQ_MS     50u
#define SQ_NOISE_OPEN  50u
#define SQ_NOISE_CLOSE 55u
#define SQ_FLOOR  80                     /* -120 dBm: what the noise is taken for at first */
#define KEEP_KEY  0x31515331u            /* the level kept: "1SQ1" */

static struct {
	uint8_t  level, kept;
	bool     open;
	uint8_t  in, out;
	uint16_t af;                         /* REG_47 with the sound on */
	uint32_t freq, next;
	int      raw, floor;                 /* half dB from -160 dBm; the noise in 16ths of that */
} Q;

static int sq_dbm(void) { return Q.raw / 2 - 160; }

/* the receiver on f, with the sound on or off */
static void sq_listen(uint32_t f)
{
	RADIO_ProbeListen(f);
	Q.af = BK4819_ReadRegister(REG_AF);
	if (!Q.open)
		BK4819_WriteRegister(REG_AF, (uint16_t)(Q.af & ~AF_BITS));
	Q.next = gAppsUptimeMs + SQ_MS;
}

static void sq_open(bool on)
{
	Q.open = on;
	Q.in = Q.out = 0;
	if (Q.af & AF_BITS)
		BK4819_WriteRegister(REG_AF, on ? Q.af : (uint16_t)(Q.af & ~AF_BITS));
	else
		sq_listen(Q.freq);
}

/* to f; afresh: another station, so quiet until it is heard */
static void sq_tune(uint32_t f, bool afresh)
{
	Q.freq = f;
	if (afresh) {
		Q.floor = SQ_FLOOR * 16;
		Q.open = Q.level == 0;
		Q.in = Q.out = 0;
	}
	sq_listen(f);
	if (afresh)
		Q.raw = RADIO_ProbeLevel();
}

/* true: it opened or closed */
static bool sq_tick(void)
{
	int r, over;
	unsigned noise;

	if ((int32_t)(gAppsUptimeMs - Q.next) < 0)
		return false;
	Q.next = gAppsUptimeMs + SQ_MS;
	r = RADIO_ProbeLevel();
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
static void draw_choose(bool all, int secs)
{
	static int was = -1;
	char b[22], r[22];

	if (all || was != s_sat) {
		uint16_t sel = THEME_Mix(THEME_Mix(K_BG, K_ACCENT, 1, 8), K_TEXT, 1, 4);

		for (int i = 0; i < SATS; i++) {
			uint8_t  y = (uint8_t)(15 + 13 * i);
			bool     on = i == s_sat;
			uint16_t bg = on ? sel : K_BG;

			if (!all && !on && i != was)
				continue;
			ST7735S_FillRect(2, y, 124, 12, bg);
			if (on) {
				ST7735S_FillRect(2, y, 1, 1, K_BG);
				ST7735S_FillRect(125, y, 1, 1, K_BG);
				ST7735S_FillRect(2, (uint8_t)(y + 11), 1, 1, K_BG);
				ST7735S_FillRect(125, (uint8_t)(y + 11), 1, 1, K_BG);
			}
			UI_PrintString(SAT[i].name, 6, (uint8_t)(y + 2), K_TEXT, bg, 1);
			APPS_FormatMhz(b, SAT[i].down);
			UI_PrintString(b, (uint8_t)(122 - 6 * (int)len_of(b)), (uint8_t)(y + 2), on ? K_TEXT : K_SOFT, bg, 1);
		}
		was = s_sat;
	}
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

static void draw_sky(bool all, int part, int el)           // part: of 100, how far through
{
	static int was_part, was_el;
	int h = 16 + 14 * s_el / 90, sx = 0, sy = 0;
	char b[22];

	if (!all && was_part == part && was_el == el)
		return;
	was_part = part;
	was_el = el;
	clear(0, SKY_Y - 32, LCD_WIDTH, 32);
	for (int i = 0; i <= 100; i++) {
		int x = SKY_X + SKY_W * i / 100, y = SKY_Y - 3 - (int)((float)h * sinf_(PI * (float)i / 100.0f) * 0.9f);
		if (i % 4 == 0)
			ST7735S_FillRect((uint8_t)x, (uint8_t)y, 2, 2, i <= part ? K_ACCENT : THEME_Mix(K_BG, K_DIM, 1, 2));
		if (i == part)
			sx = x, sy = y;
	}
	ST7735S_FillRect((uint8_t)(sx - 2), (uint8_t)(sy - 1), 6, 4, K_WARN);
	ST7735S_FillRect((uint8_t)(sx - 1), (uint8_t)(sy - 2), 4, 6, K_WARN);
	ST7735S_FillRect(4, SKY_Y, 120, 1, THEME_Mix(K_BG, K_DIM, 1, 2));
	Put(PutInt(b, el), " DEG");
	text((uint8_t)(65 - 3 * (int)len_of(b)), SKY_Y - 9, b, K_TEXT);
}

static void draw_pass(bool all, int left, int secs, int el)
{
	static uint8_t was_sq;
	char b[22], r[22], *o;
	int part = secs > 0 ? 100 - 100 * left / secs : 0;

	clock(Put(r, "LEFT "), left);
	row(0, INFO_Y, SAT[s_sat].name, K_ACCENT, r, K_TEXT);
	APPS_FormatMhz(b, s_heard);
	big(1, 26, b, K_TEXT, "MHZ");
	o = Put(r, s_shift >= 0 ? "+" : "");
	Put(PutInt(o, (int)(s_shift / 100)), " KHZ");
	row(2, 45, "DOPPLER", K_SOFT, r, K_SOFT);
	draw_sky(all, part < 0 ? 0 : part > 100 ? 100 : part, el);
	Put(PutInt(r, sq_dbm()), " DBM");
	if (all || was_sq != Q.level) {
		was_sq = Q.level;
		clear(0, 91, 72, 11);
		sq_name(b);
		(void)tag(4, 92, "*", K_ACCENT, K_BG);
		text((uint8_t)(4u + tag_w("*") + 3u), 93, b, Q.level ? K_TEXT : K_WARN);
	}
	{
		static char was[22];
		unsigned i = 0;
		bool same = !all;
		do {
			same = same && was[i] == r[i];
			was[i] = r[i];
		} while (r[i++]);
		if (!same) {
			clear(72, 92, 56, 9);
			right(93, r, K_TEXT);
		}
	}
	level_bar(105, 6, sq_dbm());
}

static AppsResult_t tick(bool full)
{
	static bool was_open;
	float nr, w, hp;
	int el = 0, left = 0;
	bool turned = sq_tick();

	if (gAppsUptimeMs < s_next && !full && !s_redraw && !turned)
		return APPS_STAY;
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
	if (full || was_open != Q.open) {
		was_open = Q.open;
		if (Q.open)
			title("SAT", "RX", K_RX, K_BG);
		else
			title("SAT", "QUIET", THEME_Mix(K_BG, K_DIM, 1, 3), K_TEXT);
	}
	if (s_run)
		draw_pass(full, left, (int)(2 * hp), el);
	else
		draw_choose(full, (int)(2 * hp));
	return APPS_STAY;
}

USER_APP("SAT", enter, key, tick, leave,
	"UP/DN  SATELLITE\n4 6  ANGLE\nMENU  START/STOP\n*  SQUELCH\nEXIT  STOP/LEAVE\nBEFORE A PASS:\n"
	"A PHONE APP SAYS WHEN IT RISES AND ITS HIGHEST ANGLE.\nSET THE ANGLE, START AS IT RISES.\n"
	"IN A PASS:\n1  5 S EARLIER\n3  5 S LATER");
