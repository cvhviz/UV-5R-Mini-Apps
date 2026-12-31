/* AIRBAND: listening to aircraft, 108 to 137 MHz, AM. Receive only: PTT leaves the app, and airband is never sent on.
 *
 *   lists        COMMON (US or UK) and up to four airports of your own, each with TOWER, GROUND, APPROACH, DEPARTURE, ATIS, CTAF
 *   0-9          a channel by its name. 118.005, 118.010 and 118.015 are the 8.33 kHz channels' names (ICAO): their carriers are
 *                118.0000, 118.00833 and 118.01667. 118.000 is the 25 kHz channel. Two decimals do: 118.02 is 118.025
 *   *            scans the list. It stops on a signal and goes on SCAN_STAY_MS after it went
 *   watch        while the channel is quiet, 121.5 is looked at every WATCH_MS; a signal there takes over until it is gone
 *
 * The receiver is held by RADIO_Probe*, with MARINE's squelch. While it is muted the chip is moved from channel to channel with
 * its audio output left on (quiet_tune): off and on again would be a pop in the speaker each time. Quiet for AMP_MS, the speaker's
 * amplifier is off too, until something is heard.
 *
 * The common channels: US, FAA AIM tables 4-1-2 and 4-1-3. UK, the AIP of 24 December 2026 (VOLMET GEN 3.5, SAFETYCOM GEN 3.4, gliding
 * and parachuting ENR 5.5); microlights, the CAA station list. All read 2026-12-30. Lists change: not for flying. */
#include "app/userapp.h"
#include "driver/bk4819.h"
#include "ui/level.h"

#define APP_VERSION "1.1"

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

/* ------------------------------------------------------------------ channels: by name, in 10 Hz: 118.005 is 11800500 */
#define NAME_LO   10800000u
#define NAME_HI   13699500u
#define GUARD     12150000u
#define BAND_EDGE 13600000u              /* the system has another front end from here on */

static bool name_ok(uint32_t n) { return n >= NAME_LO && n <= NAME_HI && n % 2500u % 500u == 0 && n % 2500u != 2000u; }

static uint32_t carrier(uint32_t n)
{
	uint32_t o = n % 2500u;

	return n - o + (o == 1000u ? 833u : o == 1500u ? 1667u : 0);
}

typedef struct { uint32_t name; const char *what; } Common_t;
static const Common_t US[] = {
	{ GUARD, "EMERGENCY" }, { 12275000u, "PLANE TO PLANE" }, { 12302500u, "HELICOPTERS" }, { 12290000u, "MULTICOM" },
	{ 12270000u, "SMALL AIRPORTS" }, { 12272500u, "SMALL AIRPORTS" }, { 12280000u, "SMALL AIRPORTS" }, { 12297500u, "SMALL AIRPORTS" },
	{ 12300000u, "SMALL AIRPORTS" }, { 12305000u, "SMALL AIRPORTS" }, { 12307500u, "SMALL AIRPORTS" },
	{ 12330000u, "TRAINING, GLIDERS" }, { 12350000u, "TRAINING, GLIDERS" },
};
static const Common_t UK[] = {
	{ GUARD, "EMERGENCY" }, { 13548000u, "SAFETYCOM" }, { 12983000u, "MICROLIGHTS" }, { 12998000u, "GLIDING FIELDS" },
	{ 12990500u, "PARACHUTES, GLIDERS" }, { 13537500u, "VOLMET MAIN" }, { 12860000u, "VOLMET SOUTH" }, { 12660000u, "VOLMET NORTH" },
	{ 12572500u, "VOLMET SCOTTISH" },
};
#define COUNT(a) (sizeof (a) / sizeof (a)[0])

#define PORTS 4u
#define SLOTS 6u
#define NAME_LEN 8u
static const char *const SLOT[SLOTS] = { "TOWER", "GROUND", "APPROACH", "DEPARTURE", "ATIS WEATHER", "CTAF" };

/* what is kept */
#define KEEP_KEY 0x31524941u             /* "AIR1" */
static struct {
	uint8_t  form, squelch, watch, uk;
	struct { char name[NAME_LEN + 1u]; uint8_t rest[3]; uint32_t ch[SLOTS]; } port[PORTS];
} P;
static bool s_dirty;

