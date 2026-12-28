/* WX ALERT's SAME decoder on the PC: SAME bursts made at 24 000 samples a second as a transmitter sends them (47 CFR 11.31),
 * taken to 8 000 as the app does (each three summed, a quarter of that), and fed to samedec.c in blocks of 32, as HEAR gives them.
 *   cc -std=c11 -O2 -Wall -Wextra -o build/same_host tests/same_host.c -lm && build/same_host
 *   build/same_host --wav FILE [--alert N]: one alert as a 24 kHz mono 16-bit WAV for the emulator (tests/same_emu.mjs)
 *   build/same_host --decode FILE: a WAV of that kind (a recording of a weather station, say) decoded, with the times
 * What it asserts is printed line by line; it ends with "all ok" or the number that failed. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../samedec.c"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define FS 24000.0
#define MAXS (24000 * 120)

static int fails;
static void ok(int c, const char *what)
{
	printf("%s %s\n", c ? "ok  " : "FAIL", what);
	fails += !c;
}

/* ---- the transmitter */
static float  *s_sig;                    /* 24 kHz, -1..1 */
static long    s_n;
static double  s_ph;
static uint32_t s_rng = 12345u;

static double rnd(void) { s_rng = s_rng * 1664525u + 1013904223u; return (s_rng >> 8) / 16777216.0; }
static double gauss(void) { double u = rnd() + 1e-12, v = rnd(); return sqrt(-2 * log(u)) * cos(2 * M_PI * v); }

typedef struct {
	double fscale;                       /* the tones' frequency error: 1.015 is 1.5 % high */
	double baud;                         /* 520.83 */
	double amp;
	int    flips;                        /* bits made wrong in the header, at random */
	int    noise_at, noise_len;          /* a stretch of noise in place of the signal, in bits from the header's start */
} Tx_t;

static void tone(double hz, double sec, double amp)
{
	long m = (long)(sec * FS);
	for (long i = 0; i < m && s_n < MAXS; i++) {
		s_ph += 2 * M_PI * hz / FS;
		s_sig[s_n++] += (float)(amp * sin(s_ph));
	}
}

static void silence(double sec)
{
	long m = (long)(sec * FS);
	s_n = s_n + m < MAXS ? s_n + m : MAXS;
}

static void afsk(const Tx_t *t, const char *text, bool preamble)
{
	uint8_t b[400];
	int n = 0, nbits;
	double per = FS / t->baud, at = 0;

	if (preamble)
		for (int i = 0; i < 16; i++)
			b[n++] = 0xAB;
	for (const char *p = text; *p; p++)
		b[n++] = (uint8_t)*p;
	nbits = n * 8;
	for (int k = 0; k < t->flips; k++) {     /* in the header only, past ZCZC */
		int bit = 16 * 8 + 32 + (int)(rnd() * (nbits - 16 * 8 - 32));
		b[bit / 8] ^= (uint8_t)(1u << (bit % 8));
	}
	for (int i = 0; i < nbits; i++) {
		int v = b[i / 8] >> (i % 8) & 1;
		double hz = (v ? 2083.3333 : 1562.5) * t->fscale;
		long end = (long)((i + 1) * per + 0.5);
		bool noisy = t->noise_len && i >= 16 * 8 + t->noise_at && i < 16 * 8 + t->noise_at + t->noise_len;
		for (; (long)at < end && s_n < MAXS; at += 1) {
			s_ph += 2 * M_PI * hz / FS;
			s_sig[s_n++] += (float)(noisy ? t->amp * 1.4 * gauss() : t->amp * sin(s_ph));
		}
	}
}

/* a header three times, a second apart; tx[k] says how each burst is sent (0: as t) */
static void header3(const Tx_t *t, const char *h, const Tx_t *damaged, int which)
{
	for (int k = 0; k < 3; k++) {
		afsk(k == which && damaged ? damaged : t, h, true);
		silence(1.0);
	}
}

static void eom3(const Tx_t *t)
{
	for (int k = 0; k < 3; k++) {
		afsk(t, "NNNN", true);
		silence(1.0);
	}
}

/* sounds like speech: a buzz at a pitch that wanders (90 to 240 Hz), through three resonances that move every 60 to 200 ms,
 * syllables with short gaps; and some hiss */
