/* RANGE: a range test between two radios with RANGE open on the same simplex frequency. The LEAD sends a short packet
 * (a ping) every 2, 5 or 10 s; the ECHO answers each one it hears, at once, with the level it heard it at. The LEAD shows
 * which pings came back, the success rate, the level of the echo here and of the ping there, in dBm and S units, and
 * the other radio's call sign. Each packet carries the sender's call sign: the radio's name (MENU, SYSTEM, RADIO NAME).
 * Nothing is sent while that is still the name the radio made up for itself.
 *
 * The modem and the transmit path are TEXT's (textcore.c of UV-5R-Mini-Apps, Open UV-5R Mini by MegaTheLEGEND and
 * contributors, MIT with the Commons Clause and a credit condition: https://github.com/MegaTheLEGEND/UV-5R-Mini-Apps):
 * the BK4819's own FSK modem at 450 baud with the register values of TEXT's 5RM packets, a sync word of RANGE's own and
 * a 16-byte packet (rangepkt.h), received some 550 Hz low as TEXT does. Keyed only through RADIO_StartTx, as TEXT is:
 * the radio's own checks refuse what the TX lock, the channel (receive only) or the calibration do not allow; the
 * microphone and the transmit tone are off while a packet goes. The screens are in Bandit's look, as TEXT 2.1's. */
#include "app/userapp.h"
#include "app/app.h"
#include "app/keys.h"
#include "app/menu.h"
#include "app/monitor.h"
#include "driver/bk4819.h"
#include "radio/radio.h"
#include "store/name.h"
#include "ui/theme.h"
#include "module/feature.h"
#include "rangepkt.h"

#define APP_VERSION "1.3"
/* #define RANGE_DEBUG 1: more "#range" events (SYNC, TIMEOUT, GOT), for the emulator */

/* ------------------------------------------------------------------ the modem (TEXT's 5RM values, RANGE's sync) */
#define R72        4646u                 /* 450 baud */
#define R58        0x0301u
#define SYNC_A     0x2DD4u               /* TEXT 5RM: 0x3072 0x576C; UV-K5 AirCopy: 0x85CF 0xAB45 */
#define SYNC_B     0x6B39u
#define R5C        0x5625u               /* the chip's own CRC off: the packet has its own */
#define R5D_TX     (RP_LEN << 8)         /* the length as TEXT's 5RM sets it for its 32 bytes: 32 << 8 and 34 << 8 */
#define R5D_RX     ((RP_LEN + 2u) << 8)
#define R59_TX     0x00F8u               /* 16 bytes of preamble, 4 of sync */
#define R59_RX     0x0008u
#define TX_ON      0x0800u
#define RX_ON      0x1000u
#define WORDS      (RP_LEN / 2u)
#define FULL       1u                    /* words at each "almost full" */
#define OFFSET     (-55)                 /* the receiver 550 Hz low, in 10 Hz (TEXT's first try for two radios alike) */

#define REG_2B     0x2Bu
#define REG_40     0x40u
#define FLAG_SYNC  (1u << 1)
#define FLAG_FULL  (1u << 12)
#define FLAG_DONE  (1u << 13)
#define RX_FLAGS   (FLAG_SYNC | FLAG_FULL | FLAG_DONE)
#define TX_DONE    (1u << 15)
#define MIC_BITS   0x3Fu

/* ------------------------------------------------------------------ timing, ms (README: the timing) */
#define WORD_MS    700u                  /* no word this long: the packet is over (TEXT's) */
#define REPLY_MS   250u                  /* the ECHO answers this long after the ping's last word */
#define REPLY_HOLD 300u                  /* then waits up to this long for a clear channel, and goes anyway */
#define REPLY_OLD  900u                  /* an answer that could not go within this is dropped: the LEAD stopped listening */
#define ECHO_WAIT  1600u                 /* the LEAD listens this long after its ping for the echo */
#define FIRST_MS   400u                  /* the first ping after the LEAD starts */
#define BUSY_MS    200u                  /* a ping waits in steps of this while the channel is busy */
#define SAY_MS     3000u

#define SILENT     2541u                 /* receive tone 254.1 Hz: the speaker stays off for the packets (TEXT's) */
#define KEEP_KEY   0x31474E52u           /* "RNG1": the interval, the beep and the speaker, kept in the app's flash */
#define MARKS      20u
#define LOG_N      4u

enum { R_ECHO, R_LEAD };
enum { A_SENT, A_NOTX, A_NONE };         /* what became of an answer: sent, refused or not answered (no call sign,
                                          * duplex), none (PTT held, or too late) */

static const uint8_t EVERY[3] = { 2, 5, 10 };

