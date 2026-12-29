/* Open-UV5R-Mini: text messages through the BK4819's FSK modem. See app/textcore.h, radio/txt.h, docs/TEXT.md.
 * TEXT 2.1 for Bandit: the screen in Bandit's look (below, "the screen"); the modem and the messages are 2.0's, unchanged,
 * so it talks with TEXT 2.0 and the official firmware's TEXT as before.
 *
 * Sending (5RM packets): all the parts in one transmission, then the reply is waited for 1.7 s and a bit; none:
 * sent again, eight times at most. A message for this radio is answered 250 ms after its last part, once the frequency
 * is quiet. Two radios of the same kind hear each other with the receiver some 500 Hz low (found by the mod the packets
 * come from), so it listens there and tries other offsets with every try; the one that worked is kept.
 * The transmitter is keyed only through RADIO_StartTx (every transmit check applies) and the microphone is off. */
#include "app/textcore.h"

#include "driver/bk4819.h"
#include "driver/system.h"
#include "app/app.h"
#include "app/keys.h"
#include "app/monitor.h"
#include "radio/radio.h"
#include "store/calib.h"
#include "store/name.h"
#include "ui/helper.h"
#include "ui/status.h"
#include "ui/theme.h"
#include "module/feature.h"

#define REG_2B     0x2Bu
#define REG_40     0x40u
#define FLAG_SYNC  (1u << 1)
#define FLAG_FULL  (1u << 12)
#define FLAG_DONE  (1u << 13)
#define RX_FLAGS   (FLAG_SYNC | FLAG_FULL | FLAG_DONE)
#define TX_DONE    (1u << 15)
#define CRC_ON     (1u << 6)             /* REG_5C: the chip checks the packet's CRC */
#define CRC_OK     (1u << 4)             /* REG_0B: it did, and the packet is good (valid on RX done) */
#define MIC_BITS   0x3Fu                 /* REG_7D: the mic gain, bits 0..5 on NRFB and 0..4 on NRF (bit 5 is 0 there) */

#define WORD_MS    700u                  /* no word this long: the packet is over */
#define REPLY_MS   250u
#define PART_MS    1000u
#define QUIET_MS   150u
#define REPLY_RND  300u                  /* 0..300 ms more before a reply, so two receivers don't answer together */
#define HOLD_MS    600u                  /* a reply waits this long for a quiet channel, then goes anyway */
#define REPLY_OLD  3500u                 /* a reply still waiting at this age is dropped: only three missing parts reach it */
#define WAIT_MS    1700u
#define BUSY_MAX   5000u
#define BUSY_RAW   120u                  /* RSSI, -100 dBm: busy is never below this */
#define BUSY_OVER  20u                   /* busy is this far (10 dB) above the radio's own noise floor */
#define TRIES      8u
#define OFF_MAX    1200

/* the chip: 450 baud, 4 sync bytes */
const TcModem_t TC_MODEM_5RM = {
	4646, 0x0301, 0x3072, 0x576C, 0x5625, 32u << 8, 34u << 8, 0x00F8, 0x0008, 0x0800, 0x1000, 16, 1, true, -550
};
static const int16_t STEP[TRIES] = { 0, -400, 400, -800, 800, -200, 200, -600 };

static const char *const QUICK[] = {
	"OK", "YES", "NO", "ON MY WAY", "CALL ME", "WHERE ARE YOU?", "WAIT", "THANKS", "NEED HELP", "PING"
};
#define QUICKS (sizeof QUICK / sizeof QUICK[0])

enum { V_LIST, V_TYPE, V_QUICK, V_READ };

#define ROWS 9u
static uint8_t row_y(uint8_t r) { return (uint8_t)(16u + 11u * r); }

static char *put(char *o, const char *s) { while (*s) *o++ = *s++; *o = 0; return o; }

void TC_Line(uint8_t row, const char *s, uint16_t color)
{
	UI_PrintPadded(s, 1, row_y(row), color, COLOR_BG, 21);
}

void TC_Say(TextCore_t *t, const char *what)
{
	t->say = what;
	t->say_ms = 2500;
	t->redraw = true;
}

/* the chip's random number generator and the clock */
uint32_t TC_Random(void)
{
	volatile uint32_t *r = (volatile uint32_t *)0x1E3B00u;
	uint32_t v = r[0] ^ r[1] * 2654435761u ^ SYSTEM_Raw() * 2246822519u;

	return v ^ v >> 15;
}

static void busy_line(const char *what);

/* ------------------------------------------------------------------ the modem */
static void modem_set(const TcModem_t *m, bool tx)
{
	BK4819_WriteRegister(BK4819_REG_70, 0x00E0);
	BK4819_WriteRegister(BK4819_REG_72, m->r72);
	BK4819_WriteRegister(BK4819_REG_58, m->r58);
	BK4819_WriteRegister(BK4819_REG_5A, m->r5a);
	BK4819_WriteRegister(BK4819_REG_5B, m->r5b);
	BK4819_WriteRegister(BK4819_REG_5C, m->r5c);
	BK4819_WriteRegister(BK4819_REG_5D, tx ? m->r5d_tx : m->r5d_rx);
	BK4819_WriteRegister(BK4819_REG_5E, (uint16_t)(64u << 3 | m->full));
}

static void rx_restart(TextCore_t *t)
{
	const TcModem_t *m = t->proto->modem;

	BK4819_WriteRegister(BK4819_REG_59, (uint16_t)(0x4000u | m->r59_rx));
	BK4819_WriteRegister(BK4819_REG_59, m->r59_rx);
	(void)BK4819_TakeFlags(RX_FLAGS);
	BK4819_WriteRegister(BK4819_REG_59, (uint16_t)(m->rx_on | m->r59_rx));
	t->rx_on = false;
	t->rx_n = 0;
}

/* The last requested frequency and the registers after the system applied its trim. */
static uint32_t s_tuned;
static uint16_t s_r38, s_r39;

