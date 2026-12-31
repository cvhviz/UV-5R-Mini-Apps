# FOX HUNT

Finds a hidden transmitter on foot, on the selected side's frequency. Receive only.

| Key | What |
| --- | --- |
| UP, DOWN | more or less attenuation, six steps |
| MENU | marks the level at this stop. The level is then shown as STRONGER or WEAKER than there |
| * | tone on or off |
| 1 | takes the noise here as the floor: only what is 6 dB over it counts as a signal |
| 0 | new hunt |
| EXIT | leaves, and puts the receiver's gain back |

The tone goes from 300 to 2100 Hz and from two to seven beeps a second as the signal gets stronger.

## Attenuator

It holds the BK4819's gain at a fixed setting (`REG_7E`, `REG_13`) and adds the difference back to the level shown. The dB of each
setting are from the UV-K5 community's gain tables, not measured on this radio, so a level with ATT on is marked EST. The
steps are shown as the difference from the radio's own gain setting.

On an NRF radio with Bandit 1.26 on AM, AM FIX sets the gain itself: UP then says AM FIX SETS THE GAIN. Turn AM FIX off in the
RADIO menu to use the attenuator there. This is looked at when the app opens, so open it again after changing to or from AM.

## Tested

In the emulator (`fox_emu.mjs`): the screens, the tone's rate, marks, a fox that comes and goes, and that both registers are
as they were after ATT OFF and after EXIT. The emulator does not model the chip's gain or the tone's pitch as heard.

To try on a radio:

- [ ] each ATT step lowers the bar, and the level shown stays about the same
- [ ] with all of it on, how close a 1 W radio can come before the bar is full (signal leaks in through the case)
- [ ] the tone is heard over the received sound, and its pitch follows the signal
- [ ] receive is as before after EXIT with ATT on