static struct {
	uint8_t  role, every;                /* every: index into EVERY */
	bool     run;                        /* a LEAD sends pings */
	bool     beep, speaker;
	bool     unset;                      /* the radio's name is no call sign: nothing is sent */
	char     me[RP_CALL + 1u];
	uint8_t  tag;                        /* RP_CallTag(me) */
	/* the receiver */
	uint16_t rx[WORDS];
	uint8_t  rx_n;
	bool     rx_on;
	uint16_t rx_ms;
	uint32_t lvl_sum;
	uint16_t lvl_n;
	uint32_t tuned;
	uint16_t r38, r39;
	/* LEAD */
	uint8_t  seq;
	bool     waiting;
	uint32_t ping_at, wait_until, next_at;
	uint32_t hist;                       /* bit 0 the newest: 1 heard */
	uint8_t  hist_n;
	uint16_t sent, heard;
	uint8_t  here, there;                /* the last echo's levels (dBm + 160) */
	bool     last_ok;
	char     far[RP_CALL + 1u];
	bool     busy;                       /* waiting for a clear channel */
	const char *stop;                    /* why it stopped */
	/* ECHO */
	bool     reply;
	uint8_t  re_seq, re_lvl, re_tag;
	uint32_t re_at, re_heard;
	struct { uint8_t seq, lvl, what; } log[LOG_N];
	uint8_t  log_n;
	uint16_t pings;
	char     lead[RP_CALL + 1u];
	/* the screen */
	bool     redraw;      
	char     say[22];
	uint16_t say_color;
	uint32_t say_until;
	uint32_t name_check;
	uint32_t beep_until;                 /* a beep may be playing through the chip's tone registers */
	/* the side as it was */
	uint16_t rx_tone;
	bool     held;
	uint8_t  kept[2];
} S;

/* the theme's colors, read when the app opens (palette) */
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
#define K_SOFT   C[THEME_COUNT]

static uint32_t now(void) { return SYSTEM_Ms(); }
static bool past(uint32_t t) { return (int32_t)(now() - t) >= 0; }

static void event(const char *what)
{
#if MON_ENABLE
	MON_Event("range", what);
#else
	(void)what;
#endif
}

static void say(const char *s, uint16_t color)
{
	unsigned i = 0;

	for (; s[i] && i < 21u; i++)
		S.say[i] = s[i];
	S.say[i] = 0;
	S.say_color = color;
	S.say_until = now() + SAY_MS;
	S.redraw = true;
}

/* ------------------------------------------------------------------ the chip (TEXT's sequence) */
static void modem_set(bool tx)
{
	BK4819_WriteRegister(BK4819_REG_70, 0x00E0);
	BK4819_WriteRegister(BK4819_REG_72, R72);
	BK4819_WriteRegister(BK4819_REG_58, R58);
	BK4819_WriteRegister(BK4819_REG_5A, SYNC_A);
	BK4819_WriteRegister(BK4819_REG_5B, SYNC_B);
	BK4819_WriteRegister(BK4819_REG_5C, R5C);
	BK4819_WriteRegister(BK4819_REG_5D, tx ? R5D_TX : R5D_RX);
	BK4819_WriteRegister(BK4819_REG_5E, (uint16_t)(64u << 3 | FULL));
}

static void rx_restart(void)
{
	BK4819_WriteRegister(BK4819_REG_59, (uint16_t)(0x4000u | R59_RX));
	BK4819_WriteRegister(BK4819_REG_59, R59_RX);
	(void)BK4819_TakeFlags(RX_FLAGS);
	BK4819_WriteRegister(BK4819_REG_59, (uint16_t)(RX_ON | R59_RX));
	S.rx_on = false;
	S.rx_n = 0;
}

static void rx_arm(void)
{
	uint32_t f = gVfo.freq + (uint32_t)OFFSET;

	if (f != S.tuned || BK4819_ReadRegister(BK4819_REG_38) != S.r38 || BK4819_ReadRegister(BK4819_REG_39) != S.r39) {
		BK4819_SetFrequency(f);
		S.tuned = f;
		S.r38 = BK4819_ReadRegister(BK4819_REG_38);
		S.r39 = BK4819_ReadRegister(BK4819_REG_39);
		BK4819_WriteRegister(BK4819_REG_30, 0x0000);
		BK4819_WriteRegister(BK4819_REG_30, 0xBFF1);
	}
	modem_set(false);
	BK4819_WriteRegister(BK4819_REG_3F, (uint16_t)(BK4819_ReadRegister(BK4819_REG_3F) | RX_FLAGS));
	rx_restart();
}

/* RADIO_Apply and others write these registers: then the receiver is set again */
static bool rx_armed(void)
{
	/* REG_70 too: a beep through the chip's tone generator (RADIO_Beep without the DAC) writes it to 0 */
	return (BK4819_ReadRegister(BK4819_REG_3F) & RX_FLAGS) == RX_FLAGS && BK4819_ReadRegister(BK4819_REG_58) == R58 &&
	       BK4819_ReadRegister(BK4819_REG_70) == 0x00E0u;
}

static void modem_off(void)
{
	BK4819_WriteRegister(BK4819_REG_59, 0x4000);
	BK4819_WriteRegister(BK4819_REG_58, 0);
	BK4819_WriteRegister(BK4819_REG_70, 0);
	BK4819_WriteRegister(BK4819_REG_3F, (uint16_t)(BK4819_ReadRegister(BK4819_REG_3F) & ~RX_FLAGS));
	(void)BK4819_TakeFlags(RX_FLAGS);
}

