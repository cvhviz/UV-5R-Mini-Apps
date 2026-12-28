# WX ALERT 1.1: WEATHER and NOAA weather alerts, one Bandit app

WX ALERT is WEATHER and an alert decoder in one app. It takes WEATHER's place: Bandit 1.25 builds WEATHER in no more,
and WX ALERT has its id (1), so BUTTON MAP keys set to WEATHER, Bandit Control's Listen and its Weather panel find it.

- **As WEATHER:** the seven weather radio channels of the US (NOAA) and Canada, 162.400 to 162.550 MHz. It opens on the
  strongest. The receiver is held with `RADIO_Probe*` and the audio is always on (no squelch: the stations send all the
  time). It shows the level, and gives Bandit Control the same live data as WEATHER.
- **The alerts:** it decodes SAME, the Specific Area Message Encoding of 47 CFR 11.31. It shows the event, who sent it,
  the areas, when it was issued, how long it lasts, and the sender. It keeps the last ten. Receive only.

It needs **Bandit 1.25**:
- `SYS_FEATURE_HEAR` gives an open app the received sound, on a radio with the receive-audio wire or without it.
- id 1 is free for an app of the shelf only from 1.25 (`updater.c` `shelf_id`).

The source uses only interface 1.212. On a system without HEAR it shows "NEEDS BANDIT 1.25" and does nothing else (no
tuning, no sound). That screen is only a guard: Bandit 1.24 refuses an app numbered 1 ("not for this system", checked in the emulator).

It was tried in the emulator with alerts made by the test program. It has not been tried on a radio, nor with a real
NOAA broadcast.

## Files

| File | What it is |
| --- | --- |
| `same.c` | the app: WEATHER's tuning and live data, the screens, the alert list, the beeps, the mode after EXIT |
| `samedec.c`, `samedec.h` | the SAME decoder, portable C (no floats, no 64-bit), shared with the host test |
| `manifest.json` | for the apps catalog; `"needs": "SYS_FEATURE_HEAR"` keeps it from older systems (below) |
| `same.png` | the app's picture (the emulator's screen, 4 times) |
| `tests/same_host.c`, `tests/same_host.py` | the decoder on made-up alerts, on a PC |
| `tests/same_emu.mjs` | the app in the emulator, in the built Bandit 1.25 image |
| `previews/*.png` | the screens, from the emulator |
| `firmware.diff` | 1.0: every change to the Bandit tree for HEAR (1.24 to 1.25), `diff -ruN`, `build/` left out |
| `tests.diff` | 1.1: the firmware tests that expected WEATHER built in, changed to install WX ALERT |
| `web-fix.diff` | 1.1: `web/lib/userapp.js` `planUser`: single apps build again once WEATHER is out of the image |
| `tests/install_emu.mjs` | 1.1: sent to the shelf as app 1 as the website's installer does; deleted and sent again; refused by 1.24 |

## Using it

| Key | What it does |
| --- | --- |
| 1 to 7 | WX1 to WX7, as WEATHER (WX1 162.550, WX2 162.400, WX3 162.475, WX4 162.425, WX5 162.450, WX6 162.500, WX7 162.525) |
| UP / DOWN | the next one, WX1 to WX7 and round, as WEATHER |
| * | the strongest again: each channel read three times, as WEATHER (half a second, nothing heard meanwhile) |
| MENU | the alerts heard; MENU on one opens it; 0 clears the list |
| 0 | on the main view: listen after EXIT, on or off |
| EXIT | back, or leave |

PTT leaves the app and transmits on the selected side, as WEATHER.

The main screen has WEATHER's layout: the WX badge, NOAA / CANADA, the frequency large, the level in dBm and 30 segments,
and the seven channels with the one tuned lit. Under them is the newest alert (its code and name). The title bar's badge
says RX, TONE while the 1050 Hz tone is on, or WAIT while there is no sound yet.

### Bandit Control (SYS_FEATURE_LIVE)