static void rx_arm(TextCore_t *t)
{
	uint32_t f = gVfo.freq + (uint32_t)(t->offset / 10);

	if (f != s_tuned || BK4819_ReadRegister(BK4819_REG_38) != s_r38 || BK4819_ReadRegister(BK4819_REG_39) != s_r39) {
		BK4819_SetFrequency(f);
		s_tuned = f;
		s_r38 = BK4819_ReadRegister(BK4819_REG_38);
		s_r39 = BK4819_ReadRegister(BK4819_REG_39);
		BK4819_WriteRegister(BK4819_REG_30, 0x0000);
		BK4819_WriteRegister(BK4819_REG_30, 0xBFF1);
	}
	modem_set(t->proto->modem, false);
	BK4819_WriteRegister(BK4819_REG_3F, (uint16_t)(BK4819_ReadRegister(BK4819_REG_3F) | RX_FLAGS));
	rx_restart(t);
}

/* RADIO_Apply and the DTMF decoder write these registers: then the receiver has to be set again */
static bool rx_armed(const TextCore_t *t)
{
	return (BK4819_ReadRegister(BK4819_REG_3F) & RX_FLAGS) == RX_FLAGS &&
	       BK4819_ReadRegister(BK4819_REG_58) == t->proto->modem->r58;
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

/* packets of the modem's length, one after the other; 0: sent, or why not */
static const char *transmit(TextCore_t *t, const uint8_t *p, unsigned n)
{
	const TcModem_t *m = t->proto->modem;
	uint16_t tone, r40, r2b, r7d;
	uint8_t power;
	const char *why = 0;
	bool ok;

	modem_off();
	APP_OwnSide();
	tone = gVfo.tx_tone;
	power = gVfo.power;
	r7d = BK4819_ReadRegister(BK4819_REG_7D);
	gVfo.tx_tone = 0;
	if (t->proto->low)
		gVfo.power = POWER_LOW;
	ok = RADIO_StartTx();
	gVfo.tx_tone = tone;
	gVfo.power = power;
	if (!ok) {
		why = RADIO_TxRefusal();
		return why ? why : "TX REFUSED";
	}
	BK4819_WriteRegister(BK4819_REG_7D, (uint16_t)(r7d & ~MIC_BITS));   /* the microphone off, on both kinds of radio */
	r40 = BK4819_ReadRegister(REG_40);
	r2b = BK4819_ReadRegister(REG_2B);
	if (m->flat) {
		BK4819_WriteRegister(REG_40, (uint16_t)((r40 & 0xF000u) | (gVfo.narrow ? 1200u : 1300u)));
		BK4819_WriteRegister(REG_2B, 5);
	}
	modem_set(m, true);
	SYSTEM_DelayMs(30);
	for (unsigned k = 0; k < n && !why; k++) {
		BK4819_WriteRegister(BK4819_REG_59, (uint16_t)(0x8000u | (m->flat ? 0x4000u : 0) | m->r59_tx));
		BK4819_WriteRegister(BK4819_REG_59, m->r59_tx);
		BK4819_WriteRegister(BK4819_REG_02, 0);
		BK4819_WriteRegister(BK4819_REG_3F, TX_DONE);
		SYSTEM_DelayMs(20);
		for (unsigned i = 0; i < m->words; i++, p += 2)
			BK4819_WriteRegister(BK4819_REG_5F, (uint16_t)(p[1] << 8 | p[0]));
		BK4819_WriteRegister(BK4819_REG_59, (uint16_t)(m->tx_on | m->r59_tx));
		if (!tx_wait())
			why = "NO ANSWER: THE CHIP";
		BK4819_WriteRegister(BK4819_REG_59, m->r59_tx);
		BK4819_WriteRegister(BK4819_REG_02, 0);
		SYSTEM_DelayMs(20);
	}
	BK4819_WriteRegister(REG_40, r40);
	BK4819_WriteRegister(REG_2B, r2b);
	BK4819_WriteRegister(BK4819_REG_3F, 0);
	RADIO_EndTx();
	BK4819_WriteRegister(BK4819_REG_7D, r7d);
	rx_arm(t);
	return why;
}

/* the packet read, its bytes as they were sent: a word's low byte first */
static bool rx_poll(TextCore_t *t)
{
	const TcModem_t *m = t->proto->modem;
	uint16_t f;
	unsigned n;

	if (RADIO_State() == RADIO_TX)       /* a packet comes under its own signal: an open squelch too */
		return false;
	if (!rx_armed(t)) {
		rx_arm(t);
		return false;
	}
	f = BK4819_TakeFlags(RX_FLAGS);
	if (f & FLAG_SYNC) {
		t->syncs++;
		t->rx_on = true;
		t->rx_n = 0;
		t->rx_ms = WORD_MS;
	}
	if (f & (FLAG_FULL | FLAG_DONE)) {
		n = f & FLAG_DONE ? m->words : m->full;
		while (n-- && t->rx_n < m->words)
			t->rx[t->rx_n++] = BK4819_ReadRegister(BK4819_REG_5F);
		t->rx_on = true;
		t->rx_ms = WORD_MS;
		/* with the chip's CRC on its result is valid only on RX done: the last word alone does not finish the packet */
		if (t->rx_n >= m->words && (!(m->r5c & CRC_ON) || (f & FLAG_DONE))) {
			bool good = !(m->r5c & CRC_ON) || (BK4819_ReadRegister(BK4819_REG_0B) & CRC_OK);

			rx_restart(t);               /* REG_0B is read before the receiver starts again */
			if (good)
				return true;
			t->bad++;                    /* the CRC failed: the packet is dropped */
			return false;
		}
	}
	if (t->rx_on) {
		if (t->rx_ms <= APP_TICK_MS) {
			if (t->rx_n)
				t->bad++;
			rx_restart(t);
		} else
			t->rx_ms = (uint16_t)(t->rx_ms - APP_TICK_MS);
	}
	return false;
}

/* ------------------------------------------------------------------ messages */
static TcMsg_t *add(TextCore_t *t, uint8_t state, uint8_t id, const char *text)
{
	TcMsg_t *m = &t->msg[0];
	unsigned i;

	for (i = TC_MSGS - 1u; i; i--)
		t->msg[i] = t->msg[i - 1u];
	if (t->n < TC_MSGS)
		t->n++;
	if (t->view == V_READ && t->sel + 1u < t->n)
		t->sel++;                        /* the one being read moved down */
	else if (t->view == V_LIST)
		t->sel = 0;
	m->state = state;
	m->id = id;
	m->fresh = state == TC_IN;
	for (i = 0; i < TXT_MAX && text[i]; i++)
		m->text[i] = text[i] >= 'a' && text[i] <= 'z' ? (char)(text[i] - 32) : text[i];
	m->text[i] = 0;
	t->redraw = true;
	if (state == TC_IN) {
		RADIO_Beep(1200, 120);
		APP_Notify();
#if MON_ENABLE
		MON_Event("text", m->text);
#endif
	}
	return m;
}

/* what became of the one on its way */
static void settle(TextCore_t *t, uint8_t state)
{
	for (unsigned i = 0; i < t->n; i++)
		if (t->msg[i].state == TC_SENDING)
			t->msg[i].state = state;
	t->waiting = false;
	t->offset = t->learned;
	if (state == TC_FAILED)
		rx_arm(t);
	t->redraw = true;
#if MON_ENABLE
	MON_Event("text", state == TC_FAILED ? "FAILED" : state == TC_SENT ? "SENT" : "DELIVERED");
#endif
}

bool TC_Idle(const TextCore_t *t) { return !t->waiting && !t->re_ms; }

/* This radio's noise floor, in RSSI x 64, taken while the app hears nothing and is not sending. 0: not measured yet.
 * - A quieter reading pulls it down by a quarter of the gap.
 * - Every tick that is not 20 raw (10 dB) above it adds to a clock in wall-clock ms, and the floor rises by 1 raw
 *   every FLOOR_RISE_MS, so a low floor always climbs back.
 * - Readings 20 raw or more above it are a signal and are left out, unless they last FLOOR_RESEED_MS (20 s) without
 *   FLOOR_LOW_MS (1 s) of readings below that line in a row: then the floor is the weakest of them. A stray low reading
 *   does not restart the 20 s. That corrects a first reading or a dip that left it too low, and it takes 20 s, so a
 *   QSO of a few seconds is never taken for noise. A steady carrier up to FLOOR_MAX + 19 raw is mostly absorbed after
 *   those 20 s.
 * - The floor never goes above FLOOR_MAX (150 raw, -85 dBm, busy from -75 dBm) on any path: the first reading, the
 *   slow rise and the re-seed.
 * The floor is meant to sit a little under the mean noise, which the 10 dB margin covers. */
#define FLOOR_RISE_MS   3000u
#define FLOOR_RESEED_MS 20000u
#define FLOOR_LOW_MS    1000u
#define FLOOR_MAX       150u
static uint16_t s_floor, s_up_ms, s_over_ms, s_over_min, s_low_ms;
static uint16_t s_hold;                  /* ms the reply in hand has waited for a quiet channel */

static void floor_reset(void)
{
	s_floor = s_up_ms = s_over_ms = s_low_ms = s_hold = 0;
}

static void floor_learn(void)
{
	uint16_t r = (uint16_t)(BK4819_GetRSSI() * 64u);
	bool over;

	if (!s_floor) {
		s_floor = r > FLOOR_MAX * 64u ? (uint16_t)(FLOOR_MAX * 64u) : r;
		return;
	}
	over = r >= s_floor + BUSY_OVER * 64u;
	if (!over) {
		s_up_ms = (uint16_t)(s_up_ms + APP_TICK_MS);
		if (s_up_ms >= FLOOR_RISE_MS) {
			s_up_ms = (uint16_t)(s_up_ms - FLOOR_RISE_MS);
			if (s_floor + 64u <= FLOOR_MAX * 64u)
				s_floor = (uint16_t)(s_floor + 64u);
		}
		over = r >= s_floor + BUSY_OVER * 64u;
	}
	if (over) {
		s_low_ms = 0;
		if (!s_over_ms || r < s_over_min)
			s_over_min = r;
	} else {
		if (s_low_ms < FLOOR_LOW_MS)
			s_low_ms = (uint16_t)(s_low_ms + APP_TICK_MS);
		if (s_low_ms >= FLOOR_LOW_MS)
			s_over_ms = 0;
		if (r < s_floor)
			s_floor = (uint16_t)(s_floor - (s_floor - r + 3u) / 4u);
	}
	if (over || s_over_ms) {
		s_over_ms = (uint16_t)(s_over_ms + APP_TICK_MS);
		if (s_over_ms >= FLOOR_RESEED_MS) {
			if (s_over_min > FLOOR_MAX * 64u)
				s_over_min = (uint16_t)(FLOOR_MAX * 64u);
			if (s_over_min > s_floor)
				s_floor = s_over_min;
			s_over_ms = 0;
		}
	}
}

static bool busy_air(void)
{
	uint16_t lim = (uint16_t)(s_floor / 64u + BUSY_OVER);

	return BK4819_GetRSSI() >= (lim > BUSY_RAW ? lim : BUSY_RAW);
}

/* the parts sent, or sent again */
static void send_now(TextCore_t *t)
{
	const char *why;
	int off = t->learned + STEP[t->tries % TRIES];

	t->offset = (int16_t)(off > OFF_MAX ? OFF_MAX : off < -OFF_MAX ? -OFF_MAX : off);
	busy_line("SENDING...");
	why = transmit(t, &t->pkt[0][0], t->parts);
	t->redraw = true;
	if (why) {
		settle(t, TC_FAILED);
		TC_Say(t, why);
		return;
	}
	t->tries++;
	t->busy_ms = 0;
	t->wait_ms = (uint16_t)(WAIT_MS + (TC_Random() & 0x1FFu) * 4u / 5u);
}

/* the radios that don't have the app open: a DTMF code, in a transmission of its own with the channel's tone, opens it
 * (app.c app_code): D, three digits made of "TEXT", D */
#define X(h, c) (((h) * 31u + (c)) & 0xFFFFu)
#define CODE    (X(X(X(X(0u, 'T'), 'E'), 'X'), 'T') % 1000u)
static void call(TextCore_t *t)
{
	static const uint8_t C[5] = { 13, CODE / 100u, CODE / 10u % 10u, CODE % 10u, 13 };
	uint16_t r7d;

	if (t->quiet || (t->near && gAppsUptimeMs - t->near < 60000u))
		return;
	busy_line("CALLING...");
	modem_off();
	APP_OwnSide();
	r7d = BK4819_ReadRegister(BK4819_REG_7D);
	if (!RADIO_StartTx())                /* refused: transmit says why */
		return;
	BK4819_WriteRegister(BK4819_REG_7D, (uint16_t)(r7d & ~MIC_BITS));   /* no microphone, on both kinds of radio */
	for (unsigned i = 0; i < 20u; i++) { /* half a second first, for their squelch */
		SYSTEM_WatchdogClear();
		if (i >= 10u && (i & 1u))
			RADIO_TxToneSilence();
		else if (i >= 10u)
			RADIO_TxTone(C[(i - 10u) / 2u], false);
		SYSTEM_DelayMs(i < 10u ? 50 : 70);
	}
	RADIO_TxToneOff();
	RADIO_EndTx();
	BK4819_WriteRegister(BK4819_REG_7D, r7d);
	SYSTEM_DelayMs(300);                 /* for the app to open */
}

static void send(TextCore_t *t, const char *text)
{
	const TcProto_t *p = t->proto;
	TxtPkt_t k;
	unsigned n = 0, at = 0;
	char full[TXT_MAX + 1u];

	while (text[n])
		n++;
	if (!n)
		return;
	if (!t->plain) {
		put(put(put(full, gRadioName), ":"), text);
		text = full;
		for (n = 0; text[n]; )
			n++;
	}
	if (t->waiting) {
		TC_Say(t, "STILL SENDING");
		return;
	}
	if (!p->chars) {                     /* UV-K5: the text as it is, 72 bytes */
		const char *why;
		uint8_t *b = &t->pkt[0][0];      /* 96 bytes */
		call(t);
		__builtin_memset(b, 0, 72);
		__builtin_memcpy(b, text, n);
		busy_line("SENDING...");
		why = transmit(t, b, 1);
		add(t, why ? TC_FAILED : TC_SENT, 0, text);
#if MON_ENABLE
		MON_Event("text", why ? "FAILED" : "SENT");
#endif
		if (why)
			TC_Say(t, why);
		return;
	}
	t->id++;
	t->parts = (uint8_t)((n + p->chars - 1u) / p->chars);
	for (unsigned i = 0; i < t->parts; i++) {
		unsigned c = 0;
		__builtin_memset(&k, 0, sizeof k);
		k.from = t->me;
		k.id = t->id;
		k.part = (uint8_t)i;
		k.total = t->parts;
		while (c < p->chars && at < n)
			k.text[c++] = text[at++];
		p->seal(&k, t->pkt[i]);
	}
	add(t, TC_SENDING, t->id, text);
	t->waiting = true;
	t->tries = 0;
	call(t);
	send_now(t);
}

/* when the reply goes: REPLY_MS and a random part after the last word (a second for each part still missing), then up
 * to HOLD_MS more for a quiet channel. The sender listens from 1.7 s after its key-up, and the reply starts at most
 * 250 + 300 + 600 ms (plus one tick) after it, so the answer is under way when the sender's wait ends. */
static void arm_reply(TextCore_t *t, const TxtPkt_t *k)
{
	t->re_ms = (uint16_t)(REPLY_MS + TC_Random() % (REPLY_RND + 1u) + PART_MS * (k->total - 1u - k->part));
	t->re_old = 0;
	s_hold = 0;
}

static void got(TextCore_t *t, const TxtPkt_t *k)
{
	unsigned i, n = 0;
	char b[TXT_PARTS * TXT_CHARS + 1u];

	if (!k->total) {
		if (t->waiting && k->to == t->me && k->re == t->id) {
			t->learned = t->offset;
			settle(t, TC_DELIVERED);
		}
		return;
	}
	if (k->from == t->me)                /* our own, off the air again */
		return;
	t->re_to = k->from;
	t->re_id = k->id;
	for (i = 0; i < 4u; i++)
		if (t->seen_id[i] == k->id && t->seen_from[i] == k->from) {
			arm_reply(t, k);
			return;
		}
	if (k->from != t->in_from || k->id != t->in_id || k->total != t->in_total) {
		t->in_from = k->from;
		t->in_id = k->id;
		t->in_total = k->total;
		t->in_have = 0;
	}
	__builtin_memcpy(t->in[k->part], k->text, sizeof k->text);
	t->in_have |= (uint8_t)(1u << k->part);
	if (t->in_have != (1u << k->total) - 1u)
		return;
	for (i = 0; i < k->total; i++)
		for (const char *s = t->in[i]; *s; )
			b[n++] = *s++;
	b[n] = 0;
	t->in_total = 0;
	t->seen_from[t->seen_at] = k->from;
	t->seen_id[t->seen_at] = k->id;
	t->seen_at = (uint8_t)((t->seen_at + 1u) & 3u);
	arm_reply(t, k);
	add(t, TC_IN, k->id, b);
}

static void got_plain(TextCore_t *t)     /* UV-K5: printable, with an end */
{
	const char *s = (const char *)t->rx;
	unsigned n = 0;

	while (n < TXT_MAX && s[n] >= 0x20 && s[n] <= 0x7E)
		n++;
	if (!n || s[n]) {
		t->bad++;
		return;
	}
	t->good++;
	add(t, TC_IN, 0, s);
}

const char *gTcNoReply;                  /* why the last reply did not go out, for the mode (text.c); 0: it did */

static void reply(TextCore_t *t)
{
	TxtPkt_t k;

	__builtin_memset(&k, 0, sizeof k);
	k.from = t->me;
	k.id = t->re_id;
	k.to = t->re_to;
	k.re = t->re_id;
	/* pkt holds the message on its way: the reply is made in the receive buffer, which is free now */
	t->proto->seal(&k, (uint8_t *)t->rx);
	gTcNoReply = transmit(t, (const uint8_t *)t->rx, 1);
	if (gTcNoReply)                      /* the TX lock, for one: the sender goes on and shows it as not delivered */
		TC_Say(t, gTcNoReply);
	t->redraw = true;
}

void TC_Tick(TextCore_t *t)
{
	TxtPkt_t k;

	if (rx_poll(t)) {
		if (!t->proto->chars)
			got_plain(t);
		else if (t->proto->open((const uint8_t *)t->rx, &k)) {
			t->good++;
			got(t, &k);
		} else
			t->bad++;
		t->near = t->good ? gAppsUptimeMs : 0;
		t->redraw = true;
	}
	if (t->say_ms && (t->say_ms = t->say_ms > APP_TICK_MS ? (uint16_t)(t->say_ms - APP_TICK_MS) : 0) == 0)
		t->redraw = true;
	if (RADIO_State() == RADIO_TX || t->rx_on)
		return;
	floor_learn();
	if (t->re_ms) {
		t->re_old = (uint16_t)(t->re_old + APP_TICK_MS);
		if (t->re_ms > APP_TICK_MS)
			t->re_ms = (uint16_t)(t->re_ms - APP_TICK_MS);
		else if (busy_air() && s_hold < HOLD_MS) {
			s_hold = (uint16_t)(s_hold + QUIET_MS);
			t->re_ms = QUIET_MS;
		} else {
			t->re_ms = 0;
			if (t->re_old < REPLY_OLD)
				reply(t);
		}
		return;
	}
	if (!t->waiting)
		return;
	if (t->wait_ms > APP_TICK_MS)
		t->wait_ms = (uint16_t)(t->wait_ms - APP_TICK_MS);
	else if (t->tries >= TRIES) {
		settle(t, TC_FAILED);
		TC_Say(t, "NO ANSWER");
	} else if (busy_air() && t->busy_ms < BUSY_MAX)
		t->busy_ms = (uint16_t)(t->busy_ms + APP_TICK_MS);
	else
		send_now(t);
}

/* ------------------------------------------------------------------ the screen
 * Bandit's look (TEXT 2.1): the radio's own theme, read when the app opens (SYS_FEATURE_THEME), the system's top bar with
 * the kind of message and the state in badges, the messages as a chat (received at the left, ours at the right, words
 * wrapped, a mark for sent, delivered and not delivered), and the keys at the bottom as the system draws them. A system
 * without the theme's table, or an older one, gets the default colors, badges of this app's own, and the keys as words. */
static uint16_t C[THEME_COUNT + 4u];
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
#define K_SOFT   C[THEME_COUNT]          /* small text that says something: light blue, as the system's */
#define K_THEIRS C[THEME_COUNT + 1u]     /* a received message's bubble */
#define K_MINE   C[THEME_COUNT + 2u]     /* one of ours */

#define K_SEL    C[THEME_COUNT + 3u]     /* a chosen row: the system's (island.c raised) */
static const ThemeFeature_t *s_tags;     /* revision 4: the system's badges; 0: this app's */
static const ThemeFeature_t *s_keys;     /* revision 5: the system's key line; 0: words */

#define INFO_Y   15u                     /* the frequency's line */
#define AREA_Y   26u                     /* the messages, from here */
#define AREA_END 114u                    /* to here */
#define KEYS_Y   118u                    /* the key line (11 rows from KEYS_Y - 1) */
#define LH       10u                     /* a line in a bubble */
#define COLS     17u                     /* characters in a bubble's line */

static void palette(void)
{
	const ThemeFeature_t *t = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 1u);
	static const uint16_t DEF[THEME_COUNT] = { THEME_DEFAULT_BG, THEME_DEFAULT_BAR, THEME_DEFAULT_TEXT, THEME_DEFAULT_DIM,
		THEME_DEFAULT_FAINT, THEME_DEFAULT_ACCENT, THEME_DEFAULT_INFO, THEME_DEFAULT_RX, THEME_DEFAULT_TX, THEME_DEFAULT_WARN };

	for (unsigned i = 0; i < THEME_COUNT; i++)
		C[i] = t && t->size >= 8u && t->get ? t->get(i) : DEF[i];
	K_SOFT = THEME_Mix(K_INFO, K_TEXT, 1, 4);
	K_SEL = THEME_Mix(THEME_Mix(K_BG, K_ACCENT, 1, 8), K_TEXT, 1, 4);
	K_THEIRS = THEME_Mix(K_BAR, K_TEXT, 1, 6);         /* the bar a little lighter */
	K_MINE = THEME_Mix(K_BG, K_ACCENT, 2, 5);
	s_tags = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 4u);
	s_keys = (const ThemeFeature_t *)SYS_Feature(SYS_FEATURE_THEME, 5u);
	if (s_tags && (!s_tags->tag || !s_tags->tag_w))
		s_tags = 0;
	if (s_keys && !s_keys->keys)
		s_keys = 0;
}