static bool tx_wait(void)
{
	for (unsigned i = 0; i < 300u; i++) {
		SYSTEM_WatchdogClear();
		SYSTEM_DelayMs(5);
		if (BK4819_ReadRegister(BK4819_REG_0C) & 1u) {
			BK4819_WriteRegister(BK4819_REG_02, 0);
			if (BK4819_ReadRegister(BK4819_REG_02) & TX_DONE)
				return true;
		}
	}
	return false;
}

static bool duplex(void) { return gVfo.tx_freq && gVfo.tx_freq != gVfo.freq; }

static void draw_bar(void);
static void draw_tx(bool on);

/* One packet on the side's frequency; 0: sent, else why not */
static const char *transmit(const uint8_t *p)
{
	uint16_t tone, r40, r2b, r7d;
	const char *why = 0;
	bool ok;

	if (duplex())
		return "SIMPLEX ONLY";
	if (RADIO_State() == RADIO_TX)
		return "RADIO IS SENDING";
	draw_tx(true);
	modem_off();
	APP_OwnSide();
	tone = gVfo.tx_tone;
	r7d = BK4819_ReadRegister(BK4819_REG_7D);
	gVfo.tx_tone = 0;                    /* no CTCSS or DCS under a packet */
	ok = RADIO_StartTx();                /* every check of the radio's own: band, TX lock, receive only, calibration */
	gVfo.tx_tone = tone;
	if (!ok) {
		why = RADIO_TxRefusal();
		rx_arm();
		draw_tx(false);
		return why ? why : "TX REFUSED";
	}
	BK4819_WriteRegister(BK4819_REG_7D, (uint16_t)(r7d & ~MIC_BITS));   /* the microphone off */
	r40 = BK4819_ReadRegister(REG_40);
	r2b = BK4819_ReadRegister(REG_2B);
	BK4819_WriteRegister(REG_40, (uint16_t)((r40 & 0xF000u) | (gVfo.narrow ? 1200u : 1300u)));
	BK4819_WriteRegister(REG_2B, 5);
	modem_set(true);
	SYSTEM_DelayMs(30);
	BK4819_WriteRegister(BK4819_REG_59, (uint16_t)(0x8000u | 0x4000u | R59_TX));
	BK4819_WriteRegister(BK4819_REG_59, R59_TX);
	BK4819_WriteRegister(BK4819_REG_02, 0);
	BK4819_WriteRegister(BK4819_REG_3F, TX_DONE);
	SYSTEM_DelayMs(20);
	for (unsigned i = 0; i < WORDS; i++, p += 2)
		BK4819_WriteRegister(BK4819_REG_5F, (uint16_t)(p[1] << 8 | p[0]));
	BK4819_WriteRegister(BK4819_REG_59, (uint16_t)(TX_ON | R59_TX));
	if (!tx_wait())
		why = "NO ANSWER: THE CHIP";
	BK4819_WriteRegister(BK4819_REG_59, R59_TX);
	BK4819_WriteRegister(BK4819_REG_02, 0);
	SYSTEM_DelayMs(20);
	BK4819_WriteRegister(REG_40, r40);
	BK4819_WriteRegister(REG_2B, r2b);
	BK4819_WriteRegister(BK4819_REG_3F, 0);
	RADIO_EndTx();
	BK4819_WriteRegister(BK4819_REG_7D, r7d);
	rx_arm();
	draw_tx(false);
	return why;
}

/* a packet read, its bytes as sent (a word's low byte first); its level in S.lvl_* */
static bool rx_poll(void)
{
	uint16_t f;
	unsigned n;

	if (RADIO_State() == RADIO_TX || !past(S.beep_until))
		return false;
	if (!rx_armed()) {                   /* a beep through the chip, or anything else that took the modem's registers */
		rx_arm();
		return false;
	}
	f = BK4819_TakeFlags(RX_FLAGS);
	if (f & FLAG_SYNC) {
#ifdef RANGE_DEBUG
		event("SYNC");
#endif
		S.rx_on = true;
		S.rx_n = 0;
		S.rx_ms = WORD_MS;
		S.lvl_sum = 0;
		S.lvl_n = 0;
	}
	if (S.rx_on) {                       /* the level, through the packet */
		S.lvl_sum += BK4819_GetRSSI();
		S.lvl_n++;
	}
	if (f & (FLAG_FULL | FLAG_DONE)) {
		n = f & FLAG_DONE ? WORDS : FULL;
		while (n-- && S.rx_n < WORDS)
			S.rx[S.rx_n++] = BK4819_ReadRegister(BK4819_REG_5F);
		S.rx_on = true;
		S.rx_ms = WORD_MS;
		if (S.rx_n >= WORDS) {
			rx_restart();
			return true;
		}
	}
	if (S.rx_on) {
		if (S.rx_ms <= APP_TICK_MS) {
#ifdef RANGE_DEBUG
			char d[16];
			RP_PutInt(Put(d, "TIMEOUT "), S.rx_n);
			event(d);
#endif
			rx_restart();
		}
		else
			S.rx_ms = (uint16_t)(S.rx_ms - APP_TICK_MS);
	}
	return false;
}