These are WEATHER's lines and letters, field for field (`src/app/weather.c`):
- `~LA`: the frequency (10 Hz), its level in dBm, and the channel 1 to 7.
- `~LB`: how often all seven were looked at, and their seven levels in dBm at that look.
- `!go c N`: channel N.
- `!go s 0`: look at all seven again and stay. `!go s 1`: look and go to the strongest.

While WX ALERT is open, Bandit Control's Listen gets the same sound as the decoder (`audiolink.c` `s_share`).

### Alerts

When an alert's header is decoded, the alert screen opens at once and the screen lights (APP_Notify). The beeps wait
for the station's own 1050 Hz tone to end (15 s at most), or 2 s when no tone comes. This is because, without the wire, a
beep takes the DAC's output and nothing is heard while it sounds. A warning or an emergency gets a strong pattern (three
groups of six notes, 1320 and 880 Hz), a watch three beeps, anything else one. The notes stay away from 1050, 1562.5 and
2083.3 Hz.

The alert screen shows:
- the level (WARNING, EMERGENCY, WATCH, STATEMENT, TEST, MESSAGE) and the originator code as badges, and ENDED once the
  end of message came;
- the event name;
- FROM: WEATHER SERVICE, BROADCASTER, CIVIL AUTHORITY or NATIONAL (PEP);
- BY: the sender ID, and how many of the bursts agreed (3/3);
- SENT: the Julian day and the UTC time. If the system's clock is set (`SYS_FEATURE_CLOCK`, which Bandit Control sets when
  it connects), it shows the UTC time and how long ago instead, such as `18:29Z 12M AGO`;
- FOR: the duration and when it ends. With the clock, an alert that is over says OVER, dimmed;
- the areas: `OH 173` (state from the FIPS state code, county as its number), `OH 069/NW` for a part of a county,
  `OH ALL`, `ALL US`. UP/DOWN scrolls the areas when there are more than two lines.

### After EXIT (SYS_FEATURE_STAY)

On EXIT, if "listen after EXIT" is on (the default), the selected side goes to the channel (VFO, receive tone off). The
app then stays on it as the main screen's mode, as TEXT 2.1 does. The main screen shows WX ALERT. An alert there lights
the screen, says the event on the bottom line, and beeps as above. It ends when the side's frequency changes or another
app opens.

This is new compared with WEATHER, which left the side alone. Someone who opens WEATHER's key for a quick listen will
find the side on the weather channel after EXIT, until they press 0 once in the app.

