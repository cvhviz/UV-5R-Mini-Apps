/* WX ALERT: the SAME decoder. See samedec.h. */
#include "samedec.h"

/* sin(2 pi i / 256), 4096 = 1 */
static const int16_t SIN[256] = {
	0, 101, 201, 301, 401, 501, 601, 700, 799, 897, 995, 1092, 1189, 1285, 1380, 1474, 1567, 1660, 1751, 1842, 1931,
	2019, 2106, 2191, 2276, 2359, 2440, 2520, 2598, 2675, 2751, 2824, 2896, 2967, 3035, 3102, 3166, 3229, 3290, 3349,
	3406, 3461, 3513, 3564, 3612, 3659, 3703, 3745, 3784, 3822, 3857, 3889, 3920, 3948, 3973, 3996, 4017, 4036, 4052,
	4065, 4076, 4085, 4091, 4095, 4096, 4095, 4091, 4085, 4076, 4065, 4052, 4036, 4017, 3996, 3973, 3948, 3920, 3889,
	3857, 3822, 3784, 3745, 3703, 3659, 3612, 3564, 3513, 3461, 3406, 3349, 3290, 3229, 3166, 3102, 3035, 2967, 2896,
	2824, 2751, 2675, 2598, 2520, 2440, 2359, 2276, 2191, 2106, 2019, 1931, 1842, 1751, 1660, 1567, 1474, 1380, 1285,
	1189, 1092, 995, 897, 799, 700, 601, 501, 401, 301, 201, 101, 0, -101, -201, -301, -401, -501, -601, -700, -799,
	-897, -995, -1092, -1189, -1285, -1380, -1474, -1567, -1660, -1751, -1842, -1931, -2019, -2106, -2191, -2276, -2359,
	-2440, -2520, -2598, -2675, -2751, -2824, -2896, -2967, -3035, -3102, -3166, -3229, -3290, -3349, -3406, -3461,
	-3513, -3564, -3612, -3659, -3703, -3745, -3784, -3822, -3857, -3889, -3920, -3948, -3973, -3996, -4017, -4036,
	-4052, -4065, -4076, -4085, -4091, -4095, -4096, -4095, -4091, -4085, -4076, -4065, -4052, -4036, -4017, -3996,
	-3973, -3948, -3920, -3889, -3857, -3822, -3784, -3745, -3703, -3659, -3612, -3564, -3513, -3461, -3406, -3349,
	-3290, -3229, -3166, -3102, -3035, -2967, -2896, -2824, -2751, -2675, -2598, -2520, -2440, -2359, -2276, -2191,
	-2106, -2019, -1931, -1842, -1751, -1660, -1567, -1474, -1380, -1285, -1189, -1092, -995, -897, -799, -700, -601,
	-501, -401, -301, -201, -101,
};

/* 2^32 f / 8000 */
#define STEP_M 1118481067u               /* 2083.33 Hz, mark */
#define STEP_S 838860800u                /* 1562.5 Hz, space */
#define STEP_A 563714458u                /* 1050 Hz, the attention tone */
#define STEP_B 279620267u                /* 520.83 Hz, the bit clock */
#define BLOCK  200u                      /* the tone's block: 25 ms */
#define WAIT   (SAME_RATE * 5u / 2u)     /* 2.5 s after the last burst: combine what came */
#define ZCZC   0x435A435Au               /* "ZCZC" as the bits come, the first at bit 0 */
#define NNNN   0x4E4E4E4Eu

static void put(char *to, const char *s, unsigned max)
{
	unsigned i = 0;
	for (; s[i] && i < max; i++)
		to[i] = s[i];
	to[i] = 0;
}

static unsigned ones(uint32_t v)
{
	unsigned n = 0;
	for (; v; v &= v - 1u)
		n++;
	return n;
}

static int32_t mag(int32_t a, int32_t b)
{
	a = a < 0 ? -a : a;
	b = b < 0 ? -b : b;
	return a > b ? a + (b * 3 >> 3) : b + (a * 3 >> 3);
}

void SAME_Init(SameDec_t *d)
{
	uint8_t *p = (uint8_t *)d;
	for (unsigned i = 0; i < sizeof *d; i++)
		p[i] = 0;
}

