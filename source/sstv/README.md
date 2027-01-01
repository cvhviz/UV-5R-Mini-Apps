# SSTV 1.7

Receives SSTV pictures (Robot 36 and PD120), as the space station sends them, and shows them on the radio's display while they come.
A phone or computer with Chrome takes them over Bluetooth on [this page](https://uv5r-sstv.ok1cdj.com/). Receive only, nothing to solder.

Made by @ok1cdj in [UV-5R-Mini-Apps](https://github.com/MegaTheLEGEND/UV-5R-Mini-Apps). 1.7 is that app's 1.6 with Bandit's screens. The
decoder and what goes to the phone are unchanged. The sound now comes from the system (SYS_FEATURE_HEAR), so it needs Bandit 1.25.

| Key | What it does |
| --- | --- |
| MENU | Settings: station, filters, size of the phone's picture, sound level, how it runs |
| V/M | The next station: 437.550, 145.800, your VFO, the typed one. Not while a picture comes |
| UP / DOWN | 2.5 kHz up or down, for the Doppler shift. Silent while a picture comes |
| 0-9 | A frequency in kHz, six digits |
| * | Clears the picture |
| EXIT | Back, or leave |

Any other key's beep marks a picture that is coming: the beep takes the output the sound is read from. BEEP OFF in the radio's menu avoids it.
In the large size a picture that is done is not kept on the display when the settings are opened; in the small size it is.

Tests: `tests/sstv_emu.mjs` plays whole pictures into the built firmware in the emulator (NRFB 1.29, NRF 1.26): both modes, a lost signal,
tuning in a picture, the settings, and a modelled phone that takes both sizes. Not yet tried on a radio. The phone's parts need an
emulator that has a phone for gBtRaw, which is not in the firmware's repository.
