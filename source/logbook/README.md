# LOGBOOK

A log of radio contacts for Bandit on the UV-5R Mini. Version 1.1, category Tools, by @cvhviz.

It builds for Bandit's app interface 1.212 (the build stamps 1.212), so it installs on Bandit 1.18 and later. The
radio's clock and the awake hold need Bandit 1.25 (`SYS_FEATURE_CLOCK`, `SYS_FEATURE_AWAKE`); on an older system the app
keeps its own clock as 1.0 did, and the radio may sleep while it is open. It was tried in the emulator only, not on a
radio.

What 1.1 changes:

- a name with each contact, filled in from the last contact with the same call;
- times from the radio's clock, so leaving the app or another app taking the scratch RAM no longer loses them;
- the set-time screen at opening when the clock is not set, with the last date known filled in;
- no sleep while the app is open;
- a 1.0 log is updated when it is opened, every contact kept;
- each `@log` line ends `<rcvd> <name>|<note>`.

The 1.0 files are kept in `1.0/`.

![The list](logbook.png)

| | | |
| --- | --- | --- |
| ![](previews/0-empty.png) | ![](previews/1-new-contact.png) | ![](previews/2-new-contact-filled.png) |
| ![](previews/3-list.png) | ![](previews/4-contact.png) | ![](previews/5-set-time.png) |
| ![](previews/7-delete.png) | ![](previews/6-full.png) | |

## Files

| File | What |
| --- | --- |
| `logbook.c` | the app: screens, keys, saving, the cable commands |
| `logcore.c`, `logcore.h` | the record, packing, dupes, the clock's sums and the cable line; no radio headers |
| `manifest.json` | the card (`sources`: the three files above, `logbook.c` first) |
| `logbook.png` | the card's picture, 512 x 512: the list in the emulator at 4x |
| `logbook_host.c`, `logbook_host.py` | the PC test of `logcore.c` |
| `logbook_emu.mjs` | the emulator test; with `--shots DIR` it also writes the previews |
| `previews/` | the screens from the emulator at 3x |
| `1.0/` | LOGBOOK 1.0, the version on the user's radio; the emulator test builds it to make a 1.0 log |

## Keys