/* ---- reading a header */
static bool digits(const char *s, unsigned n)
{
	for (unsigned i = 0; i < n; i++)
		if (s[i] < '0' || s[i] > '9')
			return false;
	return true;
}

static bool upper(const char *s, unsigned n)
{
	for (unsigned i = 0; i < n; i++)
		if (s[i] < 'A' || s[i] > 'Z')
			return false;
	return true;
}

static unsigned num(const char *s, unsigned n)
{
	unsigned v = 0;
	for (unsigned i = 0; i < n; i++)
		v = v * 10u + (unsigned)(s[i] - '0');
	return v;
}

bool SAME_Parse(const char *h, SameMsg_t *m)
{
	const char *p = h;
	unsigned v;

	m->n = 0;
	if (p[0] != 'Z' || p[1] != 'C' || p[2] != 'Z' || p[3] != 'C' || p[4] != '-')
		return false;
	p += 5;
	if (!upper(p, 3) || p[3] != '-' || !SAME_OrgName(p))
		return false;
	put(m->org, p, 3);
	p += 4;
	if (!upper(p, 3) || p[3] != '-')
		return false;
	put(m->event, p, 3);
	p += 4;
	for (;;) {                           /* PSSCCC, '-' between, '+' after the last */
		if (!digits(p, 6) || m->n >= SAME_AREAS)
			return false;
		m->area[m->n++] = p;
		p += 6;
		if (*p == '+')
			break;
		if (*p++ != '-')
			return false;
	}
	p++;
	if (!digits(p, 4) || p[4] != '-' || (v = num(p + 2, 2)) > 59u)
		return false;
	m->purge_min = (uint16_t)(num(p, 2) * 60u + v);
	p += 5;
	if (!digits(p, 7) || p[7] != '-')
		return false;
	m->day = (uint16_t)num(p, 3);
	m->hh = (uint8_t)num(p + 3, 2);
	m->mm = (uint8_t)num(p + 5, 2);
	if (m->day < 1u || m->day > 366u || m->hh > 23u || m->mm > 59u)
		return false;
	p += 8;
	for (unsigned i = 0; i < 8u; i++)    /* the sender: "KCLE/NWS", "WABC/FM ", letters, digits, '/' and space */
		if (!((p[i] >= 'A' && p[i] <= 'Z') || (p[i] >= '0' && p[i] <= '9') || p[i] == '/' || p[i] == ' '))
			return false;
	if (p[8] != '-' || p[9])
		return false;
	put(m->sender, p, 8);
	return true;
}

/* The bursts combined: by majority where two agree, else from one that reads by itself. The header in d->out; false: none */
static bool combine(SameDec_t *d)
{
	SameMsg_t m;
	bool ok[3];
	int first = -1;
	unsigned len = 0;

	for (unsigned k = 0; k < d->nb; k++) {
		ok[k] = SAME_Parse(d->burst[k], &m);
		if (ok[k] && first < 0)
			first = (int)k;
	}
	/* the length: two that agree, else a good one's, else the first's */
	if (d->nb >= 2 && d->blen[0] == d->blen[1])
		len = d->blen[0];
	else if (d->nb == 3 && (d->blen[0] == d->blen[2] || d->blen[1] == d->blen[2]))
		len = d->blen[2];
	else
		len = d->blen[first >= 0 ? first : 0];
	for (unsigned i = 0; i < len; i++) {
		char c[3], pick = 0;
		unsigned have = 0;
		for (unsigned k = 0; k < d->nb; k++)
			c[have++] = i < d->blen[k] ? d->burst[k][i] : 0;
		if (have >= 2 && c[0] && (c[0] == c[1] || (have == 3 && c[0] == c[2])))
			pick = c[0];
		else if (have == 3 && c[1] && c[1] == c[2])
			pick = c[1];
		else if (first >= 0 && i < d->blen[first])
			pick = d->burst[first][i];
		else
			for (unsigned k = 0; k < have && !pick; k++)
				pick = c[k];
		d->out[i] = pick ? pick : '?';
	}
	d->out[len] = 0;
	d->votes = d->nb;
	d->agree = 0;
	if (SAME_Parse(d->out, &m)) {
		for (unsigned k = 0; k < d->nb; k++) {
			unsigned i = 0;
			while (i <= len && d->burst[k][i] == d->out[i])
				i++;
			d->agree = (uint8_t)(d->agree + (i > len));
		}
		return true;
	}
	if (first < 0)
		return false;
	put(d->out, d->burst[first], SAME_HDR_MAX);
	d->agree = 1;
	return true;
}

