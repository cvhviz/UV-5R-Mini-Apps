/* LOGBOOK: the record, the entries, dupes and the clock (logcore.h). No radio headers: logbook_host.c tests it on a PC. */
#include "logcore.h"

/* the system's free-text characters (ui/textentry.c ALL_FREE), in its order: code 1 is the space */
const char LB_CHARS[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,-/?!'+#*()=:;@&%\"<>$_";
#define LB_NCHARS 60u
_Static_assert(sizeof LB_CHARS == LB_NCHARS + 1u, "60 characters and the end fit in 6 bits");

static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static void touch(uint8_t *rec) { wr32(rec, rd32(rec) + 1u); }

/* ------------------------------------------------------------------ the record */
static uint32_t size_at(const uint8_t *p) { return rd32(p + 4) & LB_HAS_NAME ? LB_NAMED : LB_ENTRY; }

/* where entry i starts; i == count: where the next goes */
static uint32_t at(const uint8_t *rec, unsigned i)
{
	uint32_t o = LB_HEAD;

	while (i--)
		o += size_at(rec + o);
	return o;
}

void LB_Init(uint8_t *rec)
{
	for (unsigned i = 0; i < LB_HEAD; i++)
		rec[i] = 0;
	rec[5] = LB_FORMAT;
}

unsigned LB_Count(const uint8_t *rec) { return rec[4]; }
uint32_t LB_Gen(const uint8_t *rec) { return rd32(rec); }
uint32_t LB_Last(const uint8_t *rec) { return rd32(rec + 8); }
void     LB_SetLast(uint8_t *rec, uint32_t t) { wr32(rec + 8, t); }
uint32_t LB_Bytes(const uint8_t *rec) { return at(rec, rec[4]); }

unsigned LB_Room(const uint8_t *rec, uint32_t cap)
{
	uint32_t used = LB_Bytes(rec);
	return used < cap ? (unsigned)((cap - used) / LB_NAMED) : 0;
}

bool LB_Fits(const uint8_t *rec, uint32_t cap, bool named)
{
	return rec[4] < LB_LIMIT && LB_Bytes(rec) + (named ? LB_NAMED : LB_ENTRY) <= cap;
}

/* each entry's size read only where the bytes are there: a damaged count cannot run past len */
bool LB_Valid(const uint8_t *rec, uint32_t len, uint32_t cap)
{
	uint32_t o = LB_HEAD;

	if (len < LB_HEAD || len > cap || rec[5] != LB_FORMAT || rec[6] || rec[7] || rec[4] > LB_LIMIT)
		return false;
	for (unsigned i = 0; i < rec[4]; i++) {
		if (o + LB_ENTRY > len || (rd32(rec + o + 4) & 0x80000000u))
			return false;
		o += size_at(rec + o);
	}
	return o <= len;
}

int LB_Migrate(uint8_t *rec, uint32_t len, uint32_t cap)
{
	unsigned n = rec[4];
	uint32_t last = 0;

	if (len < LB_HEAD_1 || rec[5] != LB_FORMAT_1 || LB_HEAD_1 + LB_ENTRY * n > len)
		return 0;
	if (LB_HEAD + LB_ENTRY * n > cap)
		return -1;
	for (uint32_t k = LB_ENTRY * n; k-- > 0; )      /* 4 bytes on, from the end */
		rec[LB_HEAD + k] = rec[LB_HEAD_1 + k];
	for (unsigned i = 0; i < n; i++) {
		uint8_t *e = rec + LB_HEAD + LB_ENTRY * i;
		wr32(e + 4, rd32(e + 4) & 0x3FFFFFFFu);      /* no name; 1.0 wrote these bits 0 */
		if (rd32(e) > last)
			last = rd32(e);
	}
	rec[5] = LB_FORMAT;
	rec[6] = rec[7] = 0;
	wr32(rec + 8, last);
	touch(rec);
	return 1;
}

bool LB_Get(const uint8_t *rec, unsigned i, LbEntry_t *e)
{
	if (i >= rec[4])
		return false;
	LB_Unpack(rec + at(rec, i), e);
	return true;
}

bool LB_Add(uint8_t *rec, uint32_t cap, const LbEntry_t *e)
{
	if (!LB_Fits(rec, cap, e->name[0] != 0))
		return false;
	LB_Pack(rec + LB_Bytes(rec), e);
	rec[4]++;
	touch(rec);
	return true;
}

bool LB_Delete(uint8_t *rec, unsigned i)
{
	uint32_t o, k, end;

	if (i >= rec[4])
		return false;
	o = at(rec, i);
	k = size_at(rec + o);
	end = LB_Bytes(rec);
	for (uint32_t p = o; p + k < end; p++)
		rec[p] = rec[p + k];
	rec[4]--;
	touch(rec);
	return true;
}

/* 6-bit characters, packed from the low bit of the first byte */
static void put6(uint8_t *at, const char *s, unsigned n)
{
	uint32_t acc = 0;
	unsigned bits = 0, k = 0, end = 0;

	for (unsigned i = 0; i < n; i++) {
		uint8_t c = 0;
		if (!end && !s[i])
			end = 1;
		else if (!end)
			c = LB_Code(s[i]);
		acc |= (uint32_t)c << bits;
		bits += 6u;
		while (bits >= 8u) {
			at[k++] = (uint8_t)acc;
			acc >>= 8;
			bits -= 8u;
		}
	}
	if (bits)
		at[k] = (uint8_t)acc;
}

static void get6(const uint8_t *at, char *s, unsigned n)
{
	uint32_t acc = 0;
	unsigned bits = 0, k = 0, len = 0;

	for (unsigned i = 0; i < n; i++) {
		uint8_t c;
		if (bits < 6u) {
			acc |= (uint32_t)at[k++] << bits;
			bits += 8u;
		}
		c = (uint8_t)(acc & 63u);
		acc >>= 6;
		bits -= 6u;
		if (!c || c > LB_NCHARS)
			break;
		s[len++] = LB_CHARS[c - 1u];
	}
	s[len] = 0;
}

uint32_t LB_Pack(uint8_t *out, const LbEntry_t *e)
{
	uint32_t rst = (uint32_t)(e->rst_s & 0xFFFu) | (uint32_t)(e->rst_r & 0xFFFu) << 12;
	bool named = e->name[0] != 0;

	wr32(out, e->time);
	wr32(out + 4, (e->freq & 0x07FFFFFFu) | (uint32_t)(e->mode & 7u) << 27 | (named ? LB_HAS_NAME : 0));
	out[8] = (uint8_t)rst;
	out[9] = (uint8_t)(rst >> 8);
	out[10] = (uint8_t)(rst >> 16);
	for (unsigned i = 11; i < LB_ENTRY; i++)
		out[i] = 0;
	put6(out + 11, e->call, LB_CALL);
	put6(out + 20, e->note, LB_NOTE);
	if (!named)
		return LB_ENTRY;
	for (unsigned i = LB_ENTRY; i < LB_NAMED; i++)
		out[i] = 0;
	put6(out + LB_ENTRY, e->name, LB_NAME);
	return LB_NAMED;
}

uint32_t LB_Unpack(const uint8_t *in, LbEntry_t *e)
{
	uint32_t f = rd32(in + 4), rst = in[8] | (uint32_t)in[9] << 8 | (uint32_t)in[10] << 16;

	e->time = rd32(in);
	e->freq = f & 0x07FFFFFFu;
	e->mode = (uint8_t)(f >> 27 & 7u);
	if (e->mode >= LB_MODES)
		e->mode = LB_FM;
	e->rst_s = (uint16_t)(rst & 0xFFFu);
	e->rst_r = (uint16_t)(rst >> 12 & 0xFFFu);
	get6(in + 11, e->call, LB_CALL);
	get6(in + 20, e->note, LB_NOTE);
	e->name[0] = 0;
	if (!(f & LB_HAS_NAME))
		return LB_ENTRY;
	get6(in + LB_ENTRY, e->name, LB_NAME);
	return LB_NAMED;
}

/* ------------------------------------------------------------------ characters */
uint8_t LB_Code(char c)
{
	for (unsigned i = 0; i < LB_NCHARS; i++)
		if (LB_CHARS[i] == c)
			return (uint8_t)(i + 1u);
	return c ? LB_Code('?') : 0;
}

bool LB_CallOk(const char *call)
{
	unsigned n = 0, signs = 0;

	for (; call[n]; n++) {
		char c = call[n];
		if (c == '/')
			signs++;
		else if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')))
			return false;
	}
	return n >= 1u && n <= LB_CALL && signs < n;
}

bool LB_NameOk(const char *name)
{
	unsigned n = 0;

	for (; name[n]; n++) {
		char c = name[n];
		if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' || c == '-'))
			return false;
	}
	return n <= LB_NAME;
}

/* ------------------------------------------------------------------ bands and dupes */
static const struct { uint32_t lo, hi; const char *name; } BANDS[] = {
	{ 180000u, 200000u, "160M" }, { 350000u, 400000u, "80M" }, { 530000u, 540700u, "60M" },
	{ 700000u, 730000u, "40M" }, { 1010000u, 1015000u, "30M" }, { 1400000u, 1435000u, "20M" },
	{ 1806800u, 1816800u, "17M" }, { 2100000u, 2145000u, "15M" }, { 2489000u, 2499000u, "12M" },
	{ 2800000u, 2970000u, "10M" }, { 5000000u, 5400000u, "6M" }, { 7000000u, 7100000u, "4M" },
	{ 14400000u, 14800000u, "2M" }, { 21900000u, 22500000u, "1.25M" }, { 42000000u, 45000000u, "70CM" },
	{ 90200000u, 92800000u, "33CM" }, { 124000000u, 130000000u, "23CM" },
};
#define NBANDS (sizeof BANDS / sizeof BANDS[0])

int LB_Band(uint32_t freq)
{
	for (unsigned i = 0; i < NBANDS; i++)
		if (freq >= BANDS[i].lo && freq <= BANDS[i].hi)
			return (int)i;
	return 1000 + (int)(freq / 100000u);    /* outside them: the same MHz */
}

const char *LB_BandName(uint32_t freq)
{
	int b = LB_Band(freq);
	return b < (int)NBANDS ? BANDS[b].name : "";
}

static bool same(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}

int LB_Dupe(const uint8_t *rec, unsigned before, const char *call, uint32_t freq, uint32_t time)
{
	LbEntry_t e;
	int band = LB_Band(freq), found = -1;
	uint32_t o = LB_HEAD;

	for (unsigned i = 0; i < before && i < rec[4]; i++) {   /* the newest of them is the one named */
		o += LB_Unpack(rec + o, &e);
		if (!same(e.call, call) || LB_Band(e.freq) != band)
			continue;
		if (!time || !e.time || (time >= e.time ? time - e.time : e.time - time) < LB_DAY)
			found = (int)i;
	}
	return found;
}

bool LB_NameOf(const uint8_t *rec, unsigned before, const char *call, char *name)
{
	LbEntry_t e;
	uint32_t o = LB_HEAD;
	bool found = false;

	for (unsigned i = 0; i < before && i < rec[4]; i++) {
		o += LB_Unpack(rec + o, &e);
		if (e.name[0] && same(e.call, call)) {
			LB_Put(name, e.name);
			found = true;
		}
	}
	return found;
}

/* ------------------------------------------------------------------ the clock */
uint32_t LB_Now(LbClock_t *c, uint32_t up)
{
	uint32_t ms;

	if (!c->unix)
		return 0;
	ms = up - c->up;
	if (ms >= 3600000u) {                /* whole seconds into the base: the ms count wraps after 49 days */
		uint32_t s = ms / 1000u;
		c->unix += s;
		c->up += s * 1000u;
		ms -= s * 1000u;
	}
	return c->unix + ms / 1000u;
}

void LB_Set(LbClock_t *c, uint32_t unix, uint32_t up)
{
	c->unix = unix;
	c->up = up;
}

static bool leap(unsigned y) { return (y % 4u == 0 && y % 100u != 0) || y % 400u == 0; }
static unsigned month_days(unsigned y, unsigned m)
{
	static const uint8_t D[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	return m == 2u && leap(y) ? 29u : D[m - 1u];
}

uint32_t LB_Unix(const LbDate_t *d)
{
	uint32_t days = 0;

	if (d->y < 2020u || d->y > 2099u || d->mo < 1u || d->mo > 12u || d->d < 1u || d->d > month_days(d->y, d->mo) ||
	    d->h > 23u || d->mi > 59u || d->s > 59u)
		return 0;
	for (unsigned y = 1970; y < d->y; y++)
		days += leap(y) ? 366u : 365u;
	for (unsigned m = 1; m < d->mo; m++)
		days += month_days(d->y, m);
	days += d->d - 1u;
	return days * LB_DAY + d->h * 3600u + d->mi * 60u + d->s;
}

void LB_Date(uint32_t unix, LbDate_t *d)
{
	uint32_t days = unix / LB_DAY, rest = unix % LB_DAY;
	unsigned y = 1970, m = 1;

	while (days >= (leap(y) ? 366u : 365u))
		days -= leap(y) ? 366u : 365u, y++;
	while (days >= month_days(y, m))
		days -= month_days(y, m), m++;
	d->y = (uint16_t)y;
	d->mo = (uint8_t)m;
	d->d = (uint8_t)(days + 1u);
	d->h = (uint8_t)(rest / 3600u);
	d->mi = (uint8_t)(rest / 60u % 60u);
	d->s = (uint8_t)(rest % 60u);
}

/* ------------------------------------------------------------------ text */
char *LB_Put(char *o, const char *s)
{
	while (*s)
		*o++ = *s++;
	*o = 0;
	return o;
}

char *LB_Uint(char *o, uint32_t v)
{
	char t[11];
	unsigned n = 0;

	do
		t[n++] = (char)('0' + v % 10u);
	while ((v /= 10u) != 0);
	while (n)
		*o++ = t[--n];
	*o = 0;
	return o;
}

static char *two(char *o, unsigned v)
{
	*o++ = (char)('0' + v / 10u % 10u);
	*o++ = (char)('0' + v % 10u);
	*o = 0;
	return o;
}

char *LB_Mhz(char *o, uint32_t freq)
{
	uint32_t frac = freq % 100000u;

	o = LB_Uint(o, freq / 100000u);
	*o++ = '.';
	for (uint32_t d = 10000u; d; d /= 10u)
		*o++ = (char)('0' + frac / d % 10u);
	*o = 0;
	return o;
}

const char *LB_ModeName(unsigned mode)
{
	static const char *const N[LB_MODES] = { "FM", "NFM", "AM", "USB" };
	return mode < LB_MODES ? N[mode] : "FM";
}

char *LB_Stamp(char *o, uint32_t unix)
{
	LbDate_t d;

	if (!unix)
		return LB_Put(o, "NO TIME");
	LB_Date(unix, &d);
	o = LB_Uint(o, d.y);
	*o++ = '-';
	o = two(o, d.mo);
	*o++ = '-';
	o = two(o, d.d);
	*o++ = ' ';
	return LB_Hm(o, unix);
}

char *LB_Hm(char *o, uint32_t unix)
{
	if (!unix)
		return LB_Put(o, "--:--");
	o = two(o, unix % LB_DAY / 3600u);
	*o++ = ':';
	return two(o, unix % 3600u / 60u);
}

char *LB_Ymd(char *o, uint32_t unix)
{
	LbDate_t d;

	if (!unix)
		return LB_Put(o, "");
	LB_Date(unix, &d);
	o = LB_Uint(o, d.y);
	o = two(o, d.mo);
	return two(o, d.d);
}

char *LB_Line(char *o, unsigned n, const LbEntry_t *e)
{
	o = LB_Uint(LB_Put(o, "@log "), n);
	o = LB_Uint(LB_Put(o, " "), e->time);
	o = LB_Put(LB_Put(o, " "), e->call[0] ? e->call : "?");
	o = LB_Uint(LB_Put(o, " "), e->freq * 10u);
	o = LB_Put(LB_Put(o, " "), LB_ModeName(e->mode));
	o = LB_Uint(LB_Put(o, " "), e->rst_s);
	o = LB_Uint(LB_Put(o, " "), e->rst_r);
	o = LB_Put(LB_Put(o, " "), e->name);           /* "name|note", the bar always there: neither can hold one */
	return LB_Put(LB_Put(o, "|"), e->note);
}

bool LB_Number(const char **s, uint32_t *v)
{
	const char *p = *s;
	uint32_t n = 0;

	while (*p == ' ')
		p++;
	if (*p < '0' || *p > '9')
		return false;
	for (; *p >= '0' && *p <= '9'; p++) {
		if (n > 429496729u || (n == 429496729u && *p > '5'))
			return false;
		n = n * 10u + (uint32_t)(*p - '0');
	}
	*s = p;
	*v = n;
	return true;
}

uint16_t LB_Rst(const char *s)
{
	unsigned n = 0, v = 0;

	for (; s[n]; n++) {
		if (s[n] < '1' || s[n] > '9')
			return 0;
		v = v * 10u + (unsigned)(s[n] - '0');
	}
	if ((n != 2u && n != 3u) || s[0] > '5')
		return 0;
	return (uint16_t)v;
}

char *LB_RstText(char *o, uint16_t v)
{
	return v ? LB_Uint(o, v) : LB_Put(o, "-");
}
