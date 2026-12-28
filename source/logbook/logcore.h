/* LOGBOOK: the log's record, its entries, the dupe check and the clock's sums. Pure C with no radio headers, so the
 * PC test (logbook_host.c) runs the same code the app does.
 *
 * The record (format 2, LOGBOOK 1.1) is what the app keeps in its own flash bytes (app/appdata.h, SYS_FEATURE_STORE):
 *   0..3   gen      raised at every change: which copy is newer
 *   4      count    entries in the record
 *   5      format   LB_FORMAT (2); 1.0 wrote 1 (LB_Migrate)
 *   6..7   0
 *   8..11  last     the last UTC time the app knew (unix seconds, 0 none): the date the set-time screen starts with
 *   12..   count entries, the oldest first, each LB_ENTRY bytes, or LB_NAMED with a name:
 *   0..3   time     unix seconds, UTC; 0: the clock was not set
 *   4..7   freq     bits 0-26: the frequency in 10 Hz (up to 1342 MHz); bits 27-29: the mode (LB_FM..);
 *                   bit 30: a name follows (LB_HAS_NAME); bit 31: 0
 *   8..10  rst      bits 0-11: sent, 12-23: received, as numbers (59, 599); 0: none
 *   11..19 call     12 characters, 6 bits each (LB_Code), 0 after the last
 *   20..31 note     16 characters, the same
 *   32..40 name     12 characters, the same; only when bit 30 is set
 * Only the head and the entries are saved. A 1.0 entry is the same 32 bytes with bit 30 clear (1.0 wrote it 0), so a
 * 1.0 record becomes this one by moving its entries 4 bytes on: 127 of them and the head are 4076 bytes, all there is. */
#ifndef LOGCORE_H
#define LOGCORE_H

#include <stdbool.h>
#include <stdint.h>

#define LB_FORMAT   2u
#define LB_FORMAT_1 1u                   /* LOGBOOK 1.0 */
#define LB_HEAD     12u
#define LB_HEAD_1   8u                   /* 1.0's head */
#define LB_ENTRY    32u
#define LB_NAMED    41u                  /* with a name */
#define LB_LIMIT    127u                 /* (4076 - 12) / 32 */
#define LB_CALL     12u                  /* characters */
#define LB_NOTE     16u
#define LB_NAME     12u
#define LB_HAS_NAME 0x40000000u
#define LB_DAY      86400u
#define LB_T_MIN    1577836800u          /* 2020-01-01 00:00 UTC: the earliest time the clock takes */
#define LB_T_MAX    4102444799u          /* 2099-12-31 23:59:59 */
#define LB_F_MIN    100000u              /* 1 MHz, in 10 Hz */
#define LB_F_MAX    134000000u           /* 1340 MHz */

enum { LB_FM, LB_NFM, LB_AM, LB_USB, LB_MODES };

typedef struct {
	uint32_t time;                       /* unix seconds, 0 none */
	uint32_t freq;                       /* 10 Hz */
	uint8_t  mode;                       /* LB_FM.. */
	uint16_t rst_s, rst_r;               /* 0 none */
	char     call[LB_CALL + 1u];
	char     note[LB_NOTE + 1u];
	char     name[LB_NAME + 1u];         /* "" none */
} LbEntry_t;

/* The app's own clock, for a system without SYS_FEATURE_CLOCK: UTC as an offset from the millisecond count. 0: not set. */
typedef struct {
	uint32_t unix;                       /* the time at up */
	uint32_t up;                         /* gAppsUptimeMs then */
} LbClock_t;

typedef struct { uint16_t y; uint8_t mo, d, h, mi, s; } LbDate_t;

/* ---- the record */
void      LB_Init(uint8_t *rec);                        /* empty */
unsigned  LB_Count(const uint8_t *rec);
uint32_t  LB_Gen(const uint8_t *rec);
uint32_t  LB_Last(const uint8_t *rec);
void      LB_SetLast(uint8_t *rec, uint32_t t);         /* no change of gen: the caller saves it if it wants */
uint32_t  LB_Bytes(const uint8_t *rec);                 /* what to save: the head and the entries */
unsigned  LB_Room(const uint8_t *rec, uint32_t cap);    /* contacts with a name that still fit in cap bytes */
bool      LB_Fits(const uint8_t *rec, uint32_t cap, bool named);
bool      LB_Valid(const uint8_t *rec, uint32_t len, uint32_t cap);
/* A 1.0 record (format 1) of len bytes into this one in place; rec must hold cap bytes. 1: done, 0: not a 1.0 record,
 * -1: a 1.0 record that does not fit in cap (left as it was). */
int       LB_Migrate(uint8_t *rec, uint32_t len, uint32_t cap);
bool      LB_Get(const uint8_t *rec, unsigned i, LbEntry_t *e);   /* i: 0 the oldest */
bool      LB_Add(uint8_t *rec, uint32_t cap, const LbEntry_t *e); /* false: no room */
bool      LB_Delete(uint8_t *rec, unsigned i);
uint32_t  LB_Pack(uint8_t *out, const LbEntry_t *e);    /* its bytes: 32, or 41 with a name */
uint32_t  LB_Unpack(const uint8_t *in, LbEntry_t *e);

/* ---- characters: 0 is the end, 1..60 the system's free-text set (ui/textentry.c ALL_FREE); '|' is not one of them */
extern const char LB_CHARS[61];
uint8_t   LB_Code(char c);                              /* '?' for a character not in the set */
bool      LB_CallOk(const char *call);                  /* 1 to 12 of A-Z, 0-9 and /, not only a / */
bool      LB_NameOk(const char *name);                  /* 0 to 12 of A-Z, 0-9, space, . and - */

/* ---- dupes: the same call on the same band within a day. A time that is not known counts as within it. */
int       LB_Band(uint32_t freq);                       /* an amateur band's number, else 1000 + the MHz */
const char *LB_BandName(uint32_t freq);                 /* "2M", "70CM", or "" outside the amateur bands */
int       LB_Dupe(const uint8_t *rec, unsigned before, const char *call, uint32_t freq, uint32_t time);  /* index or -1 */
/* the name of the newest contact before `before` with this call that has one; false: none */
bool      LB_NameOf(const uint8_t *rec, unsigned before, const char *call, char *name);

/* ---- the clock */
uint32_t  LB_Now(LbClock_t *c, uint32_t up);            /* 0 not set; moves c on so the ms count may wrap */
void      LB_Set(LbClock_t *c, uint32_t unix, uint32_t up);
uint32_t  LB_Unix(const LbDate_t *d);                   /* 0: not a date from 2020 to 2099 */
void      LB_Date(uint32_t unix, LbDate_t *d);

/* ---- text */
char     *LB_Put(char *o, const char *s);
char     *LB_Uint(char *o, uint32_t v);
char     *LB_Mhz(char *o, uint32_t freq);               /* "145.52000" */
const char *LB_ModeName(unsigned mode);
char     *LB_Stamp(char *o, uint32_t unix);             /* "2026-12-28 14:05" */
char     *LB_Hm(char *o, uint32_t unix);                /* "14:05", "--:--" for 0 */
char     *LB_Ymd(char *o, uint32_t unix);               /* "20261228": the set-time screen's first 8 digits */
char     *LB_Line(char *o, unsigned n, const LbEntry_t *e);   /* "@log n time call hz mode s r name|note" */
bool      LB_Number(const char **s, uint32_t *v);       /* decimal digits after spaces; false: none, or too big */
uint16_t  LB_Rst(const char *s);                        /* "59", "599": 0 if not a report */
char     *LB_RstText(char *o, uint16_t v);              /* "59", "-" for 0 */

#endif