static const StorageFeature_t *store(void)
{
	const StorageFeature_t *st = (const StorageFeature_t *)SYS_Feature(SYS_FEATURE_STORE, 1u);

	return st && st->load && st->save ? st : 0;
}

#define SQ_MOST 5u
static void load(void)
{
	const StorageFeature_t *st = store();
	bool ok = st && st->load(KEEP_KEY, &P, sizeof P) == sizeof P && P.form == 1u && P.squelch <= SQ_MOST;

	if (!ok) {
		memset(&P, 0, sizeof P);
		P.form = 1;
		P.squelch = 2;
		P.watch = 1;
	}
	for (unsigned p = 0; p < PORTS; p++) {
		P.port[p].name[NAME_LEN] = 0;
		for (unsigned i = 0; i < SLOTS; i++)
			if (!name_ok(P.port[p].ch[i]))
				P.port[p].ch[i] = 0;
	}
	s_dirty = false;
}

static bool keep(void)
{
	const StorageFeature_t *st = store();

	if (!s_dirty)
		return true;
	s_dirty = false;
	return st && st->save(KEEP_KEY, &P, sizeof P) == sizeof P;
}

/* ------------------------------------------------------------------ where it is */
enum { V_MAIN, V_MENU, V_SAVE, V_NAME };
static uint8_t  s_view, s_list, s_at;    /* list 0: common, 1 to PORTS: an airport */
static uint32_t s_name;                  /* the channel chosen */
static bool     s_free;                  /* typed: in no list */
static char     s_typed[7];
static uint8_t  s_typed_n;
static uint32_t s_typed_at;
static uint8_t  s_row, s_port, s_slot;   /* the menu's, and where to save */
static TextEntry_t s_te;
static char     s_text[NAME_LEN + 1u];
static const char *s_say;
static uint32_t s_say_at;
#define SAY_MS  2500u
#define TYPE_MS 2000u

static void say(const char *t) { s_say = t; s_say_at = gAppsUptimeMs; }

static const Common_t *common(void) { return P.uk ? UK : US; }
static unsigned list_n(void) { return !s_list ? (P.uk ? COUNT(UK) : COUNT(US)) : SLOTS; }
static uint32_t list_ch(unsigned i) { return !s_list ? common()[i].name : P.port[s_list - 1u].ch[i]; }
static const char *list_what(unsigned i) { return !s_list ? common()[i].what : SLOT[i]; }

static unsigned used(unsigned port)
{
	unsigned n = 0;

	for (unsigned i = 0; i < SLOTS; i++)
		n += P.port[port].ch[i] != 0;
	return n;
}

static char *port_name(char *o, unsigned port)
{
	return P.port[port].name[0] ? Put(o, P.port[port].name) : PutInt(Put(o, "AIRPORT "), (int)port + 1);
}

static char *put_ch(char *o, uint32_t n)         /* 118.005 */
{
	o = PutInt(o, (int)(n / 100000u));
	*o++ = '.';
	*o++ = (char)('0' + n / 10000u % 10u);
	*o++ = (char)('0' + n / 1000u % 10u);
	*o++ = (char)('0' + n / 100u % 10u);
	*o = 0;
	return o;
}

/* the next channel of the list that there is, from i; i itself when it is the only one */
static uint8_t list_step(unsigned i, bool up)
{
	unsigned n = list_n();

	for (unsigned k = 0; k < n; k++) {
		i = up ? (i + 1u) % n : (i + n - 1u) % n;
		if (list_ch(i))
			break;
	}
	return (uint8_t)i;
}

/* ------------------------------------------------------------------ the receiver */
#define REG_AF    0x47u
#define AF_BITS   0x0F00u
#define SQ_MS     50u
#define AMP_MS    20000u                 /* quiet this long: the speaker's amplifier off as well, it takes power all the time it is on */
#define SQ_NOISE_OPEN  50u               /* REG_65, as the radio's own squelch has it (REG_4F) */
#define SQ_NOISE_CLOSE 55u
#define SQ_FLOOR  80                     /* -120 dBm: what the noise is taken for at first */
#define LOOK_MS   60u                    /* after tuning: the chip's answer is not believed yet */
#define LOOK2_MS  20u                    /* and it is asked twice */
#define WATCH_MS  2000u
#define SCAN_STAY_MS  3000u
#define GUARD_STAY_MS 5000u