static uint8_t level_heard(void)
{
	return RP_LevelOf(S.lvl_n ? (unsigned)(S.lvl_sum / S.lvl_n) : BK4819_GetRSSI());
}

/* ------------------------------------------------------------------ the radio's name */
static void name_check(void)
{
	bool unset = RP_NameUnset(gRadioName);

	RP_Call(gRadioName, S.me);
	S.tag = RP_CallTag(S.me);
	if (unset != S.unset) {
		S.unset = unset;
		S.redraw = true;
		if (unset) {
			S.run = false;
			S.reply = false;
			event("NOTICE");
		}
	}
	S.name_check = now() + 1000u;
}

/* ------------------------------------------------------------------ LEAD */
static void stop_lead(const char *why)
{
	char b[40], *o = Put(b, "STOP ");

	S.run = false;
	S.waiting = false;
	S.stop = why;
	S.redraw = true;
	Put(o, why);
	event(b);
}

static void result(bool ok)
{
	char b[48], *o;

	S.waiting = false;
	S.hist = S.hist << 1 | (ok ? 1u : 0u);
	if (S.hist_n < 32u)
		S.hist_n++;
	if (ok)
		S.heard++;
	S.last_ok = ok;
	S.redraw = true;
	if (S.beep) {
		RADIO_Beep(ok ? 1200u : 500u, ok ? 40u : 120u);
		S.beep_until = now() + (ok ? 40u : 120u) + 30u;   /* rx_poll leaves the chip to the beep till then */
	}
	o = Put(b, ok ? "OK " : "MISS ");
	o = RP_PutInt(o, S.seq);
	if (ok) {
		o = Put(o, " ");
		o = RP_PutInt(o, RP_Dbm(S.here));
		o = Put(o, " ");
		o = RP_PutInt(o, RP_Dbm(S.there));
		o = Put(o, " ");
		Put(o, S.far);
	}
	event(b);
}

/* the next ping: the interval after the last one, but not before its echo's wait is over */
static void next_ping(void)
{
	S.next_at = S.ping_at + EVERY[S.every] * 1000u;
	if ((int32_t)(S.next_at - (S.wait_until + 100u)) < 0)
		S.next_at = S.wait_until + 100u;
}

static void ping(void)
{
	RangePkt_t k;
	uint8_t p[RP_LEN];
	const char *why;
	char b[16];

	S.seq++;
	k.type = RP_PING;
	k.seq = S.seq;
	k.level = 0;
	k.info = EVERY[S.every];
	Put(k.call, S.me);
	RP_Seal(&k, p);
	S.ping_at = now();
	why = transmit(p);
	if (why) {
		S.seq--;
		stop_lead(why);
		return;
	}
	S.sent++;
	S.waiting = true;
	S.wait_until = now() + ECHO_WAIT;
	next_ping();
	RP_PutInt(Put(b, "PING "), S.seq);
	event(b);
	S.redraw = true;
}

static void lead_tick(void)
{
	if (!S.run)
		return;
	if (S.waiting) {
		if (past(S.wait_until) && !S.rx_on)
			result(false);
		return;
	}
	if (!past(S.next_at))
		return;
	if (RADIO_State() == RADIO_TX || S.rx_on || RADIO_Carrier()) {   /* PTT, or somebody on the channel */
		if (!S.busy) {
			S.busy = true;
			S.redraw = true;
		}
		S.next_at = now() + BUSY_MS;
		return;
	}
	if (S.busy) {
		S.busy = false;
		S.redraw = true;
	}
	ping();
}

static void lead_start(void)
{
	S.role = R_LEAD;
	S.run = true;
	S.stop = 0;
	S.waiting = S.busy = false;
	S.hist = 0;
	S.hist_n = 0;
	S.sent = S.heard = 0;
	S.here = S.there = 0;
	S.far[0] = 0;
	S.next_at = now() + FIRST_MS;
	S.redraw = true;
	event("ROLE LEAD");
}

/* ------------------------------------------------------------------ ECHO */
static void log_add(uint8_t seq, uint8_t lvl)
{
	for (unsigned i = LOG_N - 1u; i; i--)
		S.log[i] = S.log[i - 1u];
	S.log[0].seq = seq;
	S.log[0].lvl = lvl;
	S.log[0].what = A_NONE;
	if (S.log_n < LOG_N)
		S.log_n++;
}

static void answer(void)
{
	RangePkt_t k;
	uint8_t p[RP_LEN];
	const char *why;
	char b[40];

	S.reply = false;
	k.type = RP_ECHO;
	k.seq = S.re_seq;
	k.level = S.re_lvl;
	k.info = S.re_tag;
	Put(k.call, S.me);
	RP_Seal(&k, p);
	why = transmit(p);
	S.log[0].what = why ? A_NOTX : A_SENT;
	S.redraw = true;
	if (why) {
		say(why, K_TX);
		Put(Put(b, "NOTX "), why);
		event(b);
	} else {
		RP_PutInt(Put(b, "ANSWER "), S.re_seq);
		event(b);
	}
}