A mode may not write the flash. An alert heard there is kept in the scratch RAM (a box with a magic number and a hash,
half way into the 16 KB, clear of TEXT's box at the end). It goes into the list when the app is opened. Switching the
radio off before that loses it.

### What is kept

The app's record (`SYS_FEATURE_STORE`, key `AWX2`) holds:
- the "closes on EXIT" flag;
- the channel;
- the alerts, newest first, as many of the ten as the record's room allows: each is 7 bytes plus its header, including
  when it was heard. Ten full ones take 2,753 bytes. Revision 1's 256 bytes keep two or three.

It is saved when the app is left, and only when it changed.

### Memory

Static RAM: 208 bytes of the 1,536 (4 data, 204 bss). Heap while open:
- 4,096 for the ring (256 ms at 8 kHz);
- 1,576 for the decoder;
- 2,804 for the list;
- up to 2,753 for a moment while loading or saving.

As the mode it uses the ring and the decoder, 5.7 KB.

### Not offered to older systems

`manifest.json` has `"needs": "SYS_FEATURE_HEAR"`. The catalog turns it into `#define APP_NEEDS "SYS_FEATURE_HEAR"`
(`web/lib/repos.js` `applyManifest`). `hasNeeds` in `web/lib/userapp.js` looks for that name in the version's
`src/module/feature.h`, `api.S` and `api.ld`. Where it is missing, `buildApp` (`web/tools/nodebuild.mjs`) gives null:
- `mkbandit.mjs` and `mkmarket.mjs` leave the app out of that version's market ("not WX ALERT: it needs a newer system").
- `ourRows` in `web/lib/ours.js` shows it as `old` (needs a newer system) on a radio whose system is that version.

Checked here: the 1.25 tree has the name, the 1.24 tree has not. `"system"` cannot do this: 1.24 and 1.25 both say
FW_VERSION 1.0.26.

## The decoder (samedec.c)

The tap is called in HEAR's interrupt with 24 kHz samples. It adds them in threes and keeps 8 kHz in a ring; the app's
tick feeds the ring to `SAME_Feed`.

- **DC and level.** A slow DC tracker takes the offset off (the DAC output path rests far from 0). Everything after it
  compares the two tones with each other, so the level does not matter (checked from 120 counts to clipping).
- **Tones.** The signal is mixed with 2083.3 Hz (mark) and 1562.5 Hz (space) from a 256-entry sine table, each I and Q
  through a 15-sample (one bit) running sum, and the magnitude taken as `max + 3/8 min`. Mark minus space is the bit
  signal.
- **Bit clock.** A 32-bit phase steps at 520.83 baud. At each change of sign the phase is pulled 1/6 of the way to the
  middle of the bit.
- **Bytes.** Bits come least significant first. The last 40 bits are matched against `0xAB ZCZC` and `0xAB NNNN` with at
  most 2 wrong bits. A header is then read until 22 characters after the `+`, three bad characters, or 268.
- **Three bursts.** Each header is sent three times. The decoder keeps the bursts of one alert and votes each
  character, two of three. With three bursts it answers as soon as the third is in; with fewer it waits 2.5 s after the
  last. One burst alone is used only if it reads as a valid header.
- **Checks.** `SAME_Parse` checks the whole form: `ZCZC-ORG-EEE-PSSCCC(-PSSCCC)...+TTTT-JJJHHMM-LLLLLLLL-`, 1 to 31
  areas, a known originator, digits where digits go, the duration's minutes under 60, day 1 to 366, hour and minute in
  range, and a sender of letters, digits, `/` and spaces.
- **End of message.** `NNNN`, once for the three bursts.
- **Attention tone.** 1050 Hz against 200-sample blocks (25 ms): the tone's energy must be at least 0.45 of the block's
  for 1 s. It ends after 0.5 s without it. Broadcast EAS's two tones (853 and 960 Hz) do not count.
- **Names.** The FCC event codes and the NWS ones added since (SQW, FSW, FZW, EHW, EHA and others) have names; an
  unknown code shows as `EVENT XXX`. The 50 states, DC and the five territories have their two letters; another code
  (the marine areas, 57 and up) shows as `ST57`.

## The HEAR interface (Bandit 1.25)

`SYS_FEATURE_HEAR` is feature 14, `HearFeature_t` in `src/app/audiolink.h`, revision `HEAR_FEATURE_REV` (1):

```c
typedef void (*HearTap_t)(const int16_t *x, uint32_t n);
typedef struct {
	uint16_t size, rev;
	uint8_t  (*start)(HearTap_t tap);   /* HEAR_WIRE (1), HEAR_OUT (2), or 0: refused */
	void     (*stop)(void);
	uint8_t  (*source)(void);           /* where it comes from now; 0 stopped */
	uint32_t (*count)(void);            /* samples given so far */
} HearFeature_t;
```

- `start(tap)`: the tap gets the received sound at 24 kHz, in blocks, in the sampler's interrupt. From the receive-audio
  wire (PC6, ADC channel 11) on a radio that has it, else from the DAC's right output (channel 15), let go of as Listen
  does it (`FMRX_OutFree`). It refuses when no app's code is running, when another app hears, when the wire is busy (P25,
  or Listen on the wire), or when the system has no DAC (built without FM RADIO).
- Listen yields to it: Listen's own sound stops while an app hears, and starts again on its own when the app stops.
- The key beeps take the DAC's output for as long as they sound; the reading goes on after each one (the output is let go
  of again at every tick).
- `stop()`, `source()` and `count()` act only for the app that started it.
- The system stops it whenever the app goes: EXIT, evicted, a crash (a restart clears it), the power switch, sleep, a
  call taking over, an app in the background ending. An app staying as the main screen's mode (`APP_Stay`) may start it
  again from the mode, and the mode keeps it until it ends.