static void speech(double sec, double amp)
{
	long m = (long)(sec * FS);
	double f0 = 140, ph = 0, y1[3] = { 0 }, y2[3] = { 0 }, F[3] = { 500, 1500, 2500 }, B[3] = { 80, 120, 160 };
	long next = 0, syl = 0;
	bool voiced = true;

	for (long i = 0; i < m && s_n < MAXS; i++) {
		if (i >= next) {
			F[0] = 300 + rnd() * 600;
			F[1] = 900 + rnd() * 1400;
			F[2] = 2200 + rnd() * 1000;
			next = i + (long)((0.06 + rnd() * 0.14) * FS);
		}
		if (i >= syl) {
			voiced = rnd() > 0.15;
			syl = i + (long)((voiced ? 0.12 + rnd() * 0.25 : 0.04 + rnd() * 0.08) * FS);
		}
		f0 += (rnd() - 0.5) * 2.0;
		f0 = f0 < 90 ? 90 : f0 > 240 ? 240 : f0;
		ph += f0 / FS;
		double e = 0;
		if (ph >= 1) {
			ph -= 1;
			e = voiced ? 1.0 : 0;
		}
		e += 0.05 * gauss();
		double out = 0;
		for (int k = 0; k < 3; k++) {
			double r = exp(-M_PI * B[k] / FS), c = 2 * r * cos(2 * M_PI * F[k] / FS);
			double y = e + c * y1[k] - r * r * y2[k];
			y2[k] = y1[k];
			y1[k] = y;
			out += y * (k == 0 ? 1.0 : k == 1 ? 0.6 : 0.3);
		}
		s_sig[s_n++] += (float)(amp * 0.05 * out);
	}
}

static void noise(double snr_db, double amp)      /* white noise over all of it, snr against a tone of amp */
{
	double sd = amp / sqrt(2.0) / pow(10, snr_db / 20);
	for (long i = 0; i < s_n; i++)
		s_sig[i] += (float)(sd * gauss());
}

/* ---- the receiver, as the app takes it: 24 kHz in blocks of 32 to 8 kHz */
typedef struct {
	SameDec_t d;
	unsigned  ev, headers, eoms, tones, tone_ends, bads;
	char      last[SAME_HDR_MAX + 1];
	uint8_t   votes, agree;
	double    tone_at, eom_at;
} Rx_t;