static struct {
	bool     amp;                        /* the amplifier is on (RADIO_ProbeListen) */
	bool     open, look;                 /* sound on; the chip is somewhere just to look */
	uint8_t  in, out;
	uint16_t af;                         /* REG_47 with the sound on */
	uint32_t quiet;                      /* since when */
	uint32_t at, next, heard, watched;   /* the name the chip is on; when to read; when a signal was last there; 121.5 last looked at */
	int      raw, floor;                 /* half dB from -160 dBm; the noise in 16ths of that */
} Q;
static bool    s_scan, s_guard;          /* scanning; 121.5 took over */
static uint8_t s_hops;
static const LightFeature_t *s_light;

static int dbm(void) { return Q.raw / 2 - 160; }

/* the whole receiver set up on n, as the system does it for AM, whatever the side is on */
static void listen(uint32_t n)
{
	Modulation_t mod = gVfo.mod;

	gVfo.mod = MOD_AM;
	RADIO_ProbeListen(carrier(n));
	gVfo.mod = mod;
	Q.af = BK4819_ReadRegister(REG_AF);
	Q.at = n;
	Q.amp = true;
}

static void sound(bool on)
{
	Q.open = on;
	Q.in = Q.out = 0;
	Q.quiet = gAppsUptimeMs;
	if (on && !Q.amp)
		listen(Q.at);
	if (Q.amp)
		BK4819_WriteRegister(REG_AF, on ? Q.af : (uint16_t)(Q.af & ~AF_BITS));
	if (s_light)
		s_light->led(false, on);
}

static void quiet_tune(uint32_t n)
{
	if (Q.open)
		sound(false);
	if ((n >= BAND_EDGE) != (Q.at >= BAND_EDGE)) {
		(void)RADIO_ProbeRssi(carrier(n), 1000);   /* the front end, with the amplifier off */
		Q.amp = false;
		Q.at = n;
	} else {
		BK4819_SetFrequency(carrier(n));
		BK4819_WriteRegister(0x30, 0x0200);  /* bit 9, the audio output, stays on (the system's BK4819_RxRetune) */
		BK4819_WriteRegister(0x30, 0xBFF1);
		Q.at = n;
	}
	Q.in = Q.out = 0;
	Q.next = gAppsUptimeMs + LOOK_MS;
}

/* to the channel chosen, quiet until something is heard */
static void tune(void)
{
	s_guard = Q.look = false;
	quiet_tune(s_name);
	Q.raw = BK4819_GetRSSI();
	Q.watched = Q.heard = gAppsUptimeMs;
	if (!P.squelch)
		sound(true);
}

static void hop(void)
{
	Q.look = true;
	s_guard = false;
	if (P.watch && s_list && ++s_hops % 4u == 0) {   /* COMMON has it already */
		quiet_tune(GUARD);
		return;
	}
	s_at = list_step(s_at, true);
	s_name = list_ch(s_at);
	quiet_tune(s_name);
}

static void scan_stop(void)
{
	bool was = s_scan && Q.look;

	s_scan = false;
	if (was)
		tune();
}

/* one reading; true: there is a signal, over the squelch, twice running */
static bool signal(void)
{
	int r = BK4819_GetRSSI(), over;
	unsigned noise = BK4819_ReadRegister(0x65) & 0x7Fu;

	Q.raw = Q.look ? r : (Q.raw * 3 + r + 2) / 4;
	if (!Q.open && noise > SQ_NOISE_CLOSE)
		Q.floor += (r * 16 - Q.floor) / 16;
	over = r - Q.floor / 16 - 6 * (int)P.squelch;    /* 3 dB a level */
	if (Q.open) {
		Q.out = over < -4 || noise > SQ_NOISE_CLOSE ? (uint8_t)(Q.out + 1u) : 0;
		return Q.out < 5u;
	}
	Q.in = over >= 0 && noise < SQ_NOISE_OPEN ? (uint8_t)(Q.in + 1u) : 0;
	return Q.in >= 2u;
}

