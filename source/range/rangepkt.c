/* RANGE: the packets. See rangepkt.h. */
#include "rangepkt.h"

uint16_t RP_Crc16(const uint8_t *p, unsigned n)
{
	uint16_t c = 0xFFFFu;

	while (n--) {
		c ^= (uint16_t)(*p++ << 8);
		for (unsigned i = 0; i < 8u; i++)
			c = (uint16_t)(c & 0x8000u ? (c << 1) ^ 0x1021u : c << 1);
	}
	return c;
}

void RP_Whiten(uint8_t *p)
{
	uint8_t l = 0x3C;

	for (unsigned i = 0; i < RP_LEN; i++) {
		p[i] ^= l;
		l = (uint8_t)((l << 1) ^ ((l & 0x80u) ? 0x1Du : 0u));
	}
}

static char norm(char c)
{
	if (c >= 'a' && c <= 'z')
		return (char)(c - 32);
	return c >= 0x20 && c <= 0x5F ? c : '?';
}

void RP_Call(const char *name, char out[RP_CALL + 1u])
{
	unsigned n = 0;

	while (*name == ' ')
		name++;
	for (; n < RP_CALL && name[n]; n++)
		out[n] = norm(name[n]);
	while (n && out[n - 1u] == ' ')
		n--;
	out[n] = 0;
}

uint8_t RP_CallTag(const char *call)
{
	char c[RP_CALL + 1u];
	uint8_t t = 0;

	RP_Call(call, c);
	for (unsigned i = 0, end = 0; i < RP_CALL; i++) {
		if (!end && !c[i])
			end = 1;
		t ^= (uint8_t)(end ? ' ' : c[i]);
		for (unsigned k = 0; k < 8u; k++)
			t = (uint8_t)(t & 0x80u ? (t << 1) ^ 0x07u : t << 1);
	}
	return t;
}

/* 12 characters of 6 bits (0x20 to 0x5F) into 9 bytes, the first character in the top bits */
static void pack(const char *call, uint8_t *o)
{
	char c[RP_CALL + 1u];
	uint32_t acc = 0;
	unsigned bits = 0, at = 0, i, n;

	RP_Call(call, c);
	for (n = 0; c[n]; n++)
		;
	for (i = 0; i < RP_CALL; i++) {
		acc = acc << 6 | (uint32_t)((i < n ? c[i] : ' ') - 0x20);
		bits += 6u;
		while (bits >= 8u) {
			bits -= 8u;
			o[at++] = (uint8_t)(acc >> bits);
		}
	}
}

static void unpack(const uint8_t *in, char out[RP_CALL + 1u])
{
	uint32_t acc = 0;
	unsigned bits = 0, at = 0, n = 0;

	while (n < RP_CALL) {
		if (bits < 6u) {
			acc = acc << 8 | in[at++];
			bits += 8u;
		}
		bits -= 6u;
		out[n++] = (char)(0x20u + (acc >> bits & 0x3Fu));
	}
	while (n && out[n - 1u] == ' ')
		n--;
	out[n] = 0;
}

void RP_Seal(const RangePkt_t *k, uint8_t p[RP_LEN])
{
	uint16_t c;

	p[0] = RP_MAGIC;
	p[1] = (uint8_t)(RP_VER << 4 | (k->type & 15u));
	p[2] = k->seq;
	p[3] = k->level;
	p[4] = k->info;
	pack(k->call, &p[5]);
	c = RP_Crc16(p, 14);
	p[14] = (uint8_t)(c >> 8);
	p[15] = (uint8_t)c;
	RP_Whiten(p);
}

bool RP_Open(const uint8_t in[RP_LEN], RangePkt_t *k)
{
	uint8_t p[RP_LEN];
	uint16_t c;

	for (unsigned i = 0; i < RP_LEN; i++)
		p[i] = in[i];
	RP_Whiten(p);
	c = RP_Crc16(p, 14);
	if (p[0] != RP_MAGIC || p[1] >> 4 != RP_VER || p[14] != (uint8_t)(c >> 8) || p[15] != (uint8_t)c)
		return false;
	k->type = p[1] & 15u;
	if (k->type != RP_PING && k->type != RP_ECHO)
		return false;
	k->seq = p[2];
	k->level = p[3];
	k->info = p[4];
	unpack(&p[5], k->call);
	return k->call[0] != 0;
}

uint8_t RP_LevelOf(unsigned raw)
{
	unsigned l = raw / 2u;

	return (uint8_t)(l < 1u ? 1u : l > 255u ? 255u : l);
}

int RP_Dbm(uint8_t level) { return (int)level - 160; }

char *RP_PutInt(char *o, int v)
{
	char t[12];
	unsigned n = 0, u = v < 0 ? (unsigned)-v : (unsigned)v;

	if (v < 0)
		*o++ = '-';
	do {
		t[n++] = (char)('0' + u % 10u);
		u /= 10u;
	} while (u);
	while (n)
		*o++ = t[--n];
	*o = 0;
	return o;
}

char *RP_SUnits(int dbm, char *out)
{
	char *o = out;
	int s;

	*o++ = 'S';
	if (dbm >= -93) {
		*o++ = '9';
		*o = 0;
		if (dbm > -93) {
			*o++ = '+';
			o = RP_PutInt(o, dbm + 93);
		}
		return o;
	}
	s = (dbm + 147) / 6;                 /* S1 is -141 dBm, S8 -99 */
	if (dbm + 147 < 0)
		s = 0;
	*o++ = (char)('0' + (s > 8 ? 8 : s));
	*o = 0;
	return o;
}

/* store/name.c's words: the first of the two from the first half, the second from the other */
static const char WORDS[] = "BLUEGOLDCOLDFASTWILDCALMKINDLAZYBOLDPINKGRAYIRONWARMTINYLOUDEPIC"
                            "WOLFBEARHAWKLYNXFROGCRABDEERSEALCROWLIONGOATDUCKHAREMOTHTOADSWAN";

static bool word_in(const char *s, const char *list)
{
	for (unsigned w = 0; w < 16u; w++) {
		unsigned i = 0;
		while (i < 4u && s[i] == list[4u * w + i])
			i++;
		if (i == 4u)
			return true;
	}
	return false;
}

bool RP_NameUnset(const char *name)
{
	char c[RP_CALL + 1u];
	const char *d = "UV5R-MINI";
	unsigned i;

	RP_Call(name, c);
	if (!c[0])
		return true;
	for (i = 0; c[i] && c[i] == d[i]; i++)
		;
	if (!c[i] && !d[i])
		return true;
	for (i = 0; c[i]; i++)
		;
	return i == 12u && c[4] == ' ' && c[9] == ' ' && word_in(c, WORDS) && word_in(c + 5, WORDS + 64) &&
	       c[10] >= '1' && c[10] <= '9' && c[11] >= '0' && c[11] <= '9';
}
