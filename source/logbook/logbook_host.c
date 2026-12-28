/* LOGBOOK's record, migration, dupes and clock on a PC (logcore.c, the same file the app builds). logbook_host.py builds
 * and runs it:
 *   python3 logbook_host.py
 * or by hand: cc -std=c11 -Wall -Wextra -Werror logbook_host.c logcore.c -o logbook_host && ./logbook_host */
#include <stdio.h>
#include <string.h>
#include "logcore.h"

static int bad, good;
#define CHECK(c, ...) do { if (c) good++; else { bad++; printf("FAIL  line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define CAP 4076u

static LbEntry_t entry(const char *call, uint32_t freq, uint8_t mode, uint32_t time, const char *note)
{
	LbEntry_t e;
	memset(&e, 0, sizeof e);
	strcpy(e.call, call);
	strcpy(e.note, note);
	e.freq = freq;
	e.mode = mode;
	e.time = time;
	e.rst_s = 59;
	e.rst_r = 57;
	return e;
}

static LbEntry_t named(const char *call, const char *name, uint32_t time)
{
	LbEntry_t e = entry(call, 14552000u, LB_FM, time, "");
	strcpy(e.name, name);
	return e;
}

static bool same(const LbEntry_t *a, const LbEntry_t *b)
{
	return a->time == b->time && a->freq == b->freq && a->mode == b->mode && a->rst_s == b->rst_s && a->rst_r == b->rst_r &&
	       !strcmp(a->call, b->call) && !strcmp(a->note, b->note) && !strcmp(a->name, b->name);
}

static void same_entry(const LbEntry_t *a, const LbEntry_t *b, const char *what)
{
	CHECK(same(a, b), "%s: %u %u %u %u %u '%s' '%s' '%s' / %u %u %u %u %u '%s' '%s' '%s'", what, a->time, a->freq, a->mode,
	      a->rst_s, a->rst_r, a->call, a->note, a->name, b->time, b->freq, b->mode, b->rst_s, b->rst_r, b->call, b->note, b->name);
}

/* LOGBOOK 1.0's packing of one entry, written out here from its source (1.0/logcore.c) so the test does not lean on
 * the new code: the same 32 bytes, bits 30-31 of the frequency word 0 */