static void radio_tick(void)
{
	uint32_t now = gAppsUptimeMs;
	bool on;

	if ((int32_t)(now - Q.next) < 0)
		return;
	on = signal();
	if (Q.amp && !Q.open && !on && now - Q.quiet >= AMP_MS) {
		RADIO_ProbeListen(0);
		Q.amp = false;
	}
	Q.next = now + (Q.look ? LOOK2_MS : SQ_MS);
	if (!P.squelch && !Q.look) {
		if (!Q.open)
			sound(true);
		return;
	}
	if (Q.look) {
		if (on) {
			Q.look = false;
			s_guard = Q.at == GUARD && s_name != GUARD;
			Q.heard = now;
			sound(true);
		} else if (!Q.in) {              /* nothing; one reading alone is asked again */
			if (s_scan)
				hop();
			else
				tune();
		}
		return;
	}
	if (on != Q.open)
		sound(on);
	if (on)
		Q.heard = now;
	else if (s_guard) {
		if (now - Q.heard >= GUARD_STAY_MS) {
			if (s_scan)
				hop();
			else
				tune();
		}
	} else if (s_scan) {
		if (now - Q.heard >= SCAN_STAY_MS)
			hop();
	} else if (P.watch && s_name != GUARD && now - Q.watched >= WATCH_MS && s_view != V_NAME) {
		Q.look = true;
		quiet_tune(GUARD);
	}
}

/* ------------------------------------------------------------------ drawing */
static void line(unsigned n, uint8_t y, bool sel, const char *l, const char *r)
{
	static bool was[ROWS];
	uint16_t bg = sel ? THEME_Mix(K_BG, K_INFO, 1, 3) : K_BG;
	bool same = was[n] == sel;
	const char *p[2] = { l, r };

	for (unsigned k = 0; k < 2u; k++) {
		unsigned i = 0;
		do {
			same = same && s_was[n][k][i] == p[k][i];
			s_was[n][k][i] = p[k][i];
		} while (p[k][i++] && i < 22u);
	}
	was[n] = sel;
	if (same)
		return;
	{                                    /* the letters, then the rest of the line round them */
		uint8_t a = (uint8_t)(4u + 6u * len_of(l)), b = (uint8_t)(LCD_WIDTH - 4u - 6u * len_of(r));
		UI_PrintString(l, 4, y, sel ? K_TEXT : K_SOFT, bg, 1);
		if (r[0])
			UI_PrintString(r, b, y, K_TEXT, bg, 1);
		ST7735S_FillRect(0, (uint8_t)(y - 2u), LCD_WIDTH, 2, bg);
		ST7735S_FillRect(0, y, 4, 8, bg);
		ST7735S_FillRect(a, y, (uint8_t)(b - a), 8, bg);
		ST7735S_FillRect((uint8_t)(LCD_WIDTH - 4u), y, 4, 8, bg);
		ST7735S_FillRect(0, (uint8_t)(y + 8u), LCD_WIDTH, 2, bg);
	}
}

static void draw_main(bool full)
{
	char b[24], u[24];
	const char *badge = s_guard ? "121.5" : Q.open ? "RX" : s_scan ? "SCAN" : "QUIET", *w;
	uint16_t fill = s_guard ? K_TX : Q.open ? K_RX : s_scan ? K_INFO : THEME_Mix(K_BG, K_DIM, 1, 3);

	if (full)
		keys("* SCAN|= LIST|MENU");
	title("AIRBAND", badge, fill, badge[0] == 'Q' ? K_TEXT : K_BG);
	*(P.squelch ? PutInt(Put(u, "SQ "), P.squelch) : Put(u, "SQ OFF")) = 0;
	pill(1, false, 4, 102, u, P.squelch ? K_INFO : K_WARN, K_BG);
	pill(2, true, LCD_WIDTH - 4u, 102, P.watch ? "WATCH 121.5" : "", THEME_Mix(K_BG, K_DIM, 1, 3), K_TEXT);
	if (s_guard)
		Put(b, "WATCHED CHANNEL"), u[0] = 0;
	else {
		if (s_free)
			Put(b, "TYPED");
		else if (s_list)
			port_name(b, s_list - 1u);
		else
			Put(b, P.uk ? "COMMON UK" : "COMMON US");
		u[0] = 0;
		if (!s_free)
			PutInt(Put(PutInt(u, s_at + 1), "/"), (int)list_n());
	}
	row(0, INFO_Y, b, K_SOFT, u, K_SOFT);
	if (s_typed_n) {
		unsigned i = 0, k = 0;
		for (; i < 6u; i++) {
			if (i == 3u)
				b[k++] = '.';
			b[k++] = i < s_typed_n ? s_typed[i] : '_';
		}
		b[k] = 0;
	} else
		put_ch(b, s_guard ? GUARD : s_name);
	big(1, 30, b, s_typed_n ? K_WARN : s_guard ? K_TX : K_TEXT, "MHZ");
	w = s_typed_n ? "THEN WAIT, OR MENU" : s_guard ? "EMERGENCY" : s_free ? "MENU SAVES IT" : list_what(s_at);
	row(2, 53, w, s_free && !s_typed_n && !s_guard ? K_SOFT : K_ACCENT, "", K_SOFT);
	row(3, 66, s_say ? s_say : "", K_WARN, "", K_SOFT);
	if (!Q.look) {                       /* the level of the channel shown, not of one just looked at */
		int level = steady(dbm());
		Put(PutInt(b, level), " DBM");
		row(4, 78, "SIGNAL", K_SOFT, b, K_TEXT);
		level_bar(89, 8, level);
	} else if (full || s_scan) {
		row(4, 78, "SIGNAL", K_SOFT, "", K_TEXT);
		if (full)
			level_bar(89, 8, -160);
	}
}