| Where | Key | What |
| --- | --- | --- |
| List | MENU | a new contact |
| | UP / DOWN | pick one (newest at the top) |
| | 1 | open the one picked |
| | * | delete it, after MENU says yes |
| | 0 | set the clock (UTC) |
| | EXIT | leave (waits up to 6 s for a save the system holds back) |
| New contact | UP / DOWN | the field |
| | MENU | edit the field, change the mode, or save on SAVE CONTACT |
| | EXIT | drop the contact (asks first once a call is typed) |
| Set-time screen | digits | `YYYYMMDDHHMM`, UTC; * deletes one |
| | MENU | set the clock |
| | EXIT | back to the list; at opening it skips setting it, and contacts then have no time |
| Typing a call | keys | letters by taps; F (#) switches to digits; 1 is `/` in letters mode; * deletes |
| | MENU | done: the name is typed next |
| Typing a name | keys | letters by taps, digits, space, `.` and `-`; * deletes |
| | MENU | done: the SAVE row is picked, so MENU again saves |
| One contact | UP / DOWN | the newer or older one |
| | * | delete it |

A new contact starts with the call sign being typed. MENU after the call goes to the name. If an earlier contact with
the same call has a name, the newest such name is filled in; it can be changed, or MENU takes it. MENU then saves: call,
name and save are three presses of MENU. If the call is changed after a name was filled in and not edited, the name
changes with it (or is cleared when the new call has none). A typed name stays. The name is shown beside the call in the
list (as much as fits before the time) and under the call on the contact's screen. The frequency and mode come from `gVfo` (the active side):
AM and USB as set, FM or NFM by the side's bandwidth, and AUTO counts as AM in 108-137 MHz. The reports default to 59.
The frequency is typed as 8 digits with the point after the third (`14552000` is 145.52000 MHz), as on the main screen.
A report is 2 or 3 digits: R 1-5, S 1-9, T 1-9. The note takes up to 16 of the system's free-text characters. The name takes up to 12 of `A-Z`, `0-9`, space, `.` and
`-`; the system's name keyboard also offers `/ + # * ( )`, and the app refuses those with `A-Z 0-9 . - ONLY`.

## Design

### Storage and capacity

The log is the app's own record in the external flash (`SYS_FEATURE_STORE`, `app/appdata.h`), under the key
`0x314B424C` ("LBK1"), the same key as 1.0. The store keeps only the newest record of an app (`APP_Load` reads the newest
sector and checks its key), so a new key would not keep 1.0's record readable anyway. The format byte tells them apart:
1 is 1.0's, 2 is 1.1's.

| Part | Bytes | What |
| --- | --- | --- |
| head | 12 | generation (u32, raised at every change), count (u8), format 2 (u8), 2 bytes 0, the last UTC time the app knew (u32, 0 none) |
| contact | 32, or 41 with a name | see below; the oldest first |

| Bytes of a contact | What |
| --- | --- |
| 0-3 | time: unix seconds UTC, 0 when the clock was not set |
| 4-7 | bits 0-26 the frequency in 10 Hz (up to 1342 MHz), bits 27-29 the mode (0 FM, 1 NFM, 2 AM, 3 USB), bit 30 a name follows, bit 31 0 |
| 8-10 | bits 0-11 the report sent, 12-23 the report received, as numbers; 0 none |
| 11-19 | the call: 12 characters, 6 bits each |
| 20-31 | the note: 16 characters, 6 bits each |
| 32-40 | the name: 12 characters, 6 bits each; only when bit 30 is set |

A 6-bit character is 0 for the end, else 1 + its place in the system's free-text set
`` ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,-/?!'+#*()=:;@&%"<>$_`` (60 characters, `ui/textentry.c`). `|` is not in it,
so no stored call, name or note can hold one; a character outside the set is stored as `?`.

The layout is variable: the name takes room only when there is one. This was chosen so that every 1.0 log fits. A
1.0 contact is the same 32 bytes with bit 30 clear (1.0 wrote it 0), so a full 1.0 log (127 contacts, 8 + 127 x 32 =
4072 bytes) becomes 12 + 127 x 32 = 4076 bytes: exactly the room there is. A fixed 41-byte entry would hold only 99, and
28 contacts of a full 1.0 log would not fit.

| System | Bytes for the app | Contacts |
| --- | --- | --- |
| store revision 2 (`capacity()`) | 4076 | 127 without names, 99 if all have names |
| store revision 1 only | 256 | 7 without names, 5 with |
| no store table, or no sectors | none | as revision 2, in RAM only; the list says NOT KEPT |

The list's `N LEFT` and `!app info`'s `room` count contacts with names, so they never promise more than fits. When 32 to
40 bytes are left, a contact without a name still fits (`room 0`, MENU still starts one). Saving one with a name then
says `NO ROOM FOR A NAME` and goes to the name, so it can be cleared; nothing is dropped without being asked.

Only the head and the contacts are saved. When the log is full the title badge says FULL, MENU says LOG FULL: DELETE
ONE, and nothing is added. Nothing is ever dropped to make room.

### Updating a 1.0 log

When the app opens and the record under the key has format 1, it is converted in place: the contacts move 4 bytes on,
bit 30 is cleared in each, the format becomes 2, and the head's last time is the newest contact's time. If it would not
fit (it always does: see above), it is left alone and treated as unreadable, never written over. The new record is
marked unsaved and saved at once. Until that save is in, the flash still holds the 1.0 record, and the next opening
converts it again. The bottom line says `UPDATED: N KEPT`. 1.0 itself, if put back, finds format 2 and says NOT SAVED:
it shows an empty list and does not write over the 1.1 record (from 1.0's code, not tried).

A record under the key that is not whole (another format byte, a count past 127, a size that runs past the bytes) is
never written over: the list says NOT SAVED and nothing is saved while the app is open.

### Saving

The system allows one save every 5 s for each app. The app saves at once after a change. If the system refuses, it
tries again every second. EXIT with a change not yet saved says SAVING... and leaves as soon as the save is in, or after
6 s; a second EXIT leaves at once. `leave()` tries once more.

Until the flash has it, the change is also kept at the start of the scratch RAM (`SCRATCH_Get`), with a hash and a flag
that it is unsaved. The next opening in the same power-on takes that copy and saves it. The record in the scratch RAM is
also the app's working copy: the app's own RAM (1,536 bytes for all apps) is too small for 4 KB.

### The clock

On Bandit 1.25 and later the app uses the system's clock (`SYS_FEATURE_CLOCK`, `now()` and `set()`). That clock runs
from power-on to power-off, whatever app is open, and the monitor's `!time [unix]` reads and sets it. Bandit Control
sends `!time <unix>` on every connection when `!caps` lists `clock`. So times no longer depend on the scratch RAM, and
SDR, TEXT or anything else taking it does not lose them. This was the cause of contacts with no time in 1.0: 1.0 kept
its clock in the scratch RAM, which the next user of it cleared.

It is set three ways:

- the system's `!time <unix>` over the cable (Bandit Control does this when it connects);
- `!app time <unix>` while LOGBOOK is open, which calls the system's `set()`;
- on the radio: 0 in the list, then the 12 digits `YYYYMMDDHHMM` (UTC), MENU. Seconds are 0.

Times from 2020-01-01 to 2099-12-31 are taken; `set()` refuses others.

When the app opens and the clock is not set (`now()` is 0, after a power-on with no cable), it goes straight to the
set-time screen. The date part is already filled in from the head's last time known, so only the four digits of the time
are typed; * deletes back into the date when it is a new day. EXIT skips it: the bottom line says `NO TIME ON CONTACTS`,
and contacts logged then have time 0 and show `--:--`. If the clock is set over the cable while that screen is up, it
closes by itself and says `CLOCK SET`.

The head's last time is updated when the clock is set (saved only when the date changes, so the flash is not written
every time Bandit Control connects), when a contact is added, and before every save.

On a system without `SYS_FEATURE_CLOCK` the app keeps its own clock as 1.0 did: a unix time and the `gAppsUptimeMs` at
that moment, in the scratch RAM block. It lasts while the radio is on and nothing else takes the scratch RAM.

### Awake

In `enter()`, when the system has `SYS_FEATURE_AWAKE`, the app calls `hold(true)`. The system then neither sleeps nor
closes the app for SLEEP while LOGBOOK is open on the screen. The hold ends by itself when the app is left (the system
clears it at every app's opening, `app.c`), so `leave()` does nothing for it. The system's hold also keeps the
backlight lit (`light_wake()` while it is held, `app.c`), so with LOGBOOK open the screen stays on and uses the battery
as it would with BACKLIGHT ALWAYS.

### Dupes

A contact is a dupe when an earlier one has the same call on the same band, and the two are less than 24 hours apart.
A contact with no time counts as within the 24 hours. Bands are the amateur bands from 160 m to 23 cm (IARU and US
edges, `logcore.c` `BANDS`); outside them, the same whole MHz counts as the same band. The form shows
`DUPE: LOGGED hh:mm` while the call is typed, the save says `SAVED. IT IS A DUPE`, and the list and the contact show a
DUPE badge. A dupe is saved like any other.

### The look

As TEXT 2.1: the theme's ten colors read when the app opens (`SYS_FEATURE_THEME`), the system's top bar with a badge
(the count, FULL, or ABC/123 while typing), the system's badges (theme revision 4) and key line (revision 5) where the
system has them, else the app's own badges and the keys as words.

## Cable protocol

While LOGBOOK is open it sets `gMonApp` (saving the value it found) and the monitor passes `!app <args>` to it. `leave()`
puts the saved value back if `gMonApp` is still LOGBOOK's. The system calls `leave()` on every way out (EXIT, the
power switch, eviction); the emulator test tries EXIT. When the
app is not open, or a command is not one of these, the answer is the monitor's own error line
`@err ? (ping caps ...)`.

Each command is one line, lowercase, ended by CR or LF. Every reply line ends in CR LF. After the app's lines the
monitor adds `@ok`.

### `!app log [first [count]]`

```
@log <n> <time> <call> <hz> <mode> <sent> <rcvd> <name>|<note>
...
@end <total>
@ok
```

| Field | What |
| --- | --- |
| `n` | the contact's place, 1 the oldest. A delete moves the ones after it down by one |
| `time` | unix seconds UTC; `0` when the clock was not set |
| `call` | 1 to 12 of `A-Z`, `0-9`, `/` |
| `hz` | the frequency in Hz (a multiple of 10) |
| `mode` | `FM`, `NFM`, `AM` or `USB` |
| `sent`, `rcvd` | the reports as numbers (`59`, `599`); `0` none |
| `name` | after the space that follows `rcvd`, up to the `\|`: up to 12 of `A-Z`, `0-9`, space, `.`, `-`; may be empty |
| `note` | everything after the `\|`, up to 16 characters, may hold spaces; may be empty |
| `total` | how many contacts the log has |

`!app log` lists all of them, oldest first. `!app log 21 10` lists contacts 21 to 30 (fewer at the end). `first` must be
1 or more; `count` defaults to all from `first`. The `|` is always there, and neither field can hold one, so a reader splits at the first `|` after the seventh space.
1.0's lines had ` <note>` after `rcvd` and no `|`: a line with no `|` is a 1.0 line. The longest line is under 100
characters.

Example:

```
!app log
@log 1 1798466703 W1AW 145520000 FM 59 59 |
@log 2 1798466718 K2BB/P 145520000 FM 59 57 |PARK 1234
@log 3 1798473610 W1AW 145520000 FM 59 59 HIRAM|
@log 5 1798473639 K2BB/P 145520000 FM 59 55 AL B.|POTA K-1234
@end 5
@ok
```

The monitor sends each line as it is made, and the cable waits for it: for 127 contacts about 8 KB, which at the
cable's 11.5 KB/s is about half a second (worked out, not measured). Over Bluetooth a long reply can be cut by the link's send budget (`bt_le.c` `send_wait`), so a client should
ask in pages of 10 there, and may on the cable too.

### `!app time <unix>` and `!app time`

```
!app time 1798466700
@ok
!app time
@time 1798466712
@ok
```

`unix` is decimal seconds from 1577836800 (2020-01-01) to 4102444799 (2099-12-31); anything else is the error line.
Without a number the app answers the time now, `0` when it is not set. Both use the system's clock when it has one, so
they agree with the monitor's own `!time`.

### `!app info`

```
@info LOGBOOK 1.1 count 2 max 127 room 97 clock 1798466712 store flash unsaved 0
@ok
```

| Field | What |
| --- | --- |
| `count`, `max`, `room` | contacts in the log; how many fit without names in an empty log; how many more fit with names |
| `clock` | the time now, `0` not set |
| `store` | `flash` kept in the flash; `none` the system has no store for the app (kept in RAM only); `unreadable` the flash has a record that is not whole and is not written over |
| `unsaved` | `1` while a change waits for the system's 5 s |

## Tests

From the tree (`Open-UV5R-Mini-Bandit`, with `build/fw` and `build/site` built):

```
export TOOLCHAIN=<the pi32v2 toolchain's bin> PI32V2_TOOLS=$TOOLCHAIN UV5R_APPS=<a checkout of UV-5R-Mini-Apps>
python3 <this folder>/logbook_host.py
node <this folder>/logbook_emu.mjs
node <this folder>/logbook_emu.mjs --shots <this folder>/previews     # the pictures; logbook.png is written there too
```

`logbook_host.py` compiles `logbook_host.c` with `logcore.c` (clang on macOS, gcc elsewhere, or `CC`) with `-Wall -Wextra
-Werror -Wconversion` and runs it. It checks:

- packing: every field at its widest, a 12-character name, 32 bytes without a name and 41 with one, every character of
  the set, characters outside it (`|` among them) as `?`, and that no byte value in any place reads back as `|`;
- the record: 127 without names in 4076 bytes, 99 with names, a mix with deletes of named and unnamed contacts at the
  start, middle and end, the room counts, short, foreign or overlong records not valid, 7 and 5 in 256 bytes;
- migration from 1.0 records written by the test's own copy of 1.0's packing: a full log of 127 (all kept, 4076 bytes,
  the last time the newest contact's), three, eight with one that has no time, an empty one, seven in 256 bytes, one
  that does not fit (left unchanged), a short one and another format (not touched), a 1.1 record (not migrated again);
- dupes over named and unnamed entries, and the name lookup (the newest earlier contact with the call that has a name);
- the clock: dates there and back from 2020 to 2099, leap days, wrong dates, the seconds, the base moved on, the
  millisecond wrap; the date the set-time screen starts with;
- the cable line with and without a name and a note, its longest length, numbers, reports, calls and names.

`logbook_emu.mjs` builds 1.1 and 1.0 with the page's toolchain (`tests/userbuild.mjs` `buildCode`), puts one of them on
the shelf with its two data sectors, and runs `emu/boot_chain.py --serve --texts --pins --ext`. The comment at its top
lists the steps: 1.1 on an empty flash (the set-time screen, EXIT skips it, a contact with time 0 and the line ending
`|`); a log made by 1.0, and 1.0's clock gone after SDR takes the scratch RAM; the app updated to 1.1 with its data
sectors kept and the emulator restarted (the 1.0 log taken with its times, saved in format 2, the set-time screen with
2026-12-28 filled in, four digits set the system's clock); the system's `!time` reaching new contacts; names typed,
filled in and taken away when the call changes; SLEEP at 1 MIN (no sleep in 75 s with LOGBOOK open, the panel asleep 61 s
after EXIT); the clock kept after EXIT, SDR and opening again; a delete and the wait for a save; the flash record read
back from the dumped image; restarts with the set-time screen closed by `!time` and skipped by EXIT; no hook after EXIT;
a full 1.0 log of 127 taken in 4076 bytes, and NO ROOM FOR A NAME with 32 bytes left. With `--shots` the screen is drawn
(`--lcd`) and `--texts` is left out, as its hooks replace the drawing calls; the checks of printed text are then reported
as skipped.

Results on 2026-12-28 (macOS, the Bandit 1.25 tree, `build/fw` rebuilt): `logbook_host: all passed: 116 checks, 0
failed`; `logbook_emu: all passed` (85 checks, about 100 s); with `--shots`: all passed, 21 checks of printed text
skipped (about 150 s). The 1.0 host test counted 213 because it checked each of 127 adds on its own; 1.1 checks those
loops as one each, and has more cases.

## Limits and what was not tried

- Not tried on a radio, and not over Bluetooth. Not tried with Bandit Control itself: its `!time` on connecting and its
  reading of the new lines are from the coordinator's description, not run here.
- Tried only on this tree's system (Bandit 1.25, interface 1.212). Not tried on a system without `SYS_FEATURE_CLOCK` or
  `SYS_FEATURE_AWAKE` (the app's own clock, sleep as before), with store revision 1, or without theme revisions 4 and 5.
- The app needs a build with the monitor (`ENABLE_REMOTE=1`, the default); without it `MON_Line` and `gMonApp` are not
  declared and it does not compile.
- Opening LOGBOOK takes the scratch RAM, as TEXT and SDR do: an app in the background ends. Another user of the scratch
  RAM clears any change not yet saved (and, without the system's clock, the app's own clock).
- A change the system has not saved yet (two changes within 5 s) is lost if the radio is switched off within those
  5 s, or if EXIT runs out of its 6 s.
- The system's clock is lost at power-off. Without the cable, the time must be typed after each power-on (the date is
  filled in, and is right unless the radio was off past midnight UTC).
- With the awake hold the backlight stays on while LOGBOOK is open (the system's choice, `app.c`).
- Times are stored to the second and shown to the minute. There is no time zone other than UTC.
- A name or a note can't be edited once the contact is saved; delete and log it again.
- No export on the radio. Bandit Control reads `!app log` (its Logbook page) and writes ADIF or CSV.
- The manifest has no `id`: the page builder gives an app a free one when it is installed.