static const char CH10[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,-/?!'+#*()=:;@&%\"<>$_";
static void put6_10(uint8_t *at, const char *s, unsigned n)
{
	uint32_t acc = 0;
	unsigned bits = 0, k = 0, end = 0;
	for (unsigned i = 0; i < n; i++) {
		uint8_t c = 0;
		if (!end && !s[i])
			end = 1;
		else if (!end)
			c = (uint8_t)(strchr(CH10, s[i]) - CH10 + 1);
		acc |= (uint32_t)c << bits;
		for (bits += 6u; bits >= 8u; bits -= 8u, acc >>= 8)
			at[k++] = (uint8_t)acc;
	}
	if (bits)
		at[k] = (uint8_t)acc;
}
static void pack10(uint8_t *o, const LbEntry_t *e)
{
	uint32_t f = (e->freq & 0x07FFFFFFu) | (uint32_t)e->mode << 27, r = e->rst_s | (uint32_t)e->rst_r << 12;
	memset(o, 0, 32);
	o[0] = (uint8_t)e->time; o[1] = (uint8_t)(e->time >> 8); o[2] = (uint8_t)(e->time >> 16); o[3] = (uint8_t)(e->time >> 24);
	o[4] = (uint8_t)f; o[5] = (uint8_t)(f >> 8); o[6] = (uint8_t)(f >> 16); o[7] = (uint8_t)(f >> 24);
	o[8] = (uint8_t)r; o[9] = (uint8_t)(r >> 8); o[10] = (uint8_t)(r >> 16);
	put6_10(o + 11, e->call, 12);
	put6_10(o + 20, e->note, 16);
}
/* a 1.0 record of n entries (head: gen, count, format 1, 0 0); its length */
static uint32_t record10(uint8_t *rec, unsigned n, LbEntry_t *kept)
{
	memset(rec, 0xA5, CAP);
	memset(rec, 0, 8);
	rec[0] = 9;
	rec[4] = (uint8_t)n;
	rec[5] = 1;
	for (unsigned i = 0; i < n; i++) {
		char call[13], note[17];
		snprintf(call, sizeof call, "W%uAB/P", i);
		note[0] = 0;
		if (i % 3)
			snprintf(note, sizeof note, "NOTE %u", i);
		kept[i] = entry(call, 14400000u + i * 100u, (uint8_t)(i % 4u), i == 5 ? 0 : 1800000000u + i * 60u, note);
		pack10(rec + 8 + 32 * i, &kept[i]);
	}
	return 8 + 32 * n;
}

static void test_pack(void)
{
	uint8_t b[LB_NAMED + 4];
	LbEntry_t e = entry("VP2E/W1ABC/P", 129999999u, LB_USB, LB_T_MAX, "QRP 5W \"LNG\" <>$"), f;

	e.rst_s = 599;
	e.rst_r = 4095;
	memset(b, 0xEE, sizeof b);
	CHECK(LB_Pack(b, &e) == 32 && b[32] == 0xEE, "no name: 32 bytes, nothing after them");
	CHECK(LB_Unpack(b, &f) == 32, "and 32 read");
	same_entry(&e, &f, "12-character call, 16-character note, every field at its widest");
	strcpy(e.name, "JOHN Q. SMI-");
	CHECK(LB_Pack(b, &e) == 41 && b[41] == 0xEE, "a name: 41 bytes");
	CHECK(LB_Unpack(b, &f) == 41, "and 41 read");
	same_entry(&e, &f, "with a 12-character name");
	CHECK(((uint32_t)b[7] << 24 & 0x80000000u) == 0, "bit 31 stays 0");

	e = entry("K1A", 14552000u, LB_NFM, 0, "");
	e.rst_s = e.rst_r = 0;
	LB_Pack(b, &e);
	LB_Unpack(b, &f);
	same_entry(&e, &f, "short call, no note, no time, no reports");

	e = entry("N0CALL", 44600000u, LB_AM, 1798000000u, "a|c~");      /* not in the set: '?' */
	strcpy(e.name, "B|B");
	LB_Pack(b, &e);
	LB_Unpack(b, &f);
	CHECK(!strcmp(f.note, "????") && !strcmp(f.name, "B?B"), "characters outside the set, | among them, come back as ?: '%s' '%s'", f.note, f.name);

	for (unsigned i = 0; i < sizeof LB_CHARS - 1u; i += 16) {
		char note[17] = { 0 };
		for (unsigned k = 0; k < 16 && i + k < sizeof LB_CHARS - 1u; k++)
			note[k] = LB_CHARS[i + k];
		e = entry("W1AW", 14400000u, LB_FM, 1, note);
		LB_Pack(b, &e);
		LB_Unpack(b, &f);
		same_entry(&e, &f, note);
	}
	/* no 6-bit code reads back as '|': every byte value in every place of a name and a note */
	{
		unsigned bars = 0;
		for (unsigned v = 0; v < 256; v++) {
			memset(b, (int)v, sizeof b);
			b[7] = (uint8_t)((b[7] & 0x3F) | 0x40);           /* a name, so it is read too */
			LB_Unpack(b, &f);
			bars += strchr(f.note, '|') != 0 || strchr(f.name, '|') != 0 || strchr(f.call, '|') != 0;
		}
		CHECK(!bars && !strchr(LB_CHARS, '|') && LB_Code('|') == LB_Code('?'), "no stored text can hold |");
	}
}

static void test_full(void)
{
	static uint8_t rec[CAP];
	LbEntry_t e, f;
	char call[13];
	unsigned n = 0;

	LB_Init(rec);
	CHECK(LB_Count(rec) == 0 && LB_Bytes(rec) == 12 && LB_Valid(rec, 12, CAP) && LB_Last(rec) == 0, "an empty record is 12 bytes and valid");
	CHECK(LB_Room(rec, CAP) == 99, "room for 99 with names: %u", LB_Room(rec, CAP));
	while (1) {
		snprintf(call, sizeof call, "W%uAB", n);
		e = entry(call, 14400000u + n * 100u, (uint8_t)(n % 4u), 1800000000u + n * 60u, "N");
		if (!LB_Add(rec, CAP, &e))
			break;
		n++;
	}
	CHECK(n == 127 && LB_Bytes(rec) == 4076, "without names 127 fit, 4076 bytes: %u %u", n, LB_Bytes(rec));
	CHECK(LB_Gen(rec) == 127 && LB_Count(rec) == 127, "nothing changed by the 128th: %u", LB_Gen(rec));
	CHECK(!LB_Fits(rec, CAP, false) && LB_Room(rec, CAP) == 0, "full");
	CHECK(LB_Valid(rec, 4076, CAP) && !LB_Valid(rec, 4075, CAP), "valid as saved, not when short");
	LB_Get(rec, 126, &f);
	CHECK(!strcmp(f.call, "W126AB") && f.mode == 126 % 4, "the newest: %s", f.call);

	LB_Init(rec);
	for (n = 0; ; n++) {
		snprintf(call, sizeof call, "K%uN", n);
		e = named(call, "A NAME", 1800000000u + n);
		if (!LB_Add(rec, CAP, &e))
			break;
	}
	CHECK(n == 99 && LB_Bytes(rec) == 12 + 99 * 41, "with names 99 fit: %u", n);
	CHECK(LB_Fits(rec, CAP, false) == (CAP - LB_Bytes(rec) >= 32), "one without a name fits if 32 bytes are left: %u left", CAP - LB_Bytes(rec));

	/* mixed: every third named; deletes move the rest down whatever their size */
	LB_Init(rec);
	{
		LbEntry_t all[40];
		for (n = 0; n < 40; n++) {
			snprintf(call, sizeof call, "M%u", n);
			all[n] = entry(call, 14400000u + n, LB_FM, 1800000000u + n, n % 5 ? "" : "NOTE");
			if (n % 3 == 0)
				snprintf(all[n].name, sizeof all[n].name, "NAME %u", n);
			LB_Add(rec, CAP, &all[n]);
		}
		CHECK(LB_Bytes(rec) == 12 + 40 * 32 + 14 * 9, "40 mixed: %u bytes", LB_Bytes(rec));
		CHECK(LB_Delete(rec, 0) && LB_Delete(rec, 10) && LB_Delete(rec, 37), "delete a named first, one in the middle, the last");
		{
			unsigned k = 0, ok = 1;
			for (n = 0; n < 40; n++) {
				if (n == 0 || n == 11 || n == 39)
					continue;
				LB_Get(rec, k++, &f);
				ok &= same(&f, &all[n]);
			}
			CHECK(ok && k == 37 && LB_Count(rec) == 37, "the other 37 are as they were, in order");
		}
		CHECK(LB_Valid(rec, LB_Bytes(rec), CAP) && LB_Bytes(rec) == 12 + 37 * 32 + 12 * 9, "and valid: %u", LB_Bytes(rec));
		CHECK(!LB_Delete(rec, 37) && !LB_Get(rec, 37, &f), "past the end: nothing");
	}
	{
		uint8_t r2[40];
		LB_Init(r2);
		r2[5] = 3;
		CHECK(!LB_Valid(r2, 12, CAP), "another format is not valid");
		LB_Init(r2);
		r2[4] = 1;
		CHECK(!LB_Valid(r2, 40, CAP) && !LB_Valid(r2, 12, CAP), "a count past the bytes is not");
		LB_Init(r2);
		CHECK(!LB_Valid(r2, 11, CAP) && !LB_Valid(r2, 12, 11), "nor 11 bytes, nor more than the room");
	}
	CHECK(LB_Room(rec, 256) <= 5, "256 bytes (store revision 1): 5 with names");
	LB_Init(rec);
	for (n = 0; LB_Add(rec, 256, &e); n++)
		e = entry("X1X", 14400000u, LB_FM, 0, "");
	CHECK(n == 7, "and 7 without: %u", n);
}

static void test_migrate(void)
{
	static uint8_t rec[CAP];
	static LbEntry_t kept[127];
	LbEntry_t f;
	uint32_t len;
	unsigned wrong;

	/* a full 1.0 log: all 127 */
	len = record10(rec, 127, kept);
	CHECK(len == 4072, "a full 1.0 record is 4072 bytes");
	CHECK(!LB_Valid(rec, len, CAP), "it is not a 1.1 record as it is");
	CHECK(LB_Migrate(rec, len, CAP) == 1, "it migrates");
	wrong = 0;
	for (unsigned i = 0; i < 127; i++) {
		LB_Get(rec, i, &f);
		wrong += !same(&f, &kept[i]);
	}
	CHECK(!wrong && LB_Count(rec) == 127, "all 127 as they were: %u wrong", wrong);
	CHECK(LB_Bytes(rec) == 4076 && LB_Valid(rec, 4076, CAP), "4076 bytes, valid");
	CHECK(LB_Last(rec) == 1800000000u + 126 * 60u, "the last known time is the newest contact's: %u", LB_Last(rec));
	CHECK(LB_Gen(rec) == 10, "a change: generation 10");
	CHECK(!LB_Fits(rec, CAP, false), "and full");
	CHECK(LB_Migrate(rec, 4076, CAP) == 0, "a 1.1 record does not migrate again");
	CHECK(LB_Delete(rec, 0) && LB_Fits(rec, CAP, false) && !LB_Fits(rec, CAP, true), "one deleted: room for one without a name only");

	/* a few, then a named one */
	len = record10(rec, 3, kept);
	CHECK(LB_Migrate(rec, len, CAP) == 1 && LB_Count(rec) == 3, "three migrate");
	wrong = 0;
	for (unsigned i = 0; i < 3; i++) {
		LB_Get(rec, i, &f);
		wrong += !same(&f, &kept[i]);
	}
	CHECK(!wrong && LB_Bytes(rec) == 12 + 96, "as they were");
	f = named("W1AW", "HIRAM", 1800003600u);
	CHECK(LB_Add(rec, CAP, &f) && LB_Count(rec) == 4 && LB_Bytes(rec) == 12 + 96 + 41, "a named one after them");
	CHECK(LB_Valid(rec, LB_Bytes(rec), CAP), "valid");

	/* one with no time among them (record10's 5th) */
	len = record10(rec, 8, kept);
	LB_Migrate(rec, len, CAP);
	LB_Get(rec, 5, &f);
	CHECK(f.time == 0 && LB_Last(rec) == 1800000000u + 7 * 60u, "a contact with no time stays so; the last is the newest time");

	/* empty */
	len = record10(rec, 0, kept);
	CHECK(LB_Migrate(rec, len, CAP) == 1 && LB_Count(rec) == 0 && LB_Last(rec) == 0 && LB_Valid(rec, 12, CAP), "an empty 1.0 log");

	/* a 1.0 record of 7 in a revision 1 system's 256 bytes */
	len = record10(rec, 7, kept);
	CHECK(LB_Migrate(rec, len, 256) == 1 && LB_Bytes(rec) == 236, "7 in 256 bytes");

	/* one that would not fit is left as it was */
	len = record10(rec, 8, kept);
	{
		static uint8_t copy[CAP];
		memcpy(copy, rec, CAP);
		CHECK(LB_Migrate(rec, len, 8 + 32 * 8) == -1 && !memcmp(copy, rec, CAP), "too big for the room: -1, nothing changed");
	}
	/* short or other */
	len = record10(rec, 4, kept);
	CHECK(LB_Migrate(rec, len - 1, CAP) == 0, "a 1.0 record shorter than its count: not migrated");
	rec[5] = 7;
	CHECK(LB_Migrate(rec, len, CAP) == 0, "another format: not migrated");
}

static void test_dupes(void)
{
	static uint8_t rec[CAP];
	LbEntry_t e;
	uint32_t t = 1800000000u;
	char name[13] = "";

	LB_Init(rec);
	e = entry("W1AW", 14552000u, LB_FM, t, "");                  /* 2 m */
	strcpy(e.name, "HIRAM");                                      /* named: 41 bytes, the next ones after it */
	LB_Add(rec, CAP, &e);
	e = entry("K2BB", 44600000u, LB_FM, t + 60, "");             /* 70 cm */
	LB_Add(rec, CAP, &e);
	e = entry("N3CC", 14652000u, LB_FM, 0, "");                  /* no time */
	LB_Add(rec, CAP, &e);

	CHECK(LB_Dupe(rec, 3, "W1AW", 14600000u, t + 3600) == 0, "the same call on 2 m an hour later is a dupe");
	CHECK(LB_Dupe(rec, 3, "W1AW", 44600000u, t + 3600) == -1, "on 70 cm it is not");
	CHECK(LB_Dupe(rec, 3, "W1AW", 14552000u, t + LB_DAY) == -1, "a day later it is not");
	CHECK(LB_Dupe(rec, 3, "W1AW", 14552000u, t + LB_DAY - 1) == 0, "a second less than a day it is");
	CHECK(LB_Dupe(rec, 3, "W1AW", 14552000u, 0) == 0, "with no time now it counts");
	CHECK(LB_Dupe(rec, 3, "N3CC", 14400000u, t + 5 * LB_DAY) == 2, "an entry with no time counts");
	CHECK(LB_Dupe(rec, 3, "W1A", 14552000u, t) == -1, "a call that only starts the same is not");
	CHECK(LB_Dupe(rec, 3, "W1AWX", 14552000u, t) == -1, "nor a longer one");
	CHECK(LB_Dupe(rec, 0, "W1AW", 14552000u, t) == -1, "only entries before the one asked about");
	CHECK(LB_Dupe(rec, 99, "K2BB", 44000000u, t) == 1, "before past the end: all");
	CHECK(LB_Dupe(rec, 3, "W1AW", 14552000u, t - 100) == 0, "an entry made later than the time asked (clock set back) is within the day");
	e = entry("WQZZ", 46256250u, LB_FM, t, "");                  /* 462.5625 */
	LB_Add(rec, CAP, &e);
	CHECK(LB_Dupe(rec, 4, "WQZZ", 46271250u, t + 10) == 3, "GMRS 462.7125 is the same MHz as 462.5625");
	CHECK(LB_Dupe(rec, 4, "WQZZ", 46756250u, t + 10) == -1, "467.5625 is not");
	CHECK(LB_Band(14400000u) == LB_Band(14800000u) && LB_Band(14400000u) != LB_Band(14800001u), "2 m is 144-148 MHz");
	CHECK(!strcmp(LB_BandName(14552000u), "2M") && !strcmp(LB_BandName(44600000u), "70CM") && !LB_BandName(15680000u)[0],
	      "band names");
	e = entry("W1AW", 14700000u, LB_FM, t + 7200, "");          /* no name this time */
	LB_Add(rec, CAP, &e);
	CHECK(LB_Dupe(rec, 5, "W1AW", 14500000u, t + 7300) == 4, "the newest earlier contact is the one named");

	/* the name of an earlier contact */
	CHECK(LB_NameOf(rec, 5, "W1AW", name) && !strcmp(name, "HIRAM"), "W1AW's name from the newest that has one: %s", name);
	CHECK(!LB_NameOf(rec, 5, "K2BB", name), "K2BB has none");
	CHECK(!LB_NameOf(rec, 0, "W1AW", name), "none before the first");
	e = named("W1AW", "HIRAM P", t + 9000);
	LB_Add(rec, CAP, &e);
	CHECK(LB_NameOf(rec, 6, "W1AW", name) && !strcmp(name, "HIRAM P"), "the newest one's: %s", name);
	CHECK(LB_NameOf(rec, 5, "W1AW", name) && !strcmp(name, "HIRAM"), "before it, the older: %s", name);
}

static void test_clock(void)
{
	LbClock_t c = { 0, 0 };
	LbDate_t d = { 2026, 12, 28, 14, 5, 9 }, back;
	uint32_t u = LB_Unix(&d);

	CHECK(u == 1798466709u, "2026-12-28 14:05:09 is 1798466709: %u", u);
	LB_Date(u, &back);
	CHECK(back.y == 2026 && back.mo == 12 && back.d == 28 && back.h == 14 && back.mi == 5 && back.s == 9, "and back");
	d = (LbDate_t){ 2020, 1, 1, 0, 0, 0 };
	CHECK(LB_Unix(&d) == LB_T_MIN, "2020-01-01 is the earliest: %u", LB_Unix(&d));
	d = (LbDate_t){ 2099, 12, 31, 23, 59, 59 };
	CHECK(LB_Unix(&d) == LB_T_MAX, "2099-12-31 23:59:59 the last: %u", LB_Unix(&d));
	d = (LbDate_t){ 2024, 2, 29, 12, 0, 0 };
	CHECK(LB_Unix(&d) == 1709208000u, "2024-02-29 12:00 (leap day): %u", LB_Unix(&d));
	d = (LbDate_t){ 2025, 2, 29, 12, 0, 0 };
	CHECK(LB_Unix(&d) == 0, "2025-02-29 is not a date");
	d = (LbDate_t){ 2019, 12, 31, 23, 59, 0 };
	CHECK(LB_Unix(&d) == 0, "2019 is too early");
	d = (LbDate_t){ 2026, 13, 1, 0, 0, 0 };
	CHECK(LB_Unix(&d) == 0, "month 13");
	d = (LbDate_t){ 2026, 4, 31, 0, 0, 0 };
	CHECK(LB_Unix(&d) == 0, "April 31");
	d = (LbDate_t){ 2026, 4, 30, 24, 0, 0 };
	CHECK(LB_Unix(&d) == 0, "hour 24");
	/* every day from 2020 to 2099 there and back */
	{
		unsigned wrong = 0, days = 0;
		for (uint32_t t = LB_T_MIN; t <= LB_T_MAX - LB_DAY + 1; t += LB_DAY + 3601u) {
			LbDate_t x;
			LB_Date(t, &x);
			if (LB_Unix(&x) != t)
				wrong++;
			days++;
		}
		CHECK(!wrong && days > 28000, "%u dates from 2020 to 2099 there and back, %u wrong", days, wrong);
	}

	CHECK(LB_Now(&c, 12345) == 0, "not set: 0");
	LB_Set(&c, 1798466700u, 5000);
	CHECK(LB_Now(&c, 5000) == 1798466700u, "set at 5 s of uptime");
	CHECK(LB_Now(&c, 5999) == 1798466700u, "999 ms later: the same second");
	CHECK(LB_Now(&c, 6000) == 1798466701u, "a second later");
	CHECK(LB_Now(&c, 5000 + 3599999u) == 1798466700u + 3599u, "just under an hour");
	CHECK(LB_Now(&c, 5000 + 3600500u) == 1798466700u + 3600u && c.unix == 1798466700u + 3600u && c.up == 5000 + 3600000u,
	      "past an hour the base moves on by whole seconds: %u %u", c.unix, c.up);
	/* across the wrap of the 32-bit millisecond count, read once an hour as the app does */
	LB_Set(&c, 1800000000u, 0xFFFF0000u);
	{
		uint32_t up = 0xFFFF0000u, ok = 1;
		for (unsigned h = 1; h <= 24 * 60; h++) {   /* 60 days */
			up += 3600000u;
			if (LB_Now(&c, up) != 1800000000u + h * 3600u)
				ok = 0;
		}
		CHECK(ok, "60 days across the ms count's wrap, read hourly: %u", LB_Now(&c, up));
	}
	LB_Set(&c, 1800000000u, 0xFFFFFC18u);    /* 1000 ms before the wrap */
	CHECK(LB_Now(&c, 0x00000000u) == 1800000001u, "a second across the wrap");
	CHECK(LB_Now(&c, 0x000003E8u) == 1800000002u, "two");
}


static void test_text(void)
{
	char b[128];
	LbEntry_t e = entry("W1AW/P", 14552000u, LB_NFM, 1798466709u, "PARK K-0001");
	uint32_t v;
	const char *s;

	strcpy(e.name, "HIRAM P.");
	LB_Line(b, 3, &e);
	CHECK(!strcmp(b, "@log 3 1798466709 W1AW/P 145520000 NFM 59 57 HIRAM P.|PARK K-0001"), "the cable line: %s", b);
	e.name[0] = 0;
	LB_Line(b, 3, &e);
	CHECK(!strcmp(b, "@log 3 1798466709 W1AW/P 145520000 NFM 59 57 |PARK K-0001"), "no name: %s", b);
	e.note[0] = 0;
	e.time = 0;
	e.rst_s = e.rst_r = 0;
	LB_Line(b, 127, &e);
	CHECK(!strcmp(b, "@log 127 0 W1AW/P 145520000 NFM 0 0 |"), "neither, no time: %s", b);
	strcpy(e.name, "BOB");
	LB_Line(b, 1, &e);
	CHECK(!strcmp(b, "@log 1 0 W1AW/P 145520000 NFM 0 0 BOB|"), "a name, no note: %s", b);
	e = entry("VP2E/W1ABC/P", 134000000u, LB_USB, LB_T_MAX, "1234567890123456");
	strcpy(e.name, "ABCDEFGHIJKL");
	e.rst_s = e.rst_r = 599;
	CHECK((unsigned)(LB_Line(b, 127, &e) - b) <= 100u, "the longest line is %u characters (limit 132)", (unsigned)strlen(b));
	LB_Mhz(b, 14552000u);
	CHECK(!strcmp(b, "145.52000"), "MHz: %s", b);
	LB_Mhz(b, 44600125u);
	CHECK(!strcmp(b, "446.00125"), "MHz: %s", b);
	LB_Stamp(b, 1798466709u);
	CHECK(!strcmp(b, "2026-12-28 14:05"), "stamp: %s", b);
	LB_Stamp(b, 0);
	CHECK(!strcmp(b, "NO TIME"), "no stamp: %s", b);
	LB_Hm(b, 0);
	CHECK(!strcmp(b, "--:--"), "no time: %s", b);
	LB_Ymd(b, 1798466709u);
	CHECK(!strcmp(b, "20261228"), "the date for the set-time screen: %s", b);
	LB_Ymd(b, 0);
	CHECK(!b[0], "none: empty");
	s = "  1798466709 x";
	CHECK(LB_Number(&s, &v) && v == 1798466709u && *s == ' ', "a number");
	s = "4294967295";
	CHECK(LB_Number(&s, &v) && v == 4294967295u, "the largest");
	s = "4294967296";
	CHECK(!LB_Number(&s, &v), "one more is refused");
	s = " abc";
	CHECK(!LB_Number(&s, &v), "no digits");
	CHECK(LB_Rst("59") == 59 && LB_Rst("599") == 599 && LB_Rst("11") == 11, "reports");
	CHECK(!LB_Rst("69") && !LB_Rst("5") && !LB_Rst("5999") && !LB_Rst("50") && !LB_Rst("") && !LB_Rst("5A"), "not reports");
	CHECK(LB_CallOk("W1AW") && LB_CallOk("VP2E/W1ABC/P") && LB_CallOk("1A"), "calls");
	CHECK(!LB_CallOk("") && !LB_CallOk("/") && !LB_CallOk("W1 AW") && !LB_CallOk("W1-AW") && !LB_CallOk("VP2E/W1ABC/PX"),
	      "not calls");
	CHECK(LB_NameOk("") && LB_NameOk("JOHN Q. SMI-") && LB_NameOk("BOB 2"), "names");
	CHECK(!LB_NameOk("JOHN Q. SMITH") && !LB_NameOk("A/B") && !LB_NameOk("A|B") && !LB_NameOk("A+B") && !LB_NameOk("bob"),
	      "not names");
}

int main(void)
{
	test_pack();
	test_full();
	test_migrate();
	test_dupes();
	test_clock();
	test_text();
	printf("%s: %d checks, %d failed\n", bad ? "FAIL" : "logbook_host: all passed", good + bad, bad);
	return bad ? 1 : 0;
}