static void echo_tick(void)
{
	if (!S.reply || !past(S.re_at))
		return;
	if (RADIO_State() == RADIO_TX || past(S.re_heard + REPLY_OLD)) {   /* PTT held, or too late for the LEAD */
		S.reply = false;
		S.redraw = true;
		return;
	}
	if (RADIO_Carrier() && !past(S.re_heard + REPLY_MS + REPLY_HOLD)) {
		S.re_at = now() + 50u;
		return;
	}
	answer();
}

/* ------------------------------------------------------------------ what came */
static void got(void)
{
	RangePkt_t k;
	char b[48], *o;
	uint8_t lvl = level_heard();

	if (!RP_Open((const uint8_t *)S.rx, &k)) {
#ifdef RANGE_DEBUG
		event("GOT BAD");
#endif
		return;
	}
#ifdef RANGE_DEBUG
	{
		char d[40], *q = Put(d, "GOT ");
		q = RP_PutInt(q, k.type);
		q = Put(q, " ");
		q = RP_PutInt(q, k.seq);
		q = Put(q, " W");
		q = RP_PutInt(q, S.waiting);
		q = Put(q, " S");
		RP_PutInt(q, S.seq);
		event(d);
	}
#endif
	if (k.type == RP_PING) {
		if (S.role == R_LEAD) {
			Put(Put(b, "OTHER LEAD "), k.call);
			say(b, K_WARN);
			return;
		}
		S.pings++;
		Put(S.lead, k.call);
		log_add(k.seq, lvl);
		o = Put(b, "HEARD ");
		o = RP_PutInt(o, k.seq);
		o = Put(o, " ");
		o = RP_PutInt(o, RP_Dbm(lvl));
		o = Put(o, " ");
		Put(o, k.call);
		event(b);
		S.redraw = true;
		if (S.unset || duplex()) {       /* heard, not answered */
			S.log[0].what = A_NOTX;
			return;
		}
		S.reply = true;
		S.re_seq = k.seq;
		S.re_lvl = lvl;
		S.re_tag = RP_CallTag(k.call);
		S.re_heard = now();
		S.re_at = S.re_heard + REPLY_MS;
		return;
	}
	/* an echo: ours if it answers our ping and names us */
	if (S.role != R_LEAD || !S.waiting || k.seq != S.seq || k.info != S.tag)
		return;
	S.here = lvl;
	S.there = k.level;
	Put(S.far, k.call);
	result(true);
}

/* ------------------------------------------------------------------ the screen, in Bandit's look (as TEXT 2.1's) */

static const ThemeFeature_t *s_tags;     /* revision 4: the system's badges; 0: this app's */
static const ThemeFeature_t *s_keys;     /* revision 5: the system's key line; 0: words */

#define INFO_Y   15u
#define AREA_Y   26u
#define AREA_END 114u
#define KEYS_Y   118u
#define SAY_Y    100u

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

#define PG_OPS 40u
#include "page.h"

static void text(uint8_t x, uint8_t y, const char *s, uint16_t c) { PG_Text(s, x, y, c, K_BG, 1); }
static void clear(uint8_t y, uint8_t h) { ST7735S_FillRect(0, y, LCD_WIDTH, h, K_BG); }
static void right(uint8_t y, const char *s, uint16_t c) { text((uint8_t)(LCD_WIDTH - 2u - 6u * len_of(s)), y, s, c); }