Changes in the tree (see `firmware.diff`): `src/app/audiolink.c/.h` (HEAR), `src/app/app.c` (whose code runs, and the
stop on every way out), `src/module/feature.c/.h` (the table), `tools/mkapi.py` and `src/module/abi.h` (the pinned
layout), `BANDIT` 1.25, `emu/boot_chain.py` (`--same`, `--shown`, and the HEAR tap fed), `tests/hear_host.c/.py` (new,
in `make check`), `tests/feature_host.c` and `tests/featureoff_host.c` (the new table, and stubs they lacked),
`docs/MAKE-APPS.md`, `AGENTS.md`, `web/lib/news.js`.

## Tests

From the Bandit tree, with a host gcc on PATH:

```
python <this folder>/tests/same_host.py                  # the decoder: 44 checks, under a second
python <this folder>/tests/same_host.py --wav out.wav    # a tornado warning as a WAV (24 kHz, mono, 16 bits)
python <this folder>/tests/same_host.py --decode in.wav  # a WAV of that kind decoded, with times
```

`same_host` makes alerts at 24 kHz with the right timing: 16 bytes of preamble, the header three times with 1 s gaps,
the 1050 Hz tone, a voice-like sound, `NNNN` three times. It checks: a clean alert (3 of 3 agree, the tone, one end of
message); noise at 12, 9 and 6 dB; levels from 120 counts to clipping, a fade to 1/12 and a rise, with the DAC path's
offset; both tones 1.5 % off, the baud 0.5 % off, and both; the tone 1.2 % high; one repeat with 12 bits wrong, one
drowned, two with 5 wrong each; one burst alone; 20 alerts at 8 dB with a damaged repeat and 20 at 3 dB; and no false
alert on a minute of speech-like sound, on the same with hiss, on a minute of noise, on short 1050 Hz bursts, on the EAS
two-tone, and on bursts that do not read as a header.

The emulator test, from the Bandit tree, after `make` (it needs `build/site` for the app build):

```
UV5R_APPS=<the folder with same/ in it> node <this folder>/tests/same_emu.mjs OUTDIR [--old BUILD_DIR_OF_1.24]
```

It builds the app as the web page does, puts it on the shelf at id 1, and runs the 1.25 image with `--listen out
--same`: no wire, the sound read from the DAC's output. It checks:
- WEATHER's part: it opens on the strongest (a signal on WX3), and UP, 7 and * tune as WEATHER's keys do;
- that Bandit Control's Listen gets the sound while the app is open, during an alert, and from the mode;
- the alerts: it plays the WAVs into the converter and checks the screens, the beeps, the list, the mode after EXIT;
- that Listen and the key beeps are the radio's again afterwards.

With `--old` it runs the same app on a 1.24 build (at id 30: 1.24 keeps id 1 for its own WEATHER) and checks the
notice.

The firmware's own tests that expected WEATHER built in install WX ALERT instead (`tests.diff`; set `WX_ALERT` to this
folder). `tests/live_emu.mjs` checks WEATHER's `~LA`/`~LB` lines and `go c`/`go s` on WX ALERT.

## Known limits

- Not tried on a radio or on a real broadcast. The emulator's DAC-output path is a model: on a radio the sound on that
  output depends on the receiver playing it (the squelch open, the volume path); the decoder does not care about the
  level, but a closed squelch gives it nothing.
- On a radio without the wire, a beep (the app's or a key's) covers the received sound while it lasts. The alert beeps
  wait for the station's tone to end for that reason; a header sent during a key beep can still be lost in part (the
  other two bursts usually carry it).
- The app holds the receiver while it is open (USER_APP_RX). WEATHER did not ask for it. The side is retuned only on
  EXIT with "listen after EXIT" on.
- `*` (and `go s`) block for half a second while the seven are read, as WEATHER's did. The decoder misses that time; a
  header sent then is usually caught by its other two bursts.
- Alerts heard as the mode are lost if the radio is switched off before the app is opened again.
- County names are not shown, only numbers: a table of 3,000 counties does not fit.
- The record's revision 1 room (256 bytes) keeps only the newest two or three alerts on a system without revision 2.