static unsigned burst_end(SameDec_t *d)
{
	unsigned n = d->n;

	d->reading = 0;
	while (n && d->cur[n - 1u] == '?')   /* the bad bytes it ended on */
		n--;
	d->cur[n] = 0;
	d->since = 0;
	if (n < 20u)
		return 0;                        /* "ZCZC-WXR-TOR-" and little more: not one to keep */
	d->bursts++;
	if (d->nb < 3u) {
		put(d->burst[d->nb], d->cur, SAME_HDR_MAX);
		d->blen[d->nb] = (uint16_t)n;
		d->nb++;
	}
	if (d->nb < 3u)
		return 0;
	d->nb = 3;
	unsigned r = combine(d) ? SAME_HEADER : SAME_BAD;
	d->nb = 0;
	return r;
}

static unsigned byte_in(SameDec_t *d, uint8_t c)
{
	if (c < 0x20u || c > 0x7Eu) {
		c = '?';
		if (++d->bad_run >= 3u)
			return burst_end(d);
	} else
		d->bad_run = 0;
	d->cur[d->n++] = (char)c;
	if (c == '+' && !d->plus_at)
		d->plus_at = d->n;
	if ((d->plus_at && d->n - d->plus_at >= 22u) || d->n >= SAME_HDR_MAX)
		return burst_end(d);
	return 0;
}

static unsigned bit_in(SameDec_t *d, unsigned b)
{
	if (d->reading) {
		d->byte = (uint8_t)(d->byte >> 1 | b << 7);
		if (++d->nbits < 8u)
			return 0;
		d->nbits = 0;
		return byte_in(d, d->byte);
	}
	d->pre = (uint8_t)(d->pre >> 1 | (d->sr & 1u) << 7);
	d->sr = d->sr >> 1 | (uint32_t)b << 31;
	unsigned pe = ones((uint32_t)(d->pre ^ 0xABu));
	if (pe + ones(d->sr ^ ZCZC) <= 2u) {
		d->syncs++;
		d->reading = 1;
		d->nbits = 0;
		d->bad_run = 0;
		d->plus_at = 0;
		put(d->cur, "ZCZC", 4);
		d->n = 4;
		d->sr = 0;
		return 0;
	}
	if (pe + ones(d->sr ^ NNNN) <= 2u) {
		d->sr = 0;
		d->syncs++;
		if (d->eoms && d->t - d->eom_at < SAME_RATE * 6u) {   /* the same end of message, sent again */
			d->eom_at = d->t;
			return 0;
		}
		d->eoms = 1;
		d->eom_at = d->t;
		return SAME_EOM;
	}
	return 0;
}

/* the 1050 Hz tone: a block of 25 ms at a time */
static unsigned tone_block(SameDec_t *d)
{
	bool on = d->aabs >= (int32_t)(BLOCK * 6u) && mag(d->ai, d->aq) * 20 >= d->aabs * 9;
	unsigned r = 0;

	d->ai = d->aq = d->aabs = 0;
	d->an = 0;
	if (on) {
		d->tone_miss = 0;
		d->tone_gap = 0;
		if (d->tone_n < 0xFFFFu)
			d->tone_n++;
		if (!d->tone && d->tone_n >= SAME_RATE / BLOCK) {      /* a second of it */
			d->tone = true;
			r = SAME_TONE;
		}
		return r;
	}
	if (!d->tone) {
		if (++d->tone_miss >= 2u)        /* two blocks missed in a row: start again */
			d->tone_n = 0;
		return 0;
	}
	if (++d->tone_gap >= SAME_RATE / BLOCK / 2u) {             /* half a second without it */
		d->tone = false;
		d->tone_n = 0;
		return SAME_TONE_END;
	}
	return 0;
}

