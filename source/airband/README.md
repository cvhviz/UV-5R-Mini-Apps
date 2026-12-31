# AIRBAND

Listens to aircraft, 108 to 137 MHz, AM. Receive only. Not for flying: lists change, and calls can be missed.

| Key | What |
| --- | --- |
| 0-9 | a channel by its name: 118.005, 118.010 and 118.015 are 8.33 kHz channels. 118.02 is 118.025 |
| UP, DOWN | the next channel of the list |
| * | scan the list, stop, or go on from a signal |
| = | the next list: COMMON, then your airports |
| MENU | squelch, watch 121.5, US or UK list, save, rename, erase |
| EXIT | leaves |

Four airports of your own, each with TOWER, GROUND, APPROACH, DEPARTURE, ATIS and CTAF. To save one: type the channel, press MENU
twice, choose the place with UP and DOWN (= is the next airport), press MENU.

With WATCH on, 121.5 is looked at every 2 seconds while the channel is quiet. It never cuts into a call, so it can miss one there.

## The law

In some countries listening to air traffic is not allowed without permission. The UK is one: see section 48 of the Wireless
Telegraphy Act 2006 and Ofcom's guidance.

## The common channels

Read 2026-12-30. US: the FAA's AIM, tables 4-1-2 and 4-1-3. UK: the AIP of 24 December 2026 for VOLMET (GEN 3.5), SAFETYCOM (GEN 3.4), and
gliding and parachuting (ENR 5.5). The microlight channel is from the CAA list of aeronautical radio stations.

## Tested

In the emulator (`airband_railroad_emu.mjs`), NRF and NRFB of Bandit 1.26. Not on a radio. On NRF the system's AM FIX does not work
inside an app, so strong stations may sound distorted there.

To try on a radio:

- [ ] a busy airport sounds as good as on the main screen
- [ ] the squelch opens on aircraft and is quiet between calls
- [ ] no ticks from the speaker while it scans, or every 2 seconds with WATCH on
- [ ] the main screen's receive is as before after EXIT