static unsigned len_of(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }

static uint8_t tag_w(const char *s) { return s_tags ? s_tags->tag_w(s) : (uint8_t)(6u * len_of(s) + 3u); }

/* a badge: the text in a filled pill 9 high from y, its corners rounded off; the x after it */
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

/* What the badges in the top bar last showed: drawn again only when it changes. ~0: whatever it is. */
static uint32_t s_bar_sig = ~0u;

static void draw_bar(TextCore_t *t)
{
	const char *right = 0;
	uint16_t fill = K_DIM, around = s_tags ? K_BG : K_BAR;
	uint32_t sig;
	uint8_t x;

	if (t->view == V_TYPE)
		right = TEXT_ModeName(&t->te), fill = K_WARN;
	else if (RADIO_State() == RADIO_TX)
		right = "TX", fill = K_TX;
	else if (t->waiting)
		right = "WAIT", fill = K_WARN;
	else if (t->rx_on)
		right = "RX", fill = K_RX;
	sig = (uint32_t)t->view | (uint32_t)(right ? right[0] : 0) << 8 | (uint32_t)(right ? right[1] : 0) << 16 | (t->proto->chars ? 1u : 2u) << 24;
	if (sig == s_bar_sig)
		return;
	s_bar_sig = sig;
	UI_TitleBar("TEXT", "");
	tag((uint8_t)(12u + 6u * 4u + 4u), 1, t->proto->chars ? "5RM" : "K5", K_INFO, K_BG, around);
	x = (uint8_t)(UI_BAR_RIGHT_END - 1u - tag_w(right ? right : ""));
	if (right)
		tag(x, 1, right, fill, K_BG, around);
}