unsigned SAME_Feed(SameDec_t *d, const int16_t *x, unsigned n)
{
	unsigned r = 0;

	for (unsigned i = 0; i < n; i++) {
		int32_t v, p[4];
		uint32_t was;

		if (!d->t)
			d->dc = (int32_t)x[i] * 16;  /* the rest from the first sample on */
		v = (int32_t)x[i] - (d->dc >> 4);

		d->dc += ((int32_t)x[i] * 16 - d->dc) >> 9;
		v = v > 16383 ? 16383 : v < -16383 ? -16383 : v;
		p[0] = v * SIN[(d->ph_m >> 24) + 64u & 255u] >> 12;
		p[1] = v * SIN[d->ph_m >> 24] >> 12;
		p[2] = v * SIN[(d->ph_s >> 24) + 64u & 255u] >> 12;
		p[3] = v * SIN[d->ph_s >> 24] >> 12;
		d->ph_m += STEP_M;
		d->ph_s += STEP_S;
		for (unsigned k = 0; k < 4u; k++) {
			d->acc[k] += p[k] - d->hist[k][d->hi];
			d->hist[k][d->hi] = (int16_t)p[k];
		}
		if (++d->hi == SAME_WIN)
			d->hi = 0;
		{
			unsigned b = mag(d->acc[0], d->acc[1]) > mag(d->acc[2], d->acc[3]);
			if (b != d->bit) {           /* a change: the clock toward it being half way between two bits */
				int32_t err = (int32_t)(d->clk - 0x80000000u);
				d->clk -= (uint32_t)(err / 6);
				d->bit = (uint8_t)b;
			}
			was = d->clk;
			d->clk += STEP_B;
			if (d->clk < was)
				r |= bit_in(d, b);
		}
		/* the attention tone */
		d->ai += v * SIN[(d->ph_a >> 24) + 64u & 255u] >> 12;
		d->aq += v * SIN[d->ph_a >> 24] >> 12;
		d->aabs += v < 0 ? -v : v;
		d->ph_a += STEP_A;
		if (++d->an == BLOCK)
			r |= tone_block(d);
		/* bursts that came, combined once no more come */
		d->t++;
		if (d->nb && !d->reading && ++d->since >= WAIT) {
			r |= combine(d) ? SAME_HEADER : SAME_BAD;
			d->nb = 0;
		}
	}
	return r;
}

/* ---- the tables */
typedef struct { char code[4]; const char *name; } Name_t;

/* 47 CFR 11.31(e), with the National Weather Service's own (SQW, FSW, FZW, EHW, EHA) */
static const Name_t EVENTS[] = {
	{ "EAN", "EMERGENCY ACTION NOTIFICATION" }, { "NPT", "NATIONAL PERIODIC TEST" },
	{ "NIC", "NATIONAL INFORMATION CENTER" }, { "RMT", "REQUIRED MONTHLY TEST" }, { "RWT", "REQUIRED WEEKLY TEST" },
	{ "ADR", "ADMINISTRATIVE MESSAGE" }, { "AVA", "AVALANCHE WATCH" }, { "AVW", "AVALANCHE WARNING" },
	{ "BLU", "BLUE ALERT" }, { "BZW", "BLIZZARD WARNING" }, { "CAE", "CHILD ABDUCTION EMERGENCY" },
	{ "CDW", "CIVIL DANGER WARNING" }, { "CEM", "CIVIL EMERGENCY MESSAGE" }, { "CFA", "COASTAL FLOOD WATCH" },
	{ "CFW", "COASTAL FLOOD WARNING" }, { "DMO", "PRACTICE/DEMO WARNING" }, { "DSW", "DUST STORM WARNING" },
	{ "EQW", "EARTHQUAKE WARNING" }, { "EVI", "EVACUATION IMMEDIATE" }, { "EWW", "EXTREME WIND WARNING" },
	{ "FFA", "FLASH FLOOD WATCH" }, { "FFS", "FLASH FLOOD STATEMENT" }, { "FFW", "FLASH FLOOD WARNING" },
	{ "FLA", "FLOOD WATCH" }, { "FLS", "FLOOD STATEMENT" }, { "FLW", "FLOOD WARNING" }, { "FRW", "FIRE WARNING" },
	{ "HLS", "HURRICANE STATEMENT" }, { "HMW", "HAZARDOUS MATERIALS WARNING" }, { "HUA", "HURRICANE WATCH" },
	{ "HUW", "HURRICANE WARNING" }, { "HWA", "HIGH WIND WATCH" }, { "HWW", "HIGH WIND WARNING" },
	{ "LAE", "LOCAL AREA EMERGENCY" }, { "LEW", "LAW ENFORCEMENT WARNING" }, { "NMN", "NETWORK MESSAGE NOTIFICATION" },
	{ "NUW", "NUCLEAR POWER PLANT WARNING" }, { "RHW", "RADIOLOGICAL HAZARD WARNING" },
	{ "SMW", "SPECIAL MARINE WARNING" }, { "SPS", "SPECIAL WEATHER STATEMENT" }, { "SPW", "SHELTER IN PLACE WARNING" },
	{ "SSA", "STORM SURGE WATCH" }, { "SSW", "STORM SURGE WARNING" }, { "SVA", "SEVERE THUNDERSTORM WATCH" },
	{ "SVR", "SEVERE THUNDERSTORM WARNING" }, { "SVS", "SEVERE WEATHER STATEMENT" }, { "TOA", "TORNADO WATCH" },
	{ "TOE", "911 TELEPHONE OUTAGE EMERGENCY" }, { "TOR", "TORNADO WARNING" }, { "TRA", "TROPICAL STORM WATCH" },
	{ "TRW", "TROPICAL STORM WARNING" }, { "TSA", "TSUNAMI WATCH" }, { "TSW", "TSUNAMI WARNING" },
	{ "VOW", "VOLCANO WARNING" }, { "WSA", "WINTER STORM WATCH" }, { "WSW", "WINTER STORM WARNING" },
	{ "SQW", "SNOW SQUALL WARNING" }, { "FSW", "FLASH FREEZE WARNING" }, { "FZW", "FREEZE WARNING" },
	{ "EHW", "EXTREME HEAT WARNING" }, { "EHA", "EXTREME HEAT WATCH" },
};

