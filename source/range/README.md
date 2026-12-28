# RANGE 1.0

A range test for Bandit, between two radios that both have RANGE open on the same simplex frequency (the side's VFO or
channel). Category Digital, by @cvhviz. Experimental: it transmits, and it has not been tried between two radios.

## Credit

The modem settings and the transmit and receive sequence come from TEXT (`textcore.c`) of
[UV-5R-Mini-Apps](https://github.com/MegaTheLEGEND/UV-5R-Mini-Apps), by MegaTheLEGEND and the UV-5R-Mini-Apps
contributors (Open UV-5R Mini). That code is under the MIT License with the Commons Clause and a credit condition: it
may be used and shared with credit, and not sold. The screen helpers (theme colors, badges, the key line) follow
TEXT 2.1's Bandit look. RANGE's own parts are the packet (`rangepkt.c`), the roles, the screens and the tests.

## What it does

| Role | What it does |
| --- | --- |
| ECHO | The role at open. It listens. For each ping it hears it sends an echo 250 ms after the ping ends, with the ping's sequence number and the level it heard the ping at. It shows the LEAD's call sign, the last ping's level in dBm and S units, and the last four pings with what became of each answer. It never transmits except to answer a ping. |
| LEAD | MENU from ECHO. It sends a ping every 2, 5 or 10 s (UP/DN) and listens for the echo. It shows the last 20 results as marks (green heard, red missed), the success rate and count, the echo's level here and the ping's level there in dBm and S units, and the other radio's call sign. A short beep per result: high for heard, low for missed (1 turns it off). |

Keys: MENU LEAD/ECHO, UP/DN the interval, 1 beep on/off, 2 speaker, 0 clear, EXIT leave. The interval, the beep and the
speaker are kept in the app's own record in the external flash (`SYS_FEATURE_STORE`, key `RNG1`), saved on leaving.

### The call sign

Each packet carries the radio's name (MENU, SYSTEM, RADIO NAME) as the call sign, up to 12 characters. While the name is
empty, `UV5R-MINI`, or one the radio made up for itself (two words and a number, such as `WILD MOTH 37`,
`store/name.c`), RANGE shows SET YOUR CALL SIGN and sends nothing: pings are still heard, and not answered. MENU there
opens the RADIO NAME setting in the radio's menu (`SYS_FEATURE_MENU`, `open`), or says where it is.

### Transmitting

- Only through `RADIO_StartTx`, as TEXT does. The radio's own checks apply: the TX lock (the amateur bands by default),
  receive-only channels, AM and USB, the frequencies with no transmit path, and the calibration. A refusal shows the
  radio's own reason (for example `NO TX: NOT HAM BAND`), and the LEAD stops.
- A side with a TX offset (a repeater channel) is refused by RANGE itself: `SIMPLEX ONLY`. The ECHO does not answer there.
- The transmit tone (CTCSS or DCS) is off under a packet and the microphone is muted (REG_7D), as in TEXT.
- The LEAD does not ping while PTT is held, while a packet is coming in, or while there is a carrier on the channel
  (`RADIO_Carrier`); it waits in steps of 200 ms. The ECHO does not answer while PTT is held, and waits up to 300 ms
  for a clear channel before it answers anyway.
- PTT works as in other apps (`ptt_stays`): the radio transmits voice on the side, and the app stays open.
- The packet goes at the side's own power (TX POWER).

Bandit is built without the RF feature table (`SYS_FEATURE_RF`, `ENABLE_APP_RF ?= 0` in `features.mk`: "off on this
edition"), so an app cannot use it there; TEXT uses `RADIO_StartTx` for the same reason. RANGE does not declare
`APP_RF`.

### The receiver, and leaving

- While RANGE is open the side's receive tone is 254.1 Hz (TEXT's way to keep the speaker off for the packets, which
  carry no tone); the modem reads the packets all the same. 2 switches the speaker back to the side's own tone, so the
  other operator's voice is heard (and the packets too). `APP_HoldSaves` keeps the changed tone from being saved.
- The receiver listens 550 Hz low, as TEXT does first for two radios of the same kind.
- On EXIT, and whenever the system closes the app or the radio goes to sleep with it open (both call `leave()`), the
  modem is switched off, the side's own receive tone is put back and `RADIO_Apply` tunes the chip to the side again.
- The app has the receiver to itself (`busy` set, as `USER_APP_RX`): no call takes over and dual watch waits.

## The packet

16 bytes, made and checked in `rangepkt.c`:

| Byte | What |
| --- | --- |
| 0 | `0x52` |
| 1 | version 1 in the high nibble, type in the low: 1 ping, 2 echo |
| 2 | sequence number (an echo carries its ping's) |
| 3 | level: in an echo, where its radio heard the ping, dBm + 160 (raw RSSI / 2); 0 in a ping |
| 4 | a ping: the interval in seconds; an echo: the tag of the LEAD it answers (CRC-8 of its call sign) |
| 5-13 | the sender's call sign: 12 characters of 6 bits (0x20 to 0x5F), space padded |
| 14-15 | CRC-16/CCITT-FALSE of bytes 0-13, high byte first |

Every byte is then XORed with an 8-bit LFSR (seed `0x3C`, the same register as TEXT's with another seed).

On the air: the BK4819's FSK modem at 450 baud with TEXT's 5RM settings (REG_58 `0x0301`, REG_5C `0x5625`, 16 bytes of
preamble, 4 sync bytes), and RANGE's own sync word `0x2DD4 0x6B39`. TEXT's 5RM packets use `0x3072 0x576C` and the
UV-K5's AirCopy `0x85CF 0xAB45`, so neither syncs on a RANGE packet, and RANGE drops anything whose magic, version,
type or CRC is wrong. The packet length registers follow TEXT's pattern for its 32 bytes (`32 << 8` transmit,
`34 << 8` receive): `16 << 8` and `18 << 8`.

## Timing

| What | ms |
| --- | --- |
| One packet keyed (16 preamble + 4 sync + 16 packet bytes at 450 baud = 640, and TEXT's 70 ms of settling) | about 710 |
| ECHO: from the ping's last word to its answer | 250, then up to 300 more for a clear channel; dropped after 900 |
| LEAD: listening for the echo after its ping | 1600 (longer while a packet is still coming in) |
| LEAD: the next ping | the interval after the last, and not before the echo's wait is over plus 100 |

At 2 s the pings go out about every 2.4 s, as each one is keyed about 0.71 s and then waits 1.6 s for its echo. At 5 and
10 s the interval is kept. The echo's last word is expected about 1 s after the ping's key-up (250 ms, then about
710 ms keyed), so the LEAD's 1.6 s wait leaves about half a second of margin. These numbers come from the code and the modem's settings; they
have not been measured on a radio.

## Files

| File | What |
| --- | --- |
| `range.c` | the app: roles, modem, transmit, screens |
| `rangepkt.c`, `rangepkt.h` | the packet, the CRC, the call sign, S units, which names are no call sign |
| `manifest.json` | the card: sources, author, category, warning |
| `range.png` | the picture: the LEAD screen at 4x, from the emulator |
| `previews/` | the screens at 3x from the emulator: `1-lead.png`, `2-echo.png`, `3-callsign-notice.png`, `4-refused.png` |
| `rangepkt_host.c`, `rangepkt_host.py` | the host test of the packet |
| `range_app_emu.mjs` | the emulator test (it also makes the previews) |
| `build_range.mjs` | builds RANGE as the Apps page does |

## Tests

### Host (the packet)

```
python3 rangepkt_host.py            # needs gcc or cc; on macOS ../toolchain/hostcc first on PATH, or Apple's cc
```

It checks the CRC against the CRC-16/CCITT-FALSE check value, a ping and an echo sealed and opened again (type,
sequence, level, interval, tag, call sign), every single-bit change refused (128 of 128), zeros, ones, another magic and
an unknown type refused, all 256 sequence numbers, the level conversion, call signs (capitals, 12 characters, `?` for
what 6 bits cannot carry, cut at 12), S units and which radio names are no call sign. Result on 2026-12-28 (macOS,
hostcc): 28 of 28 passed.

### Emulator (the app in the built image)

From the Open-UV5R-Mini-Bandit checkout, after `make TOOLCHAIN=...` (build/fw) and with `build/site`:

```
node <this folder>/range_app_emu.mjs
node <this folder>/range_app_emu.mjs --shots <dir> --picture <file>   # also the previews and the 4x picture
```

It runs `emu/boot_chain.py --serve --calib --af` with RANGE on the shelf and checks:

- a made-up name: the notice, a ping heard and not answered, MENU taking the person to the radio's menu, nothing sent;
- the name set to W1TEST (through the web page's settings code, `web/lib/settings.js`): RANGE opens as ECHO and sends nothing by itself for 4 s;
- an injected ping (`FSK hex`) is answered with an echo of its sequence, the level (the emulator's `FLOOR`), the LEAD's
  tag and W1TEST, on 145.520 (not the receiver's offset), at 450 baud, 16 bytes, at the side's TX POWER; three pings at
  three levels each get their own level back;
- a damaged ping, an echo, and one of TEXT's packets are not answered;
- MENU: LEAD, ping 1 with interval 5 and the call sign; an injected echo is counted with both levels and the far call
  sign; ping 2 about 5 s later, missed when not answered; echoes for another LEAD or an old ping do not count; DOWN
  sets 2 s; six of nine pings heard;
- PTT held over the time of a ping: the radio transmits voice, and the ping waits until PTT is let go; a carrier on the
  channel (`RX 1`) holds the pings back until it goes;
- MENU back to ECHO: no more pings;
- EXIT: the main screen, REG_38/39, REG_30, REG_51 (the side's receive tone, 100.0 Hz) as before the app opened, the
  modem off, and the RX TONE setting unchanged;
- 150.000 MHz: the LEAD is refused by the radio, stops with its reason (`NO TX: NOT HAM BAND`), and sends nothing;
- a + shift on the side: a ping heard and not answered, the LEAD stops with `SIMPLEX ONLY`, nothing sent.

Result on 2026-12-28 (Bandit 1.24 tree, `build/fw` rebuilt, RANGE 9504 bytes): 94 checks passed, 0 failed, in two runs
of the final code (one with `--shots`, which adds `--lcd`, for the previews and the picture). `RANGE_EVENTS=1` prints
the app's `#range` events after the LEAD part. Uncommenting `RANGE_DEBUG` in `range.c` adds more events (SYNC,
TIMEOUT, GOT).

The emulator models the modem's FIFO, not the air: it ignores the sync word, the baud rate and the frequency offset, and
it delivers a packet word by word without noise. The `up_ms` the test reads is the app's clock, which does not count
all of a transmission, so the times it shows are shorter than the real ones.

## Not verified, and limits

- Not tried on a radio, and not between two radios. The modem values are TEXT's, which were tried between two NRFB
  radios; RANGE's sync word and 16-byte length were not tried on the chip.
- The levels are the BK4819's RSSI (REG_67) averaged over the packet, in 0.5 dB steps; RANGE sends them in 1 dB steps.
  They are as good as the radio's RSSI, which is not calibrated in dBm.
- S units use S9 = -93 dBm and 6 dB a unit (IARU, above 30 MHz).
- One LEAD and one ECHO on a frequency. Two ECHOs would answer the same ping together. A LEAD only counts an echo that
  names it (its tag), and a LEAD that hears another LEAD's ping says so.
- The transmit is blocking for about 0.71 s, as in TEXT (the watchdog is fed).
- A result beep that goes through the BK4819 (no DAC hook) uses the chip's tone registers, REG_70 among them. RANGE
  leaves the chip alone while it plays, then re-arms the modem when REG_70 is no longer its own (`rx_armed`). The
  emulator plays beeps on the MCU's DAC, so this path was not exercised.
- At 2 s the period is about 2.4 s (above).
- The app's own record needs a system with the storage feature and the app on the shelf; without it the settings are
  not kept.
- `RADIO_StartTx` does not apply the app-level refusals of the RF feature (busy channel lockout, low battery, key lock,
  a cable in use); RANGE checks the channel itself (`RADIO_Carrier`) before a ping.