/* the bottom line: what was just said, or the keys */
static void bottom(TextCore_t *t, const char *keys)
{
	ST7735S_FillRect(0, AREA_END, LCD_WIDTH, (uint8_t)(LCD_HEIGHT - AREA_END), K_BG);
	if (t->say_ms)
		UI_PrintPadded(t->say, 1, KEYS_Y, K_WARN, K_BG, 21);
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

/* While the radio sends (nothing is drawn then): the bottom line says so */
static void busy_line(const char *what)
{
	ST7735S_FillRect(0, AREA_END, LCD_WIDTH, (uint8_t)(LCD_HEIGHT - AREA_END), K_BG);
	UI_PrintPadded(what, 1, KEYS_Y, K_TX, K_BG, 21);
}

/* s in lines of at most cols characters, broken between words where it can be; how many lines, max at most */
static unsigned wrap(const char *s, unsigned cols, char (*out)[22], unsigned max)
{
	unsigned n = 0;

	while (*s == ' ')
		s++;
	while (*s && n < max) {
		unsigned k = 0, cut = 0;
		while (s[k] && k < cols)
			k++;
		if (s[k]) {                      /* more after it: back to the last space, if the line has one */
			for (unsigned i = k; i > 0; i--)
				if (s[i] == ' ') { cut = i; break; }
			if (cut)
				k = cut;
		}
		for (unsigned i = 0; i < k; i++)
			out[n][i] = s[i];
		out[n][k] = 0;
		n++;
		s += k;
		while (*s == ' ')
			s++;
	}
	return n;
}

/* the name a message starts with ("WILD MOTH 37:HI"), up to NAME_LEN characters, spaces and all; 0: none */
static unsigned name_len(const char *s)
{
	unsigned i = 0;

	while (s[i] && s[i] != ':' && i <= NAME_LEN)
		i++;
	return s[i] == ':' && i && s[0] != ' ' && i <= NAME_LEN ? i : 0;
}

/* how a message is shown: who wrote it, if it says, and its lines */
typedef struct {
	char     who[NAME_LEN + 1u];
	char     line[6][22];
	uint8_t  n;
} Bubble_t;

static void bubble_of(const TcMsg_t *m, Bubble_t *b)
{
	const char *s = m->text;
	unsigned w = name_len(s);

	b->who[0] = 0;
	if (w) {                             /* theirs: the name above; ours: our own name is left out */
		if (m->state == TC_IN) {
			for (unsigned i = 0; i < w; i++)
				b->who[i] = s[i];
			b->who[w] = 0;
		}
		s += w + 1u;
	}
	b->n = (uint8_t)wrap(s, COLS, b->line, 6);
	if (!b->n) {
		b->line[0][0] = 0;
		b->n = 1;
	}
}

static uint8_t bubble_h(const Bubble_t *b) { return (uint8_t)((b->who[0] ? 1u : 0u) + b->n) * LH + 3u; }

/* a check mark 5 wide and 4 high, its foot at (x, y + 3) */
static void check_mark(uint8_t x, uint8_t y, uint16_t c)
{
	static const uint8_t PX[5] = { 2, 3, 2, 1, 0 };
	for (unsigned i = 0; i < 5u; i++)
		ST7735S_FillRect((uint8_t)(x + i), (uint8_t)(y + PX[i]), 1, 1, c);
}

/* One message from y (its top), in its colors: received at the left, ours at the right with its mark before it */
static void draw_bubble(const TcMsg_t *m, const Bubble_t *b, uint8_t y, bool chosen)
{
	bool mine = m->state != TC_IN;
	unsigned cols = 0;
	uint8_t w, x, h = bubble_h(b), ty = (uint8_t)(y + 2u);
	uint16_t fill = chosen ? THEME_Mix(K_BG, K_ACCENT, 3, 4) : mine ? K_MINE : K_THEIRS;

	for (unsigned i = 0; i < b->n; i++)
		if (len_of(b->line[i]) > cols)
			cols = len_of(b->line[i]);
	if (b->who[0] && len_of(b->who) > cols)
		cols = len_of(b->who);
	w = (uint8_t)(6u * cols + 5u);
	x = mine ? (uint8_t)(LCD_WIDTH - 2u - w) : 6u;
	ST7735S_FillRect(x, y, w, h, fill);
	ST7735S_FillRect(x, y, 1, 1, K_BG);  /* the corners rounded off */
	ST7735S_FillRect((uint8_t)(x + w - 1u), y, 1, 1, K_BG);
	ST7735S_FillRect(x, (uint8_t)(y + h - 1u), 1, 1, K_BG);
	ST7735S_FillRect((uint8_t)(x + w - 1u), (uint8_t)(y + h - 1u), 1, 1, K_BG);
	if (b->who[0]) {
		UI_PrintString(b->who, (uint8_t)(x + 3u), ty, chosen ? K_TEXT : K_INFO, fill, 1);
		ty = (uint8_t)(ty + LH);
	}
	for (unsigned i = 0; i < b->n; i++, ty = (uint8_t)(ty + LH))
		UI_PrintString(b->line[i], (uint8_t)(x + 3u), ty, K_TEXT, fill, 1);
	if (!mine) {
		if (m->fresh)                    /* not read yet: a dot before it */
			ST7735S_FillRect(1, (uint8_t)(y + 4u), 3, 3, K_WARN);
		return;
	}
	ty = (uint8_t)(y + h - 8u);          /* the mark, at the bubble's foot */
	if (m->state == TC_FAILED)
		UI_PrintString("!", (uint8_t)(x - 7u), (uint8_t)(ty - 1u), K_TX, K_BG, 1);
	else if (m->state == TC_SENDING)
		for (unsigned i = 0; i < 3u; i++)
			ST7735S_FillRect((uint8_t)(x - 9u + 3u * i), (uint8_t)(ty + 3u), 2, 2, K_WARN);
	else {
		check_mark((uint8_t)(x - 7u), ty, m->state == TC_DELIVERED ? K_RX : K_DIM);
		if (m->state == TC_DELIVERED)
			check_mark((uint8_t)(x - 11u), ty, K_RX);
	}
}

static void info_line(TextCore_t *t)
{
	char b[22], *o;

	ST7735S_FillRect(0, (uint8_t)(INFO_Y - 1u), LCD_WIDTH, 10, K_BG);
	APPS_FormatMhz(b, gVfo.freq);
	UI_PrintString(b, 2, INFO_Y, K_SOFT, K_BG, 1);
	o = put(b, "OK ");
	o = APPS_PutInt(o, t->good);
	if (t->bad) {
		o = put(o, " BAD ");
		o = APPS_PutInt(o, t->bad);
	}
	UI_PrintString(b, (uint8_t)(LCD_WIDTH - 2u - 6u * len_of(b)), INFO_Y, K_SOFT, K_BG, 1);
}

/* The chat: the newest at the bottom, the one chosen always in full. t->top is the one at the bottom. */
static void draw_list(TextCore_t *t)
{
	Bubble_t b;
	unsigned room = AREA_END - AREA_Y, used = 0;
	int y;

	ST7735S_FillRect(0, AREA_Y, LCD_WIDTH, (uint8_t)(AREA_END - AREA_Y), K_BG);
	if (!t->n) {
		const char *to = t->proto->chars ? "TO RADIOS WITH TEXT" : "TO A UV-K5 MESSENGER";
		UI_PrintString("NO MESSAGES YET", (uint8_t)((LCD_WIDTH - 6u * 15u) / 2u), 56, K_DIM, K_BG, 1);
		UI_PrintString(to, (uint8_t)((LCD_WIDTH - 6u * len_of(to)) / 2u), 70, K_SOFT, K_BG, 1);
		bottom(t, "1 WRITE|2 QUICK");
		return;
	}
	if (t->sel < t->top)
		t->top = t->sel;
	for (;;) {                           /* the chosen one fits from top on */
		used = 0;
		for (unsigned i = t->top; i <= t->sel; i++) {
			bubble_of(&t->msg[i], &b);
			used += bubble_h(&b) + 3u;
		}
		if (used <= room || t->top == t->sel)
			break;
		t->top++;
	}
	y = AREA_END;
	for (unsigned i = t->top; i < t->n; i++) {
		uint8_t h;
		bubble_of(&t->msg[i], &b);
		h = bubble_h(&b);
		if (y - h < (int)AREA_Y)
			break;
		y -= h;
		draw_bubble(&t->msg[i], &b, (uint8_t)y, i == t->sel);
		y -= 3;
	}
	if (t->waiting) {
		char k[22], *o = put(k, "TRY ");
		o = APPS_PutInt(o, t->tries);
		put(put(o, "/8"), "|EXIT STOP");
		bottom(t, k);
	} else
		bottom(t, "1 WRITE|MENU READ");
}

/* one message on its own: what became of it, who wrote it, all of it */
static void draw_read(TextCore_t *t)
{
	static const char *const STATE[] = { "RECEIVED", "SENDING", "SENT", "DELIVERED", "NOT DELIVERED" };
	const uint16_t fill[] = { K_INFO, K_WARN, K_DIM, K_RX, K_TX };
	TcMsg_t *m = &t->msg[t->sel];
	char l[6][22];
	const char *s = m->text;
	unsigned w = name_len(s), n;
	uint8_t y = AREA_Y;

	m->fresh = false;
	ST7735S_FillRect(0, AREA_Y, LCD_WIDTH, (uint8_t)(AREA_END - AREA_Y), K_BG);
	tag(2, y, STATE[m->state], fill[m->state], K_BG, K_BG);
	y = (uint8_t)(y + 14u);
	if (w) {
		char who[NAME_LEN + 4u], *o = who;
		for (unsigned i = 0; i < w; i++)
			*o++ = s[i];
		*o = 0;
		if (m->state == TC_IN) {
			UI_PrintString("FROM", 2, y, K_SOFT, K_BG, 1);
			UI_PrintString(who, 32, y, K_TEXT, K_BG, 1);
			y = (uint8_t)(y + 12u);
		}
		s += w + 1u;
	}
	n = wrap(s, 20, l, 6);
	for (unsigned i = 0; i < n; i++, y = (uint8_t)(y + LH))
		UI_PrintString(l[i], 2, y, K_TEXT, K_BG, 1);
	bottom(t, m->state == TC_IN ? "1 ANSWER|EXIT BACK" : "|EXIT BACK");
}

/* writing: the text in a box with its cursor, how much room is left as a bar, the letters' kind in the top bar */
static void draw_type(TextCore_t *t)
{
	char c[TXT_MAX + 2u], l[4][22], b[12];
	unsigned n, max = t->te.max ? t->te.max : TXT_MAX, left = max > t->te.len ? max - t->te.len : 0;
	uint8_t bar;

	ST7735S_FillRect(0, AREA_Y, LCD_WIDTH, (uint8_t)(AREA_END - AREA_Y), K_BG);
	ST7735S_FillRect(2, AREA_Y, (uint8_t)(LCD_WIDTH - 4u), 46, K_ACCENT);
	ST7735S_FillRect(3, (uint8_t)(AREA_Y + 1u), (uint8_t)(LCD_WIDTH - 6u), 44, THEME_Mix(K_BG, K_BAR, 1, 2));
	TEXT_Line(&t->te, c, TXT_MAX);
	n = wrap(c, 19, l, 4);
	for (unsigned i = 0; i < n; i++)
		UI_PrintString(l[i], 6, (uint8_t)(AREA_Y + 4u + LH * i), K_TEXT, THEME_Mix(K_BG, K_BAR, 1, 2), 1);
	bar = (uint8_t)((LCD_WIDTH - 4u) * t->te.len / max);
	ST7735S_FillRect(2, (uint8_t)(AREA_Y + 50u), (uint8_t)(LCD_WIDTH - 4u), 3, K_FAINT);
	if (bar)
		ST7735S_FillRect(2, (uint8_t)(AREA_Y + 50u), bar, 3, left <= 5u ? K_WARN : K_ACCENT);
	put(APPS_PutInt(b, (int)left), " LEFT");
	UI_PrintString(b, (uint8_t)(LCD_WIDTH - 2u - 6u * len_of(b)), (uint8_t)(AREA_Y + 57u), left <= 5u ? K_WARN : K_SOFT, K_BG, 1);
	UI_PrintString(t->plain ? "WITHOUT YOUR NAME" : "WITH YOUR NAME", 2, (uint8_t)(AREA_Y + 72u), K_SOFT, K_BG, 1);
	bottom(t, "MENU SEND|* DEL");
}

/* the ready messages, as the system's menus: the chosen row filled */
static void draw_quick(TextCore_t *t)
{
	unsigned first = t->quick >= 7u ? t->quick - 6u : 0;

	ST7735S_FillRect(0, AREA_Y, LCD_WIDTH, (uint8_t)(AREA_END - AREA_Y), K_BG);
	for (unsigned i = 0; i < 7u && first + i < QUICKS; i++) {
		uint8_t y = (uint8_t)(AREA_Y + 12u * i);
		bool on = first + i == t->quick;
		if (on)
			ST7735S_FillRect(2, y, (uint8_t)(LCD_WIDTH - 4u), 11, K_SEL);
		for (unsigned c = 0; on && c < 4u; c++)   /* the corners rounded off */
			ST7735S_FillRect((uint8_t)(c & 1u ? LCD_WIDTH - 3u : 2u), (uint8_t)(c & 2u ? y + 10u : y), 1, 1, K_BG);
		UI_PrintString(QUICK[first + i], 4, (uint8_t)(y + 2u), K_TEXT, on ? K_SEL : K_BG, 1);
	}
	bottom(t, "MENU SEND|EXIT BACK");
}

void TC_Draw(TextCore_t *t, bool full)
{
	if (full || t->full) {
		t->full = false;
		t->redraw = true;
		s_bar_sig = ~0u;
		ST7735S_FillRect(0, 0, LCD_WIDTH, LCD_HEIGHT, K_BG);
	}
	draw_bar(t);                         /* its badges follow the state, drawn only when it changes */
	if (!t->redraw)
		return;
	t->redraw = false;
	if (t->view == V_TYPE) {
		ST7735S_FillRect(0, (uint8_t)(INFO_Y - 1u), LCD_WIDTH, 10, K_BG);
		UI_PrintString("NEW MESSAGE", 2, INFO_Y, K_SOFT, K_BG, 1);
		draw_type(t);
		return;
	}
	info_line(t);
	if (t->view == V_LIST)
		draw_list(t);
	else if (t->view == V_READ)
		draw_read(t);
	else
		draw_quick(t);
}

static void go(TextCore_t *t, uint8_t view)
{
	t->view = view;
	t->redraw = t->full = true;
}

AppsResult_t TC_Key(TextCore_t *t, KEY_Code_t k)
{
	t->redraw = true;
	if (t->view == V_TYPE) {
		TextResult_t r = TEXT_Key(&t->te, k, gAppsUptimeMs);
		if (r == TEXT_EDITING)
			return APPS_STAY;
		go(t, V_LIST);
		if (r == TEXT_DONE) {
			TC_Draw(t, true);
			send(t, t->edit);
		}
		return APPS_STAY;
	}
	if (t->view == V_QUICK) {
		if (k == KEY_ACT_UP || k == KEY_ACT_DOWN)
			t->quick = (uint8_t)((t->quick + (k == KEY_ACT_UP ? QUICKS - 1u : 1u)) % QUICKS);
		else if (k == KEY_ACT_EXIT)
			go(t, V_LIST);
		else if (k == KEY_ACT_MENU) {
			go(t, V_LIST);
			TC_Draw(t, true);
			send(t, QUICK[t->quick]);
		}
		return APPS_STAY;
	}
	if (k == KEY_ACT_EXIT) {
		if (t->view == V_READ)
			go(t, V_LIST);
		else if (t->waiting) {           /* stops sending it */
			settle(t, TC_FAILED);
			TC_Say(t, "STOPPED");
		} else
			return APPS_EXIT;
	} else if (k == KEY_ACT_DOWN && t->sel) {      /* the chat: newer is down */
		t->sel--;
		t->full = t->view == V_READ;
	} else if (k == KEY_ACT_UP && t->sel + 1u < t->n) {
		t->sel++;
		t->full = t->view == V_READ;
	} else if (k == KEY_ACT_MENU && t->n && t->view == V_LIST)
		go(t, V_READ);
	else if (k == KEY_1 || (k == KEY_ACT_MENU && !t->n)) {
		t->edit[0] = 0;
		TEXT_Start(&t->te, t->edit, t->plain ? TXT_MAX : TXT_MAX - NAME_LEN - 1u, TEXT_FREE);
		go(t, V_TYPE);
	} else if (k == KEY_2) {
		go(t, V_QUICK);
	} else if (k == KEY_0 && t->view == V_LIST && TC_Idle(t)) {
		t->n = t->sel = 0;
	}
	return APPS_STAY;
}

/* The squelch opens only on CTCSS 254.1 Hz, which the packets don't carry: it stays shut and the speaker off while the
 * modem listens, unless the squelch level is 0 or the monitor key is held (then the speaker opens). The packets are read
 * all the same. The side's own tone comes back when the app is left. The
 * transmit tone is not touched (the DTMF call and the packets use it). */
#define SILENT 2541u
static uint16_t s_rx_tone;
static bool     s_held;

void TC_Enter(TextCore_t *t)
{
	floor_reset();
	APP_OwnSide();
	if (!s_held) {
		s_rx_tone = gVfo.rx_tone;
		s_held = true;
		APP_HoldSaves(true);
	}
	gVfo.rx_tone = SILENT;
	RADIO_Apply();
	if (!t->me)
		t->me = (uint8_t)(1u + TC_Random() % 255u);
	t->id = (uint8_t)TC_Random();
	t->view = V_LIST;
	t->waiting = false;
	t->re_ms = t->say_ms = 0;
	t->in_total = t->in_have = 0;
	t->sel = t->top = 0;
	t->offset = t->learned = t->proto->modem->offset;
	t->redraw = t->full = true;
	palette();
	rx_arm(t);
}

void TC_Leave(TextCore_t *t)
{
	if (t->waiting)
		settle(t, TC_FAILED);
	if (t->view == V_TYPE)
		TEXT_End();
	modem_off();
	APP_OwnSide();
	if (s_held) {
		gVfo.rx_tone = s_rx_tone;
		s_held = false;
		APP_HoldSaves(false);
	}
	RADIO_Apply();
}

/* For the mode (text.c): the receiver on the side as it is set, tone and all, and its messages answered. Nothing is drawn: TC_Tick
 * draws only while it sends a message of ours, and there is none here. */
void TC_Listen(TextCore_t *t)
{
	floor_reset();
	if (!t->me)
		t->me = (uint8_t)(1u + TC_Random() % 255u);
	t->view = V_LIST;
	t->offset = t->learned = t->proto->modem->offset;
	rx_arm(t);
}

void TC_Deaf(void)
{
	modem_off();
	RADIO_Apply();
}