enum { M_SQ, M_WATCH, M_COMMON, M_SAVE, M_NAME, M_ERASE, M_N };
static bool menu_has(unsigned m) { return m < M_NAME || (s_list && !s_free); }

static void draw_menu(bool full)
{
	char b[24], u[24];

	if (full) {
		title("AIRBAND", "SETUP", K_INFO, K_BG);
		keys("UP/DN|MENU SET|EXIT");
	}
	for (unsigned m = 0; m < M_N; m++) {
		u[0] = b[0] = 0;
		if (!menu_has(m))
			;
		else if (m == M_SQ)
			Put(b, "SQUELCH"), P.squelch ? PutInt(u, P.squelch) : Put(u, "OFF");
		else if (m == M_WATCH)
			Put(b, "WATCH 121.5"), Put(u, P.watch ? "ON" : "OFF");
		else if (m == M_COMMON)
			Put(b, "COMMON LIST"), Put(u, P.uk ? "UK" : "US");
		else if (m == M_SAVE)
			put_ch(Put(b, "SAVE "), s_name), Put(u, ">");
		else if (m == M_NAME)
			Put(b, "RENAME"), port_name(u, s_list - 1u);
		else
			Put(b, "ERASE"), Put(u, SLOT[s_at]);
		line(m, (uint8_t)(20u + 14u * m), s_row == m, b, u);
	}
}

static void draw_save(bool full)
{
	char b[24], u[24];

	if (full) {
		title("SAVE", "", K_BG, K_BG);
		keys("UP/DN|= AIRPORT|MENU");
	}
	put_ch(b, s_name);
	port_name(u, s_port);
	row(0, INFO_Y, b, K_WARN, u, K_ACCENT);
	for (unsigned i = 0; i < SLOTS; i++) {
		uint32_t c = P.port[s_port].ch[i];
		if (c)
			put_ch(u, c);
		else
			Put(u, "-");
		line(i + 1u, (uint8_t)(31u + 13u * i), s_slot == i, SLOT[i], u);
	}
}

static void draw_name(bool full)
{
	char b[24];

	if (full) {
		title("AIRPORT NAME", "", K_BG, K_BG);
		keys("* DELETE|MENU DONE");
	}
	TEXT_Line(&s_te, b, 10);
	big(1, 40, b, K_TEXT, "");
	row(2, 66, TEXT_ModeName(&s_te), K_ACCENT, "# CHANGES", K_SOFT);
}

static void draw(bool full)
{
	static uint8_t was = 0xFF;

	full = full || was != s_view;
	was = s_view;
	if (full)
		all_again();
	if (s_view == V_MAIN)
		draw_main(full);
	else if (s_view == V_MENU)
		draw_menu(full);
	else if (s_view == V_SAVE)
		draw_save(full);
	else
		draw_name(full);
}