static void bottom(const char *keys)
{
	if (PG_Own(0, AREA_END, LCD_WIDTH, LCD_HEIGHT - AREA_END, pg_hash(keys, 0)))
		return;
	clear(AREA_END, (uint8_t)(LCD_HEIGHT - AREA_END));
	if (s_keys)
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

/* the top bar: the role, and what happens now */
static void draw_state(const char *right_tag, uint16_t fill)
{
	uint16_t around = s_tags ? K_BG : K_BAR;
	const char *role = S.unset ? "SETUP" : S.role == R_LEAD ? "LEAD" : "ECHO";
	uint16_t rfill = S.unset ? K_WARN : S.role == R_ECHO ? K_INFO : S.stop ? K_TX : K_ACCENT;

	if (!PG_Own(0, 0, LCD_WIDTH, 0, 8))
		UI_TitleBar("RANGE", "");
	PG_Tag((uint8_t)(12u + 6u * 5u + 4u), 1, role, rfill, K_BG, around);
	if (right_tag)
		PG_Tag((uint8_t)(UI_BAR_RIGHT_END - 1u - tag_w(right_tag)), 1, right_tag, fill, K_BG, around);
}

/* only "RX" and "TX" fit after RANGE and its role: waiting, a busy channel and a stop are on the screen below */
static void draw_bar(void)
{
	draw_state(!S.unset && S.rx_on ? "RX" : 0, K_RX);
}

static void draw_tx(bool on)
{
	if (on) {                            /* while it sends: over the page, which is put right after it */
		uint8_t x = (uint8_t)(UI_BAR_RIGHT_END - 1u - tag_w("TX"));
		tag(x, 1, "TX", K_TX, K_BG, s_tags ? K_BG : K_BAR);
		PG_Spoilt(x, 0, tag_w("TX"), 11);
		clear(AREA_END, (uint8_t)(LCD_HEIGHT - AREA_END));
		UI_PrintPadded(S.role == R_LEAD ? "SENDING A PING..." : "ANSWERING...", 1, KEYS_Y, K_TX, K_BG, 21);
		PG_Spoilt(0, AREA_END, LCD_WIDTH, LCD_HEIGHT - AREA_END);
	} else
		S.redraw = true;
}

static char *level_text(char *o, uint8_t lvl)
{
	int dbm = RP_Dbm(lvl);

	o = RP_PutInt(o, dbm);
	o = Put(o, " DBM ");
	return RP_SUnits(dbm, o);
}

static void info_line(void)
{
	char b[22];

	APPS_FormatMhz(b, gVfo.freq);
	text(2, INFO_Y, b, K_SOFT);
	if (S.unset)
		return;
	if (S.role == R_LEAD)
		Put(RP_PutInt(Put(b, "EVERY "), EVERY[S.every]), "S");
	else
		RP_PutInt(Put(b, "HEARD "), S.pings);
	right(INFO_Y, b, K_SOFT);
}

static void say_line(void)
{
	if (S.say[0] && !past(S.say_until))
		text(2, SAY_Y, S.say, S.say_color);
	else if (S.role == R_LEAD && S.stop)
		text(2, SAY_Y, S.stop, K_TX);       /* the radio's own words: "NO TX: NOT HAM BAND" */
	else if (duplex())
		text(2, SAY_Y, "SIMPLEX ONLY: NO TX", K_TX);
	else if (S.role == R_LEAD && S.busy)
		text(2, SAY_Y, "CHANNEL BUSY: WAITING", K_WARN);
}

static void draw_lead(void)
{
	char b[24], *o;
	unsigned shown = S.hist_n < MARKS ? S.hist_n : MARKS;
	uint16_t c = S.last_ok ? K_TEXT : K_DIM;

	/* the marks, the newest at the right */
	static uint16_t marks[MARKS];
	bool there = PG_Own(4, AREA_Y + 1u, 6u * MARKS - 1u, 9, 16);
	if (!there)                          /* between them too */
		ST7735S_FillRect(4, AREA_Y + 1u, 6u * MARKS - 1u, 9, K_BG);
	for (unsigned i = 0; i < MARKS; i++) {
		uint8_t x = (uint8_t)(4u + 6u * i);
		unsigned age = MARKS - 1u - i;
		uint16_t f = age < shown ? ((S.hist >> age) & 1u ? K_RX : K_TX) : K_FAINT;
		uint16_t c0 = marks[i];
		if (!there || c0 != f)
			ST7735S_FillRect(x, AREA_Y + 1u, 5, 9, f);
		marks[i] = f;
	}
	/* the success */
	if (S.sent) {
		unsigned pct = S.heard * 100u / S.sent;
		o = Put(RP_PutInt(b, (int)pct), "%");
		PG_Text(b, 4, AREA_Y + 16u, pct >= 80u ? K_RX : pct >= 40u ? K_WARN : K_TX, K_BG, 2);
		o = RP_PutInt(b, S.heard);
		o = Put(o, " OF ");
		RP_PutInt(o, S.sent);
		right(AREA_Y + 16u, b, K_TEXT);
		if (S.stop)
			right(AREA_Y + 26u, "STOPPED", K_TX);
		else
			right(AREA_Y + 26u, S.waiting ? "WAITING" : S.last_ok ? "LAST HEARD" : "LAST MISSED", S.waiting ? K_WARN : S.last_ok ? K_RX : K_TX);
	} else if (S.stop) {
		text(3, AREA_Y + 16u, "STOPPED:", K_TX);
		text(3, AREA_Y + 26u, "THE RADIO REFUSED TX", K_TX);
	} else
		text(4, AREA_Y + 20u, S.run ? "FIRST PING SOON" : "NOT RUNNING", K_DIM);
	/* the levels and who */
	text(2, AREA_Y + 40u, "THERE", K_SOFT);
	text(2, AREA_Y + 51u, "HERE", K_SOFT);
	text(2, AREA_Y + 62u, "FROM", K_SOFT);
	if (S.here) {
		level_text(b, S.there);
		text(38, AREA_Y + 40u, b, c);
		level_text(b, S.here);
		text(38, AREA_Y + 51u, b, c);
		text(38, AREA_Y + 62u, S.far, c);
	} else {
		text(38, AREA_Y + 40u, "-", K_DIM);
		text(38, AREA_Y + 51u, "-", K_DIM);
		text(38, AREA_Y + 62u, "NO ECHO YET", K_DIM);
	}
	say_line();
	bottom("MENU ECHO|EXIT LEAVE");
}

static void draw_echo(void)
{
	char b[24], *o;
	static const char *const WHAT[] = { "SENT", "NO TX", "-" };

	text(2, AREA_Y + 1u, "LEAD", K_SOFT);
	if (!S.log_n) {
		text(32, AREA_Y + 1u, "NONE YET", K_DIM);
		text(2, AREA_Y + 22u, "WAITING FOR A PING", K_SOFT);
		text(2, AREA_Y + 34u, "MENU: BE THE LEAD", K_SOFT);
	} else {
		text(32, AREA_Y + 1u, S.lead, K_TEXT);
		o = RP_PutInt(b, RP_Dbm(S.log[0].lvl));
		PG_Text(b, 4, AREA_Y + 14u, K_TEXT, K_BG, 2);
		text((uint8_t)(6u + 12u * (unsigned)(o - b)), AREA_Y + 14u, "DBM", K_SOFT);
		RP_SUnits(RP_Dbm(S.log[0].lvl), b);
		text((uint8_t)(6u + 12u * (unsigned)(o - b)), AREA_Y + 23u, b, K_SOFT);
		for (unsigned i = 0; i < S.log_n; i++) {
			uint8_t y = (uint8_t)(AREA_Y + 34u + 10u * i);
			o = Put(b, "#");
			if (S.log[i].seq < 100u)
				o = Put(o, S.log[i].seq < 10u ? "00" : "0");
			o = RP_PutInt(o, S.log[i].seq);
			o = Put(o, " ");
			level_text(o, S.log[i].lvl);
			text(2, y, b, i ? K_DIM : K_TEXT);
			right(y, i == 0 && S.reply ? "..." : WHAT[S.log[i].what], S.log[i].what == A_NOTX ? K_TX : i ? K_DIM : K_RX);
		}
	}
	say_line();
	bottom("MENU LEAD|EXIT LEAVE");
}

static const MenuFeature_t *menu_ok(void)
{
	const MenuFeature_t *m = (const MenuFeature_t *)SYS_Feature(SYS_FEATURE_MENU, 1u);

	return m && m->size >= offsetof(MenuFeature_t, open) + sizeof m->open && m->open ? m : 0;
}

static void draw_notice(void)
{
	char b[24];

	text((uint8_t)((LCD_WIDTH - 6u * 18u) / 2u), AREA_Y, "SET YOUR CALL SIGN", K_WARN);
	text(2, AREA_Y + 14u, "RANGE SENDS THE", K_TEXT);
	text(2, AREA_Y + 24u, "RADIO NAME AS YOUR", K_TEXT);
	text(2, AREA_Y + 34u, "CALL SIGN. NOTHING IS", K_TEXT);
	text(2, AREA_Y + 44u, "SENT UNTIL IT IS SET.", K_TEXT);
	text(2, AREA_Y + 58u, "NAME NOW", K_SOFT);
	Put(b, gRadioName[0] ? S.me : "(EMPTY)");
	text(53, AREA_Y + 58u, b, K_TEXT);
	if (menu_ok())
		bottom("MENU NAME|EXIT LEAVE");
	else {
		text(2, AREA_Y + 72u, "MENU, SYSTEM,", K_SOFT);
		text(2, AREA_Y + 82u, "RADIO NAME", K_SOFT);
		bottom("|EXIT LEAVE");
	}
}

/* ------------------------------------------------------------------ the app */
static const StorageFeature_t *store(void)
{
	const StorageFeature_t *st = (const StorageFeature_t *)SYS_Feature(SYS_FEATURE_STORE, 1u);

	return st && st->size >= offsetof(StorageFeature_t, save) + sizeof st->save ? st : 0;
}

static void enter(void)
{
	const StorageFeature_t *st = store();

	S.role = R_ECHO;                     /* never sends by itself at open */
	S.beep_until = now();
	S.every = 1;
	S.beep = true;
	if (st && st->load(KEEP_KEY, S.kept, sizeof S.kept) == sizeof S.kept && S.kept[0] < 3u) {
		S.every = S.kept[0];
		S.beep = (S.kept[1] & 1u) != 0;
		S.speaker = (S.kept[1] & 2u) != 0;
	}
	S.kept[0] = S.every;
	S.kept[1] = (uint8_t)((S.beep ? 1u : 0u) | (S.speaker ? 2u : 0u));
	S.unset = !RP_NameUnset(gRadioName);  /* so that name_check sees a change */
	name_check();
	APP_OwnSide();
	S.rx_tone = gVfo.rx_tone;
	S.held = true;
	APP_HoldSaves(true);                 /* the side's tone is the app's while it is open: not saved */
	if (!S.speaker)
		gVfo.rx_tone = SILENT;
	RADIO_Apply();
	S.tuned = 0;
	palette();
	rx_arm();
	S.redraw = true;
	event(S.unset ? "ROLE ECHO NOTICE" : "ROLE ECHO");
}

static void leave(void)
{
	const StorageFeature_t *st = store();
	uint8_t k[2] = { S.every, (uint8_t)((S.beep ? 1u : 0u) | (S.speaker ? 2u : 0u)) };

	modem_off();
	APP_OwnSide();
	if (S.held) {                        /* the side as it was */
		gVfo.rx_tone = S.rx_tone;
		S.held = false;
		APP_HoldSaves(false);
	}
	RADIO_Apply();
	if (st && (k[0] != S.kept[0] || k[1] != S.kept[1]) && st->save(KEEP_KEY, k, sizeof k))
		S.kept[0] = k[0], S.kept[1] = k[1];
	S.run = S.reply = false;
	event("LEFT");
}

static void speaker(void)
{
	gVfo.rx_tone = S.speaker ? S.rx_tone : SILENT;
	RADIO_Apply();
	rx_arm();
}

static AppsResult_t key(KEY_Code_t k)
{
	if (k == KEY_ACT_EXIT)
		return APPS_EXIT;
	S.redraw = true;
	if (S.unset) {
		if (k == KEY_ACT_MENU) {
			const MenuFeature_t *m = menu_ok();
			if (m) {                     /* RADIO NAME, in the radio's own menu */
				for (int s = 0, n = m->sections(); s < n; s++)
					for (int r = 0, id; (id = m->row(s, r)) >= 0; r++) {
						SetRow_t row;
						const char *a = "RADIO NAME";
						unsigned i = 0;
						if (!m->get(id, &row) || !row.name)
							continue;
						while (a[i] && row.name[i] == a[i])
							i++;
						if (!a[i] && !row.name[i] && m->open("SYSTEM", id))
							return APPS_EXIT;
					}
				if (m->open("SYSTEM", -1))
					return APPS_EXIT;
			}
			say("MENU, SYSTEM, NAME", K_WARN);
		}
		return APPS_STAY;
	}
	switch (k) {
	case KEY_ACT_MENU:
		if (S.role == R_ECHO) {
			S.reply = false;
			lead_start();
		} else {
			S.role = R_ECHO;
			S.run = S.waiting = S.busy = false;
			S.stop = 0;
			S.redraw = true;
			event("ROLE ECHO");
		}
		break;
	case KEY_ACT_UP:
	case KEY_ACT_DOWN:
		S.every = (uint8_t)((S.every + (k == KEY_ACT_UP ? 1u : 2u)) % 3u);
		{
			char b[22];
			Put(RP_PutInt(Put(b, "A PING EVERY "), EVERY[S.every]), " S");
			say(b, K_INFO);
		}
		if (S.run && S.sent)             /* from the last ping, the echo's wait included */
			next_ping();
		break;
	case KEY_1:
		S.beep = !S.beep;
		say(S.beep ? "BEEP ON" : "BEEP OFF", K_INFO);
		break;
	case KEY_2:
		S.speaker = !S.speaker;
		speaker();
		say(S.speaker ? "SPEAKER: AS THE SIDE" : "SPEAKER OFF", K_INFO);
		break;
	case KEY_0:
		S.hist = 0;
		S.hist_n = 0;
		S.sent = S.heard = 0;
		S.here = S.there = 0;
		S.far[0] = 0;
		S.log_n = 0;
		S.pings = 0;
		S.lead[0] = 0;
		say("CLEARED", K_INFO);
		break;
	default:
		break;
	}
	return APPS_STAY;
}

static AppsResult_t tick(bool full)
{
	bool was_rx = S.rx_on;

	if (past(S.name_check))
		name_check();
	if (rx_poll())
		got();
	if (!S.unset) {
		if (S.role == R_LEAD)
			lead_tick();
		else
			echo_tick();
	}
	if (was_rx != S.rx_on)
		S.redraw = true;
	if (S.say[0] && past(S.say_until)) {
		S.say[0] = 0;
		S.redraw = true;
	}
	if (full) {
		S.redraw = true;
		PG_Reset();
		ST7735S_FillRect(0, 0, LCD_WIDTH, LCD_HEIGHT, K_BG);
	}
	if (S.redraw) {
		S.redraw = false;
		PG_Begin();
		draw_bar();
		info_line();
		if (S.unset)
			draw_notice();
		else if (S.role == R_LEAD)
			draw_lead();
		else
			draw_echo();
		PG_End();
	}
	return APPS_STAY;
}

static bool own_rx(void) { return true; }   /* the receiver is the app's: no call over it, no dual watch */

USER_APP_FULL("RANGE", enter, key, tick, leave, false, true,
	"MENU  LEAD/ECHO\nUP/DN  INTERVAL\n1  BEEP\n2  SPEAKER\n0  CLEAR\nEXIT  LEAVE\nTO START:\n"
	"SET BOTH RADIOS TO ONE SIMPLEX FREQUENCY.\nLEAD PINGS, ECHO ANSWERS.\nTHE RADIO NAME IS YOUR CALL SIGN.", own_rx);
