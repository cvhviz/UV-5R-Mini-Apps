/* WX ALERT: the SAME decoder (47 CFR 11.31), in portable C: the app builds it for the radio, tests/same_host.c for the PC.
 *
 * In: the received sound at 8 000 samples a second (the app sums each three of HEAR's 24 000), any level, a rest of any value.
 * Out, as SAME_Feed's bits:
 *   SAME_HEADER  a header, from up to three bursts combined (d->out, "ZCZC-ORG-EEE-PSSCCC...+TTTT-JJJHHMM-LLLLLLLL-")
 *   SAME_BAD     bursts came but no header could be read from them
 *   SAME_EOM     the end of message, NNNN
 *   SAME_TONE    the 1050 Hz attention tone, heard for a second; SAME_TONE_END: gone for half a second
 *
 * The bursts: AFSK at 520.83 baud, mark (1) 2083.3 Hz, space (0) 1562.5 Hz, each byte least significant bit first, no start or
 * stop bits. Sixteen bytes 0xAB, then ZCZC and the header, sent three times a second apart; the end of message is the same
 * preamble and NNNN, three times.
 *
 * How: the DC taken out; the sound mixed with each tone and summed over one bit (15 samples), the larger of the two
 * magnitudes is the bit. A clock at 520.83 Hz is pulled toward each change of the bit and takes one at the middle of each.
 * The last 40 bits are compared with 0xAB "ZCZC" and 0xAB "NNNN" (two bits may be wrong); from there the header is read a byte
 * at a time until 22 characters after its '+', three bad bytes in a row, or 268 characters. The three are combined character
 * by character, by majority, and where they all differ, from one that reads as a header by itself; the result must read as
 * a header (SAME_Parse), else one of them that does is taken. Only comparisons of magnitudes decide anything, so the level
 * does not matter; no 64-bit or floating point arithmetic.
 * The tone: the sound mixed with 1050 Hz and summed over 25 ms, against the sum of its own magnitude: a pure tone gives 0.79,
 * speech and noise much less; 0.45 for a second (one block may be missed). */
#ifndef SAMEDEC_H
#define SAMEDEC_H

#include <stdbool.h>
#include <stdint.h>

#define SAME_RATE    8000u
#define SAME_HDR_MAX 268u                /* ZCZC-ORG-EEE- 31 areas +TTTT-JJJHHMM-LLLLLLLL- */
#define SAME_AREAS   31u
#define SAME_WIN     15u                 /* samples a bit (15.36) */

#define SAME_HEADER   1u
#define SAME_BAD      2u
#define SAME_EOM      4u
#define SAME_TONE     8u
#define SAME_TONE_END 16u

typedef struct {
	int32_t  dc;                         /* the rest, x16 */
	uint32_t ph_m, ph_s, ph_a;           /* the tones' phases */
	int16_t  hist[4][SAME_WIN];          /* mark I, Q, space I, Q */
	int32_t  acc[4];
	uint8_t  hi;
	uint8_t  bit;                        /* the last decision */
	uint32_t clk;                        /* the bit clock: a bit is taken as it wraps */
	uint32_t sr;                         /* the last 32 bits, the oldest at bit 0 */
	uint8_t  pre;                        /* the byte before them */
	uint8_t  reading;                    /* a header is being read */
	uint8_t  nbits, byte, bad_run;
	uint16_t n, plus_at;                 /* characters so far; where its '+' is, 0: none yet */
	char     cur[SAME_HDR_MAX + 1u];
	char     burst[3][SAME_HDR_MAX + 1u];
	uint16_t blen[3];
	uint8_t  nb;                         /* bursts waiting to be combined */
	uint32_t since;                      /* samples since the last burst ended */
	uint32_t eom_at, t;                  /* when the last NNNN was taken; samples so far */
	uint8_t  eoms;
	int32_t  ai, aq, aabs;               /* the 1050 Hz block */
	uint16_t an, tone_n, tone_gap, tone_miss;
	bool     tone;
	char     out[SAME_HDR_MAX + 1u];     /* the last header */
	uint8_t  votes;                      /* how many bursts it came from (1-3), how many agree */
	uint8_t  agree;
	uint32_t syncs, bursts;              /* counters, for the screen and the tests */
} SameDec_t;

void     SAME_Init(SameDec_t *d);
unsigned SAME_Feed(SameDec_t *d, const int16_t *x, unsigned n);

/* A header read into its fields. Pointers are into the text given to SAME_Parse. */
typedef struct {
	char     org[4], event[4];
	uint8_t  n;                          /* areas */
	const char *area[SAME_AREAS];        /* each "PSSCCC" */
	uint16_t purge_min;                  /* how long it lasts, minutes (TTTT) */
	uint16_t day;                        /* issued: Julian day 1-366, UTC */
	uint8_t  hh, mm;
	char     sender[9];
} SameMsg_t;
bool SAME_Parse(const char *h, SameMsg_t *m);

/* The tables */
const char *SAME_EventName(const char *code);      /* "TORNADO WARNING"; 0: not a code in the table */
const char *SAME_OrgName(const char *code);        /* "WEATHER SERVICE"; 0 */
const char *SAME_State(unsigned fips);             /* "OH"; 0 */
/* 3: a warning or an emergency (the strong beeps), 2: a watch, 1: a statement, a test or anything else, 0: no such code */
unsigned    SAME_Level(const char *code);

#endif