/* ------------------------------------------------------------------ the keys */
static void typed_end(void)
{
	uint32_t n = 0;

	for (unsigned i = 0; i < 6u; i++)
		n = n * 10u + (i < s_typed_n ? (uint32_t)(s_typed[i] - '0') : 0);
	n *= 100u;
	if (s_typed_n == 5u && (s_typed[4] == '2' || s_typed[4] == '7'))
		n += 500u;                       /* 118.02 is 118.025 */
	if (s_typed_n < 3u || !name_ok(n))
		say(s_typed_n >= 3u && (n < NAME_LO || n > NAME_HI) ? "108 TO 137 MHZ ONLY" : "NO SUCH CHANNEL");
	else {
		s_name = n;
		s_free = true;
		s_say = 0;
		for (unsigned i = 0; i < list_n(); i++)
			if (list_ch(i) == n) {
				s_at = (uint8_t)i;
				s_free = false;
				break;
			}
		tune();
	}
	s_typed_n = 0;
}

static void to_list(unsigned l)
{
	s_list = (uint8_t)l;
	s_free = false;
	s_at = 0;
	if (!list_ch(0))
		s_at = list_step(0, true);
	s_name = list_ch(s_at);
	tune();
}

static void next_list(void)
{
	for (unsigned k = 1; k <= PORTS; k++) {
		unsigned l = (s_list + k) % (PORTS + 1u);
		if (!l || used(l - 1u)) {
			to_list(l);
			return;
		}
	}
	say("NO AIRPORT SAVED YET");
	if (s_free)
		to_list(s_list);
}

static void name_start(void)
{
	memcpy(s_text, P.port[s_port].name, sizeof s_text);
	TEXT_Start(&s_te, s_text, NAME_LEN, TEXT_NAME);
	s_view = V_NAME;
}

static void menu_do(void)
{
	switch (s_row) {
	case M_SQ:
		P.squelch = (uint8_t)((P.squelch + 1u) % (SQ_MOST + 1u));
		if (!P.squelch || Q.open)
			sound(!P.squelch);
		s_dirty = true;
		break;
	case M_WATCH:
		P.watch = !P.watch;
		s_dirty = true;
		if (!P.watch && (s_guard || Q.look))
			tune();
		break;
	case M_COMMON:
		P.uk = !P.uk;
		s_dirty = true;
		if (!s_list && !s_free)
			to_list(0);
		break;
	case M_SAVE:
		s_port = s_list ? (uint8_t)(s_list - 1u) : 0;
		s_slot = 0;
		s_view = V_SAVE;
		break;
	case M_NAME:
		s_port = (uint8_t)(s_list - 1u);
		name_start();
		break;
	default:
		P.port[s_list - 1u].ch[s_at] = 0;
		s_dirty = true;
		if (!used(s_list - 1u)) {        /* the last one: the airport is gone */
			P.port[s_list - 1u].name[0] = 0;
			to_list(0);
		} else {
			s_at = list_step(s_at, true);
			s_name = list_ch(s_at);
			tune();
		}
		say(keep() ? "ERASED" : "NOT SAVED: NO ROOM");
		s_view = V_MAIN;
		break;
	}
}

static void save_do(void)
{
	bool first = !used(s_port);

	P.port[s_port].ch[s_slot] = s_name;
	s_dirty = true;
	s_list = (uint8_t)(s_port + 1u);
	s_at = s_slot;
	s_free = false;
	say(keep() ? "SAVED" : "NOT SAVED: NO ROOM");
	s_view = V_MAIN;
	if (first && !P.port[s_port].name[0])
		name_start();
}