static void receive(Rx_t *r, double gain_from, double gain_to, double dc, double scale)
{
	int16_t blk[32], d8[16];
	int32_t sum = 0;
	int k3 = 0;

	memset(r, 0, sizeof *r);
	SAME_Init(&r->d);
	for (long i = 0; i < s_n; i += 32) {
		unsigned nd = 0;
		for (int j = 0; j < 32; j++) {
			long at = i + j;
			double g = gain_from + (gain_to - gain_from) * at / (double)s_n;
			double v = at < s_n ? (s_sig[at] * g * scale + dc) : dc;
			v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
			blk[j] = (int16_t)lrint(v);
		}
		for (int j = 0; j < 32; j++) {   /* the app's tap */
			sum += blk[j];
			if (++k3 == 3) {
				int32_t v = sum / 4;
				d8[nd++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
				sum = 0;
				k3 = 0;
			}
		}
		unsigned e = SAME_Feed(&r->d, d8, nd);
		r->ev |= e;
		if (e & SAME_HEADER) {
			r->headers++;
			strcpy(r->last, r->d.out);
			r->votes = r->d.votes;
			r->agree = r->d.agree;
		}
		if (e & SAME_BAD)
			r->bads++;
		if (e & SAME_EOM) {
			r->eoms++;
			r->eom_at = i / FS;
		}
		if (e & SAME_TONE) {
			r->tones++;
			r->tone_at = i / FS;
		}
		if (e & SAME_TONE_END)
			r->tone_ends++;
	}
	{                                    /* a second of quiet after it, so a lone burst is combined */
		int16_t z[8000] = { 0 };
		unsigned e = SAME_Feed(&r->d, z, 8000);
		r->ev |= e;
		if (e & SAME_HEADER) {
			r->headers++;
			strcpy(r->last, r->d.out);
			r->votes = r->d.votes;
			r->agree = r->d.agree;
		}
		e = SAME_Feed(&r->d, z, 8000);
		r->ev |= e;
		if (e & SAME_HEADER) {
			r->headers++;
			strcpy(r->last, r->d.out);
			r->votes = r->d.votes;
			r->agree = r->d.agree;
		}
	}
}

static void start(void)
{
	memset(s_sig, 0, sizeof(float) * MAXS);
	s_n = 0;
	s_ph = 0;
}

static const char *H1 = "ZCZC-WXR-TOR-039173-039051-139069+0030-1591829-KCLE/NWS-";
static const char *H2 = "ZCZC-WXR-SVR-048201-048157-048339-048473+0100-3651755-KHGX/NWS-";
static const char *H3 = "ZCZC-CIV-EVI-006037+0600-0010001-LACOEMS -";
static const char *H4 = "ZCZC-WXR-RWT-000000+0015-1231200-KOUN/NWS-";

/* the whole alert: header three times, the attention tone, a voice message, the end of message three times */
static void alert(const Tx_t *t, const char *h, const Tx_t *damaged, int which, double tone_s, double voice_s)
{
	silence(0.6);
	header3(t, h, damaged, which);
	if (tone_s > 0) {
		tone(1050, tone_s, t->amp);
		silence(0.5);
	}
	speech(voice_s, t->amp);
	silence(0.5);
	eom3(t);
	silence(0.5);
}

static void wav(const char *file)
{
	FILE *f = fopen(file, "wb");
	uint32_t n = (uint32_t)s_n, v;
	uint16_t w;
	if (!f) {
		perror(file);
		exit(2);
	}
	fwrite("RIFF", 1, 4, f); v = 36 + n * 2; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
	v = 16; fwrite(&v, 4, 1, f); w = 1; fwrite(&w, 2, 1, f); fwrite(&w, 2, 1, f);
	v = 24000; fwrite(&v, 4, 1, f); v = 48000; fwrite(&v, 4, 1, f); w = 2; fwrite(&w, 2, 1, f); w = 16; fwrite(&w, 2, 1, f);
	fwrite("data", 1, 4, f); v = n * 2; fwrite(&v, 4, 1, f);
	for (long i = 0; i < s_n; i++) {
		double x = s_sig[i] * 32767;
		int16_t s = (int16_t)(x > 32767 ? 32767 : x < -32767 ? -32767 : x);
		fwrite(&s, 2, 1, f);
	}
	fclose(f);
}

static bool fields(const char *h, const char *org, const char *ev, unsigned n, const char *a0, unsigned purge, unsigned day,
                   unsigned hh, unsigned mm, const char *sender)
{
	SameMsg_t m;
	if (!SAME_Parse(h, &m))
		return false;
	return !strcmp(m.org, org) && !strcmp(m.event, ev) && m.n == n && !strncmp(m.area[0], a0, 6) && m.purge_min == purge
	       && m.day == day && m.hh == hh && m.mm == mm && !strcmp(m.sender, sender);
}

int main(int argc, char **argv)
{
	static Rx_t r;
	char what[200];
	Tx_t T = { 1.0, 520.8333, 0.5, 0, 0, 0 };

	s_sig = calloc(MAXS, sizeof(float));
	if (argc >= 3 && !strcmp(argv[1], "--decode")) {  /* a WAV (mono, 16 bits, 24 kHz) through the decoder: what it finds, when */
		FILE *f = fopen(argv[2], "rb");
		int16_t x[32], d8[16];
		unsigned char hd[44];
		int32_t sum = 0;
		int k3 = 0;
		long at = 0;
		static SameDec_t d;
		if (!f || fread(hd, 1, 44, f) != 44) {
			perror(argv[2]);
			return 2;
		}
		SAME_Init(&d);
		for (size_t n; (n = fread(x, 2, 32, f)) > 0; at += (long)n) {
			unsigned nd = 0, e;
			for (size_t j = 0; j < n; j++) {
				sum += x[j];
				if (++k3 == 3) {
					d8[nd++] = (int16_t)(sum / 4);
					sum = 0;
					k3 = 0;
				}
			}
			e = SAME_Feed(&d, d8, nd);
			if (e & SAME_HEADER) printf("%6.2f s  header %s (%u of %u agree)\n", at / FS, d.out, d.agree, d.votes);
			if (e & SAME_BAD) printf("%6.2f s  bursts that do not read\n", at / FS);
			if (e & SAME_TONE) printf("%6.2f s  the 1050 Hz tone\n", at / FS);
			if (e & SAME_TONE_END) printf("%6.2f s  the tone ended\n", at / FS);
			if (e & SAME_EOM) printf("%6.2f s  end of message\n", at / FS);
		}
		{
			int16_t z[8000] = { 0 };
			unsigned e = SAME_Feed(&d, z, 8000) | SAME_Feed(&d, z, 8000) | SAME_Feed(&d, z, 8000);
			if (e & SAME_HEADER) printf("after     header %s (%u of %u agree)\n", d.out, d.agree, d.votes);
			if (e & SAME_EOM) printf("after     end of message\n");
		}
		fclose(f);
		return 0;
	}
	if (argc >= 3 && !strcmp(argv[1], "--wav")) {     /* for the emulator: one tornado warning, its tone, a voice, the end */
		start();
		alert(&T, argc >= 5 && !strcmp(argv[3], "--alert") && argv[4][0] == '2' ? H2 : H1, 0, -1, 2.0, 1.0);
		noise(20, T.amp);
		wav(argv[2]);
		printf("%s: %.1f s\n", argv[2], s_n / FS);
		return 0;
	}

	/* the tables and the parser */
	{
		SameMsg_t m;
		ok(fields(H1, "WXR", "TOR", 3, "039173", 30, 159, 18, 29, "KCLE/NWS"), "parse: TOR, three areas, 0030, day 159 18:29, KCLE/NWS");
		ok(fields(H3, "CIV", "EVI", 1, "006037", 360, 1, 0, 1, "LACOEMS "), "parse: a sender with a space, six hours");
		ok(!SAME_Parse("ZCZC-WXR-TOR-03917-039051+0030-1591829-KCLE/NWS-", &m), "parse: an area of five digits is refused");
		ok(!SAME_Parse("ZCZC-XXX-TOR-039173+0030-1591829-KCLE/NWS-", &m), "parse: an unknown originator is refused");
		ok(!SAME_Parse("ZCZC-WXR-TOR-039173+0030-1592429-KCLE/NWS-", &m), "parse: hour 24 is refused");
		ok(!SAME_Parse("ZCZC-WXR-TOR-039173+0030-3671829-KCLE/NWS-", &m), "parse: day 367 is refused");
		ok(!SAME_Parse("ZCZC-WXR-TOR-039173+0030-1591829-KCLE/NWS", &m), "parse: no '-' at the end is refused");
		ok(!strcmp(SAME_EventName("TOR"), "TORNADO WARNING") && !strcmp(SAME_EventName("RWT"), "REQUIRED WEEKLY TEST")
		   && !strcmp(SAME_EventName("EWW"), "EXTREME WIND WARNING") && !strcmp(SAME_EventName("FFW"), "FLASH FLOOD WARNING")
		   && !strcmp(SAME_EventName("SVR"), "SEVERE THUNDERSTORM WARNING") && !SAME_EventName("XYZ"),
		   "event names");
		ok(!strcmp(SAME_OrgName("WXR"), "WEATHER SERVICE") && SAME_OrgName("PEP") && SAME_OrgName("EAS") && SAME_OrgName("CIV"),
		   "originators");
		ok(!strcmp(SAME_State(39), "OH") && !strcmp(SAME_State(48), "TX") && !strcmp(SAME_State(72), "PR") && !SAME_State(3),
		   "states by FIPS code");
		ok(SAME_Level("TOR") == 3 && SAME_Level("SVR") == 3 && SAME_Level("FFW") == 3 && SAME_Level("EWW") == 3 && SAME_Level("CEM") == 3 && SAME_Level("CAE") == 3 && SAME_Level("EVI") == 3 && SAME_Level("TOA") == 2
		   && SAME_Level("SVS") == 1 && SAME_Level("RWT") == 1 && SAME_Level("DMO") == 1 && SAME_Level("NPT") == 1,
		   "levels: warnings and emergencies 3, watches 2, statements and tests 1");
	}

	/* a clean alert */
	start();
	alert(&T, H1, 0, -1, 9.0, 4.0);
	receive(&r, 1, 1, 0, 30000);
	ok(r.headers == 1 && !strcmp(r.last, H1) && r.votes == 3 && r.agree == 3, "clean: one header, as sent, all three agree");
	ok(r.tones == 1 && r.tone_ends == 1, "clean: the 1050 Hz tone, once, and its end");
	ok(r.eoms == 1, "clean: one end of message for the three NNNN");
	ok(r.bads == 0, "clean: nothing bad");
	ok(r.d.bursts == 3, "clean: three bursts");

	/* with noise */
	for (int snr = 12; snr >= 6; snr -= 3) {
		start();
		alert(&T, H2, 0, -1, 9.0, 4.0);
		noise(snr, T.amp);
		receive(&r, 1, 1, 0, 30000);
		snprintf(what, sizeof what, "noise %d dB: the header as sent (%u of 3 agree), the tone, the end", snr, r.agree);
		ok(r.headers == 1 && !strcmp(r.last, H2) && r.tones == 1 && r.eoms == 1, what);
	}

	/* the level: weak, as the DAC's output gives it (a quarter of the wire's swing), loud, and fading across it, with a rest */
	{
		static const struct { double from, to, dc, scale; const char *what; } L[] = {
			{ 1, 1, -1760, 2400, "the DAC's output: 2400 around -1760" },
			{ 1, 1, -670, 8000, "the wire: 8000 around -670" },
			{ 1, 1, 0, 120, "very weak: 120" },
			{ 1, 1, 0, 64000, "clipped hard: twice full scale" },
			{ 1, 0.08, -1760, 2400, "fading to a twelfth across the alert" },
			{ 0.1, 1, 0, 20000, "rising from a tenth" },
		};
		for (unsigned k = 0; k < sizeof L / sizeof L[0]; k++) {
			start();
			alert(&T, H1, 0, -1, 9.0, 3.0);
			noise(15, T.amp);
			receive(&r, L[k].from, L[k].to, L[k].dc, L[k].scale);
			snprintf(what, sizeof what, "level, %s: header, tone and end", L[k].what);
			ok(r.headers == 1 && !strcmp(r.last, H1) && r.tones == 1 && r.eoms == 1, what);
		}
	}

	/* a frequency error: the tones, and the rate */
	{
		static const struct { double fs, baud; const char *what; } F[] = {
			{ 1.015, 520.8333, "tones 1.5 % high" }, { 0.985, 520.8333, "tones 1.5 % low" },
			{ 1.0, 523.4, "rate 0.5 % fast" }, { 1.0, 518.2, "rate 0.5 % slow" }, { 1.01, 522.0, "both off" },
		};
		for (unsigned k = 0; k < sizeof F / sizeof F[0]; k++) {
			Tx_t t = T;
			t.fscale = F[k].fs;
			t.baud = F[k].baud;
			start();
			alert(&t, H2, 0, -1, 9.0, 2.0);
			noise(12, T.amp);
			receive(&r, 1, 1, 0, 30000);
			snprintf(what, sizeof what, "%s: the header as sent, the end", F[k].what);
			ok(r.headers == 1 && !strcmp(r.last, H2) && r.eoms == 1, what);
		}
		Tx_t t = T;
		t.fscale = 1.012;
		start();
		tone(1050 * 1.012, 9.0, T.amp);
		silence(1);
		receive(&r, 1, 1, 0, 30000);
		ok(r.tones == 1, "the tone 1.2 % high (1063 Hz) is heard");
	}

	/* one damaged repeat: bit errors, or a stretch of noise in place of it */
	{
		Tx_t bad = T;
		bad.flips = 12;
		start();
		alert(&T, H2, &bad, 1, 9.0, 2.0);
		noise(14, T.amp);
		receive(&r, 1, 1, 0, 30000);
		snprintf(what, sizeof what, "the second repeat with 12 bits wrong: the header as sent (%u of %u agree)", r.agree, r.votes);
		ok(r.headers == 1 && !strcmp(r.last, H2) && r.agree == 2 && r.votes == 3, what);
		bad = T;
		bad.noise_at = 80;
		bad.noise_len = 120;
		start();
		alert(&T, H1, &bad, 0, 9.0, 2.0);
		receive(&r, 1, 1, 0, 30000);
		snprintf(what, sizeof what, "the first repeat drowned for 120 bits: the header as sent (%u of %u agree)", r.agree, r.votes);
		ok(r.headers == 1 && !strcmp(r.last, H1), what);
		bad = T;
		bad.flips = 5;
		Tx_t bad2 = T;
		bad2.flips = 5;
		start();                         /* two damaged, each in other places: the majority still has it */
		silence(0.5);
		afsk(&bad, H1, true); silence(1);
		afsk(&bad2, H1, true); silence(1);
		afsk(&T, H1, true); silence(1);
		receive(&r, 1, 1, 0, 30000);
		ok(r.headers == 1 && !strcmp(r.last, H1), "two repeats with 5 bits wrong each: the header as sent");
		start();                         /* one repeat only: combined when no more come */
		silence(0.5);
		afsk(&T, H4, true);
		silence(1);
		receive(&r, 1, 1, 0, 30000);
		ok(r.headers == 1 && !strcmp(r.last, H4) && r.votes == 1, "one repeat alone: the header, from one");
		bad = T;
		bad.flips = 30;
		start();                         /* one repeat alone, damaged: no header made up */
		silence(0.5);
		afsk(&bad, H4, true);
		silence(1);
		receive(&r, 1, 1, 0, 30000);
		ok(r.headers == 0 || !strcmp(r.last, H4), "one repeat alone with 30 bits wrong: nothing, or the header as sent");
	}

	/* twenty alerts, each with its own noise at 8 dB and its second repeat with 12 bits wrong: how many come out whole */
	{
		unsigned good = 0, low = 0;
		for (unsigned seed = 1; seed <= 20; seed++) {
			Tx_t bad = T;
			bad.flips = 12;
			s_rng = seed * 7919u;
			start();
			alert(&T, seed & 1 ? H1 : H2, &bad, 1, 3.0, 1.0);
			noise(8, T.amp);
			receive(&r, 1, 1, -1760, 2400);
			good += r.headers == 1 && !strcmp(r.last, seed & 1 ? H1 : H2);
			s_rng = seed * 104729u;
			start();
			alert(&T, H2, 0, -1, 3.0, 1.0);
			noise(3, T.amp);
			receive(&r, 1, 1, 0, 30000);
			low += r.headers == 1 && !strcmp(r.last, H2);
		}
		snprintf(what, sizeof what, "20 alerts at 8 dB, one repeat damaged: %u whole", good);
		ok(good == 20, what);
		snprintf(what, sizeof what, "20 alerts at 3 dB (a weak station): %u whole (told, not required)", low);
		ok(1, what);
	}

	/* no false alerts */
	{
		start();
		speech(60, 0.5);
		receive(&r, 1, 1, 0, 30000);
		snprintf(what, sizeof what, "a minute of speech-like sound: no header, end or tone (%u syncs)", r.d.syncs);
		ok(!(r.ev & (SAME_HEADER | SAME_EOM | SAME_TONE)) && r.bads == 0, what);
		start();
		speech(60, 0.5);
		noise(0, 0.5);
		receive(&r, 1, 1, -1760, 2400);
		ok(!(r.ev & (SAME_HEADER | SAME_EOM | SAME_TONE)), "the same with as much hiss, from the DAC's output: nothing");
		start();
		s_n = 24000 * 60;
		noise(-20, 0.05);
		receive(&r, 1, 1, 0, 30000);
		snprintf(what, sizeof what, "a minute of noise alone: nothing (%u syncs)", r.d.syncs);
		ok(!(r.ev & (SAME_HEADER | SAME_EOM | SAME_TONE)), what);
		start();
		tone(1050, 0.7, 0.5);
		silence(1);
		tone(1050, 0.6, 0.5);
		silence(1);
		receive(&r, 1, 1, 0, 30000);
		ok(r.tones == 0, "1050 Hz for 0.7 s and 0.6 s: not the attention tone");
		start();
		for (int i = 0; i < 9 * 24000; i++)
			s_sig[s_n++] = (float)(0.25 * sin(2 * M_PI * 853 * i / FS) + 0.25 * sin(2 * M_PI * 960 * i / FS));
		receive(&r, 1, 1, 0, 30000);
		ok(r.tones == 0, "the broadcasters' two tones (853 and 960 Hz): not the 1050 Hz tone");
		start();
		silence(0.5);
		for (int k = 0; k < 4; k++) {    /* the preamble and garbage: no header */
			afsk(&T, "ZCZC-QQQ-%%%-12345+99-ABCDEFG-", true);
			silence(1);
		}
		receive(&r, 1, 1, 0, 30000);
		ok(!(r.ev & SAME_HEADER), "bursts that do not read as a header: no header");
	}

	printf(fails ? "%d FAILED\n" : "all ok\n", fails);
	return fails ? 1 : 0;
}