static const Name_t ORGS[] = {
	{ "WXR", "WEATHER SERVICE" }, { "EAS", "BROADCASTER" }, { "CIV", "CIVIL AUTHORITY" },
	{ "PEP", "NATIONAL (PEP)" },     /* 15 characters at most: the alert's screen has room for that */
};

static const char *find(const Name_t *t, unsigned n, const char *code)
{
	for (unsigned i = 0; i < n; i++)
		if (t[i].code[0] == code[0] && t[i].code[1] == code[1] && t[i].code[2] == code[2])
			return t[i].name;
	return 0;
}

const char *SAME_EventName(const char *code) { return find(EVENTS, sizeof EVENTS / sizeof EVENTS[0], code); }
const char *SAME_OrgName(const char *code) { return find(ORGS, sizeof ORGS / sizeof ORGS[0], code); }

unsigned SAME_Level(const char *code)
{
	const char e = code[2];

	if (!upper(code, 3))
		return 0;
	if ((code[0] == 'E' && code[1] == 'V' && e == 'I') || (code[0] == 'E' && code[1] == 'A' && e == 'N')
	    || (code[0] == 'T' && code[1] == 'O' && e == 'R') || (code[0] == 'S' && code[1] == 'V' && e == 'R')
	    || (code[0] == 'C' && code[1] == 'E' && e == 'M'))
		return 3;                        /* evacuation immediate, the national emergency, tornado and severe storm warnings,
		                                  * a civil emergency: warnings whose code does not end in W */
	if ((code[0] == 'D' && code[1] == 'M' && e == 'O') || (code[0] == 'N' && code[1] == 'P' && e == 'T'))
		return 1;                        /* a practice and the national test: no alarm */
	if (e == 'W' || e == 'E')
		return 3;
	if (e == 'A')
		return 2;
	return 1;
}

/* the FIPS state and territory codes; 0 is the whole country */
static const char STATES[] =
	"00US01AL02AK04AZ05AR06CA08CO09CT10DE11DC12FL13GA15HI16ID17IL18IN19IA20KS21KY22LA23ME24MD25MA26MI27MN28MS29MO30MT"
	"31NE32NV33NH34NJ35NM36NY37NC38ND39OH40OK41OR42PA44RI45SC46SD47TN48TX49UT50VT51VA53WA54WV55WI56WY60AS66GU69MP72PR"
	"78VI";

const char *SAME_State(unsigned fips)
{
	static char s[3];

	for (const char *p = STATES; *p; p += 4)
		if ((unsigned)(p[0] - '0') * 10u + (unsigned)(p[1] - '0') == fips) {
			s[0] = p[2];
			s[1] = p[3];
			s[2] = 0;
			return s;
		}
	return 0;
}