static AppsResult_t key(KEY_Code_t k)
{
	int d = KEY_Digit(k);
	bool up = k == KEY_ACT_UP;

	if (s_view == V_NAME) {
		TextResult_t r = TEXT_Key(&s_te, k, gAppsUptimeMs);
		if (r == TEXT_DONE) {
			memcpy(P.port[s_port].name, s_text, sizeof s_text);
			s_dirty = true;
			say(keep() ? "SAVED" : "NOT SAVED: NO ROOM");
		}
		if (r != TEXT_EDITING)
			s_view = V_MAIN;
	} else if (s_view == V_SAVE) {
		if (k == KEY_ACT_EXIT)
			s_view = V_MENU;
		else if (up || k == KEY_ACT_DOWN)
			s_slot = (uint8_t)((s_slot + (up ? SLOTS - 1u : 1u)) % SLOTS);
		else if (k == KEY_EQUALS)
			s_port = (uint8_t)((s_port + 1u) % PORTS);
		else if (k == KEY_ACT_MENU)
			save_do();
	} else if (s_view == V_MENU) {
		if (k == KEY_ACT_EXIT)
			s_view = V_MAIN;
		else if (up || k == KEY_ACT_DOWN) {
			do
				s_row = (uint8_t)((s_row + (up ? M_N - 1u : 1u)) % M_N);
			while (!menu_has(s_row));
		} else if (k == KEY_ACT_MENU)
			menu_do();
	} else if (d >= 0) {
		scan_stop();
		if (!s_typed_n && d != 1) {
			say("STARTS WITH 1");
		} else {
			s_typed[s_typed_n++] = (char)('0' + d);
			s_typed_at = gAppsUptimeMs;
			if (s_typed_n == 6u)
				typed_end();
		}
	} else if (s_typed_n) {
		if (k == KEY_ACT_MENU)
			typed_end();
		else
			s_typed_n = 0;
	} else if (k == KEY_ACT_EXIT) {
		if (!s_scan)
			return APPS_EXIT;
		scan_stop();
	} else if (up || k == KEY_ACT_DOWN) {
		s_scan = false;
		if (s_free)
			s_free = false;              /* back into the list, where it was */
		else
			s_at = list_step(s_at, up);
		s_name = list_ch(s_at);
		tune();
	} else if (k == KEY_STAR) {
		if (s_scan && Q.look)
			scan_stop();
		else if (!P.squelch)
			say("SCAN NEEDS A SQUELCH");
		else if (s_list && used(s_list - 1u) < 2u)
			say("ONLY ONE CHANNEL");
		else {                           /* also on from a signal */
			s_scan = true;
			s_free = false;
			hop();
		}
	} else if (k == KEY_EQUALS) {
		s_scan = false;
		next_list();
	} else if (k == KEY_ACT_MENU) {
		scan_stop();
		s_row = s_free ? M_SAVE : M_SQ;
		s_view = V_MENU;
	}
	draw(false);
	return APPS_STAY;
}

static void enter(void)
{
	s_light = (const LightFeature_t *)SYS_Feature(SYS_FEATURE_LIGHT, 1);
	palette();
	load();
	s_view = V_MAIN;
	s_scan = s_guard = s_free = false;
	s_typed_n = 0;
	s_say = 0;
	memset(&Q, 0, sizeof Q);
	Q.floor = SQ_FLOOR * 16;
	s_list = 0;
	s_at = 0;
	for (unsigned p = PORTS; p--; )      /* your first airport, if there is one */
		if (used(p))
			s_list = (uint8_t)(p + 1u);
	if (!list_ch(0))
		s_at = list_step(0, true);
	s_name = list_ch(s_at);
	RADIO_ProbeBegin();
	listen(s_name);
	sound(false);
	tune();
}

static void leave(void)
{
	if (s_view == V_NAME)
		TEXT_End();
	RADIO_ProbeListen(0);
	RADIO_ProbeEnd();
	(void)keep();
}

static AppsResult_t tick(bool full)
{
	static uint32_t shown;
	bool open = Q.open, guard = s_guard;
	uint32_t name = s_name;

	if (s_typed_n && gAppsUptimeMs - s_typed_at >= TYPE_MS)
		typed_end();
	if (s_say && gAppsUptimeMs - s_say_at >= SAY_MS)
		s_say = 0;
	radio_tick();
	if (full || open != Q.open || guard != s_guard || name != s_name || gAppsUptimeMs - shown >= 250u) {
		shown = gAppsUptimeMs;
		draw(full);
	}
	return APPS_STAY;
}

USER_APP_RX("AIRBAND", enter, key, tick, leave,
	"0-9  CHANNEL\nUP/DN  NEXT\n*  SCAN THE LIST\n=  NEXT LIST\nMENU  SQUELCH, SAVE\nEXIT  LEAVE\nYOUR AIRPORT:\n"
	"TYPE A CHANNEL, PRESS MENU TWICE, CHOOSE A PLACE. RECEIVE ONLY.");
