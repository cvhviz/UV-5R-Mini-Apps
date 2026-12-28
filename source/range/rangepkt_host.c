/* RANGE's packets on the PC: sealed and opened again, the CRC, a damaged packet refused, the sequence, level and tag
 * fields, the call sign, the S units and the radio names that are no call sign. Run by rangepkt_host.py. */
#include <stdio.h>
#include <string.h>
#include "rangepkt.h"

static int bad, done;

static void check(int ok, const char *what)
{
	done++;
	if (!ok)
		bad++;
	printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}

static RangePkt_t make(uint8_t type, uint8_t seq, uint8_t level, uint8_t info, const char *call)
{
	RangePkt_t k;

	memset(&k, 0, sizeof k);
	k.type = type;
	k.seq = seq;
	k.level = level;
	k.info = info;
	strncpy(k.call, call, RP_CALL);
	return k;
}

int main(void)
{
	uint8_t p[RP_LEN], q[RP_LEN];
	RangePkt_t k, o;
	char b[32];
	unsigned refused = 0, flips = 0;

	/* the CRC: CRC-16/CCITT-FALSE's check value */
	check(RP_Crc16((const uint8_t *)"123456789", 9) == 0x29B1, "CRC-16/CCITT-FALSE of \"123456789\" is 29B1");

	/* a ping, sealed and opened */
	k = make(RP_PING, 37, 0, 5, "W1AW");
	RP_Seal(&k, p);
	check(RP_Open(p, &o), "a ping opens");
	check(o.type == RP_PING && o.seq == 37 && o.level == 0 && o.info == 5, "ping: type, sequence 37, no level, every 5 s");
	check(strcmp(o.call, "W1AW") == 0, "ping: the call sign W1AW");

	/* whitened: the bytes on the air are not the plain ones */
	memcpy(q, p, RP_LEN);
	RP_Whiten(q);
	check(q[0] == RP_MAGIC && p[0] != RP_MAGIC && q[1] == (RP_VER << 4 | RP_PING), "whitened on the air; the plain packet starts 0x52, version 1, type 1");

	/* an echo: the ping's sequence, the level it was heard at, the LEAD's tag */
	k = make(RP_ECHO, 37, RP_LevelOf(2 * (160 - 87)), RP_CallTag("W1AW"), "KD2ABC/P");
	RP_Seal(&k, p);
	check(RP_Open(p, &o) && o.type == RP_ECHO, "an echo opens");
	check(o.seq == 37, "echo: the ping's sequence");
	check(RP_Dbm(o.level) == -87, "echo: the level -87 dBm");
	check(o.info == RP_CallTag("W1AW") && o.info != RP_CallTag("W1AX"), "echo: the LEAD's tag, not another's");
	check(strcmp(o.call, "KD2ABC/P") == 0, "echo: the call sign KD2ABC/P");

	/* every bit flipped, one at a time: refused */
	for (unsigned i = 0; i < RP_LEN * 8u; i++) {
		memcpy(q, p, RP_LEN);
		q[i / 8u] ^= (uint8_t)(1u << (i % 8u));
		flips++;
		if (!RP_Open(q, &o))
			refused++;
	}
	snprintf(b, sizeof b, "%u of %u", refused, flips);
	check(refused == flips, "a packet with one bit changed is refused (any bit)");
	printf("      %s\n", b);
	memcpy(q, p, RP_LEN);
	q[3] ^= 0x10;
	q[2] ^= 0x01;
	check(!RP_Open(q, &o), "the sequence and level changed together: refused");
	memset(q, 0, sizeof q);
	check(!RP_Open(q, &o), "all zeros: refused");
	memset(q, 0xFF, sizeof q);
	check(!RP_Open(q, &o), "all ones: refused");

	/* another sync's packet: TEXT's 5RM magic (0xB5) in the plain bytes with a right CRC is still not ours */
	{
		uint8_t t[RP_LEN];
		uint16_t c;
		memset(t, 0, sizeof t);
		t[0] = 0xB5;
		t[1] = 0x11;
		c = RP_Crc16(t, 14);
		t[14] = (uint8_t)(c >> 8);
		t[15] = (uint8_t)c;
		RP_Whiten(t);
		check(!RP_Open(t, &o), "a packet with another magic: refused");
	}
	/* an unknown type, CRC right: refused */
	{
		uint8_t t[RP_LEN];
		uint16_t c;
		k = make(RP_PING, 1, 0, 2, "W1AW");
		RP_Seal(&k, t);
		RP_Whiten(t);
		t[1] = (uint8_t)(RP_VER << 4 | 7u);
		c = RP_Crc16(t, 14);
		t[14] = (uint8_t)(c >> 8);
		t[15] = (uint8_t)c;
		RP_Whiten(t);
		check(!RP_Open(t, &o), "type 7: refused");
	}

	/* sequence and level ranges */
	{
		int ok = 1;
		for (unsigned s = 0; s < 256u; s++) {
			k = make(RP_ECHO, (uint8_t)s, (uint8_t)(255u - s), (uint8_t)(s * 7u), "N0CALL");
			RP_Seal(&k, p);
			if (!RP_Open(p, &o) || o.seq != s || o.level != 255u - s || o.info != (uint8_t)(s * 7u))
				ok = 0;
		}
		check(ok, "every sequence 0 to 255, levels 255 to 0 and tags survive");
	}
	check(RP_LevelOf(0) == 1 && RP_LevelOf(2 * 160) == 160 && RP_LevelOf(1000) == 255, "raw RSSI to a level: 1 at least, 0 dBm is 160, 255 at most");
	check(RP_Dbm(RP_LevelOf(2 * (160 - 121))) == -121, "raw RSSI of -121 dBm comes back as -121");

	/* the call sign: 12 characters, capitals, spaces inside kept, the rest refused or replaced */
	k = make(RP_PING, 2, 0, 10, "ab1cde-12/MM");
	RP_Seal(&k, p);
	check(RP_Open(p, &o) && strcmp(o.call, "AB1CDE-12/MM") == 0, "12 characters, small letters as capitals");
	printf("      %s\n", o.call);
	RP_Call("  VE3XYZ   ", b);
	check(strcmp(b, "VE3XYZ") == 0, "spaces around it are dropped");
	RP_Call("VE3{XYZ}TOOLONGNAME", b);
	check(strcmp(b, "VE3?XYZ?TOOL") == 0, "what 6 bits cannot carry is '?', cut at 12");
	k = make(RP_PING, 2, 0, 10, "");
	RP_Seal(&k, p);
	check(!RP_Open(p, &o), "a packet without a call sign: refused");

	/* S units: S9 at -93 dBm, 6 dB a unit */
	{
		static const struct { int dbm; const char *s; } T[] = {
			{ -93, "S9" }, { -80, "S9+13" }, { -99, "S8" }, { -94, "S8" }, { -100, "S7" }, { -121, "S4" },
			{ -141, "S1" }, { -142, "S0" }, { -150, "S0" }, { -40, "S9+53" },
		};
		int ok = 1;
		for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) {
			RP_SUnits(T[i].dbm, b);
			if (strcmp(b, T[i].s)) {
				printf("      %d dBm: %s, not %s\n", T[i].dbm, b, T[i].s);
				ok = 0;
			}
		}
		check(ok, "S units: -93 S9, -80 S9+13, -99 S8, -121 S4, -141 S1, -142 S0");
	}

	/* names that are no call sign */
	check(RP_NameUnset(""), "an empty name is not a call sign");
	check(RP_NameUnset("UV5R-MINI"), "UV5R-MINI is not a call sign");
	check(RP_NameUnset("BLUE WOLF 37") && RP_NameUnset("EPIC SWAN 90") && RP_NameUnset("wild moth 12"), "a made-up name (BLUE WOLF 37) is not");
	check(!RP_NameUnset("W1AW") && !RP_NameUnset("BLUE WOLF") && !RP_NameUnset("BLUE WOLF 07") && !RP_NameUnset("A45"),
	      "W1AW, BLUE WOLF, BLUE WOLF 07 and A45 are");

	printf("%s: %d of %d\n", bad ? "FAILED" : "rangepkt_host: all passed", done - bad, done);
	return bad ? 1 : 0;
}
