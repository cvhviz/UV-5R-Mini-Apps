/* RANGE: the packets two radios with RANGE send each other (rangepkt.c). No system calls here, so a PC test builds it
 * as it is (rangepkt_host.c).
 *
 * A packet is 16 bytes, before whitening:
 *   0      0x52 ('R')
 *   1      version 1 in the high nibble, the type in the low one: 1 ping, 2 echo
 *   2      the sequence number (a ping's; an echo carries the ping's)
 *   3      the level: an echo's is where its radio heard the ping, dBm + 160 (the BK4819's raw RSSI / 2); 0 none
 *   4      a ping: the interval in seconds. An echo: the tag of the LEAD it answers (RP_CallTag)
 *   5-13   the sender's call sign, 12 characters of 6 bits (0x20 to 0x5F), space padded
 *   14-15  CRC-16/CCITT-FALSE of bytes 0-13, high byte first
 * Then every byte is XORed with an 8-bit LFSR (seed 0x3C), as TEXT's packets are with their own seed. */
#ifndef RANGEPKT_H
#define RANGEPKT_H

#include <stdbool.h>
#include <stdint.h>

#define RP_LEN     16u
#define RP_CALL    12u                   /* characters of the call sign, as the radio's name (store/name.h NAME_LEN) */
#define RP_MAGIC   0x52u
#define RP_VER     1u
#define RP_PING    1u
#define RP_ECHO    2u

typedef struct {
	uint8_t type;                        /* RP_PING or RP_ECHO */
	uint8_t seq;
	uint8_t level;                       /* dBm + 160; 0: none */
	uint8_t info;                        /* ping: seconds between pings; echo: the LEAD's tag */
	char    call[RP_CALL + 1u];          /* capitals, no spaces at the end */
} RangePkt_t;

uint16_t RP_Crc16(const uint8_t *p, unsigned n);
void     RP_Whiten(uint8_t *p);          /* its own inverse */
void     RP_Seal(const RangePkt_t *k, uint8_t p[RP_LEN]);
bool     RP_Open(const uint8_t p[RP_LEN], RangePkt_t *k);   /* false: not one of ours, or damaged */

/* The call sign as it goes in a packet: capitals, '?' for what 6 bits cannot carry, cut at 12, no spaces at the end. */
void     RP_Call(const char *name, char out[RP_CALL + 1u]);
uint8_t  RP_CallTag(const char *call);   /* CRC-8 of the call sign as RP_Call makes it */

/* raw RSSI (REG_67, 0.5 dB steps from -160 dBm) to a level byte, and a level byte to dBm */
uint8_t  RP_LevelOf(unsigned raw);
int      RP_Dbm(uint8_t level);
/* "S0" to "S9", "S9+12": S9 is -93 dBm and an S unit 6 dB, as for VHF and UHF (IARU) */
char    *RP_SUnits(int dbm, char *out);
char    *RP_PutInt(char *o, int v);

/* The radio's name is not a call sign: empty, the old default "UV5R-MINI", or the two words and a number a radio makes up
 * for itself (store/name.c NAME_Load, "BLUE WOLF 37"). */
bool     RP_NameUnset(const char *name);

#endif
