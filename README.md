# Bandit apps

The app catalog of Bandit, the edition of Open UV-5R Mini for the Baofeng UV-5R Mini. Bandit Control reads it from this branch
and offers these apps under **Bandit Apps**. Every app here is built for Bandit's app interface (1.212), so it installs on
Bandit 1.18 and later. The official firmware's apps are in the project's own catalog (Sean's Apps in Bandit Control).

| App | Version | By | What it does |
| --- | --- | --- | --- |
| SDR | 1.12 | @cvhviz | A panadapter: the band around a frequency, signals listed, WFM broadcast, tuning to what it finds. Receive only |
| TEXT | 2.4 | Open UV-5R Mini (MegaTheLEGEND and contributors); Bandit's look by @cvhviz | Text messages to other radios with this app, as a chat in Bandit's look. On Bandit 1.22 it keeps listening after EXIT. Experimental |
| WX ALERT | 1.4 | @cvhviz | The weather radio and its alerts in one app, in WEATHER's place and number (Bandit 1.25 builds WEATHER in no more): the seven channels with their levels, the strongest found, and the NOAA alert bursts (SAME) decoded, with the event, areas and times, warnings sounded, the last 10 kept, and listening after EXIT. Bandit Control's Weather panel and BUTTON MAP keys set to WEATHER find it. Needs Bandit 1.25. Receive only |
| LOGBOOK | 1.4 | @cvhviz | A log of your contacts kept in the radio: call and the operator's name (filled in from the last contact with that call), frequency and mode from the VFO, reports, a note and UTC time, with dupes marked. It takes the time from the radio's clock (Bandit 1.25 and Bandit Control). Bandit Control reads it and exports ADIF or CSV. A 1.0 log is kept |
| RANGE | 1.3 | @cvhviz; packets through TEXT's modem code (Open UV-5R Mini) | A range test between two radios: one pings, the other answers with how strongly it heard it; success rate and both levels. Sends your call sign. Experimental |
| MARINE | 1.5 | Open UV-5R Mini (@MegaTheLEGEND); Bandit's look by @cvhviz | The marine VHF channels, ship and coast side. Receive only |
| SAT | 1.4 | Open UV-5R Mini (@MegaTheLEGEND); Bandit's look by @cvhviz | FM satellites, with the Doppler shift followed through the pass. Receive only |
| AIRBAND | 1.1 | @cvhviz | Aircraft, 108 to 137 MHz, AM: common US or UK channels, four airports of your own, a scan and a watch on 121.5. Receive only. In some countries, the UK among them, listening to air traffic is not allowed without permission. Not for flying |
| RAILROAD | 1.3 | Open UV-5R Mini (@TrimbleSoftware); Bandit's look by @cvhviz | The analog AAR railroad channels, 001-097 and 107-196, with a scan. Receive only |
| FOX HUNT | 1.3 | @cvhviz | Finds a hidden transmitter on foot: a tone that rises with the signal, an attenuator in six steps and marks to compare stops. Receive only |
| SSTV | 1.7 | Open UV-5R Mini (@ok1cdj); Bandit's look by @cvhviz | Pictures sent by radio (Robot 36, PD120), as the space station sends them, on the display and to a web page over Bluetooth. Receive only. Needs Bandit 1.25 |

TEXT, MARINE, SAT, RAILROAD and SSTV are from [MegaTheLEGEND/UV-5R-Mini-Apps](https://github.com/MegaTheLEGEND/UV-5R-Mini-Apps); MARINE 1.5 and SAT 1.4 change their screens and key help and have a squelch; SAT sets the highest angle with 4 and 6; their sources are in `source/`. TEXT 2.1 to 2.4 change only its screens and how it is left (its radio packets are 2.0's, so it talks with the official TEXT); its source is in `source/text`. The sources of WX ALERT, LOGBOOK, RANGE, AIRBAND, RAILROAD and FOX HUNT, with their notes, are in `source/`. RAILROAD's channels, scan and squelch work as in the original's 1.1. WX ALERT, LOGBOOK, RANGE, AIRBAND, RAILROAD, FOX HUNT, SSTV and the new screens and squelch of MARINE and SAT have been tried in the emulator only, not yet on a radio.
Licence: LICENSE.md (MIT with the Commons Clause and a credit condition): you may use and share these apps with credit, not sell them.

Layout, as the Open UV-5R Mini site has it: `market/index.json` (the system these are built for, and each app's file, size and
CRC), `market/<version>/x-<app>-<app version>.bin` (a new name for each version, so that a list fetched before still finds its files), `apps/index.json` (sources and manifests), `apps/pictures/<app>.png`.
