# Replacing Nintendo's firmware

What the GamePad's stock firmware (7677) does, and where drc_selene stands. The aim: Nintendo's stage 2 loader starts
drc_selene directly, with no hook in Nintendo's program.

## Before it can start alone

- [x] The kernel as the bank's `LVC_` section, started by stage 2: in the emulator (`menu/tools/mkflash.py --direct`),
      also with the rest of Nintendo's program wiped. Not on a pad
- [ ] A check of the kernel before it starts: the early hook did one (CRC), stage 2 does none
- [ ] Keep what we read from Nintendo's bank: the `WIFI` section (the radio's firmware) and, **inside `LVC_`**, the
      radio's board settings (`nvramver=`, `kernel/src/radio.c`) and the NFC patch (0xb47bf, `kernel/src/nfc.c`)
- [ ] A way back: Nintendo's firmware kept in the other bank, and a switch to it
- [ ] A rescue for a menu that will not start: stage 2 has no fallback of its own
- [ ] The serial (UART) restore tested on the pad
- [ ] Updates without the Wii U installer, which needs Nintendo's firmware: Software Update or Wi-Fi
- [x] Starts in mode 5 (SYNC: pairing), 9 (TV: the remote), 11 (turn off), 12 (Emergency Mode), 2 and 14 (for a console,
  screen off: turned off), 6 (a console's update: handed to Nintendo's firmware). Tried in wup-emu only; Settings >
  System > Start Mode shows the mode
- [ ] Modes 2 and 14 for real: Nintendo's firmware connects to the console with the screen off. 1, 3, 4, 8, 10 and 13 are
  errors there and open the menu here; 7 never reaches us (its loader handles it)
- [ ] Without Nintendo's firmware: taking a console's update (mode 6) ourselves
- [ ] Low battery: a warning and a clean power-off (the menu only shows the level)

## Playing on the Wii U

- [x] Joining the console with the pairing Nintendo's firmware made (it is in the power chip, so it stays)
- [x] Picture and sound
- [ ] Buttons, sticks, touch, motion, rumble: written, to be confirmed on a console
- [x] Pairing with a new console (SYNC, the four symbols): `menu/stream/pair.c`, confirmed on a console
- [ ] Connecting at power-on, and again after a lost connection
- [x] Microphone: sent while the console asks for it, confirmed on a console
- [x] Camera: sent while the console asks for it; to be confirmed on a console
- [ ] NFC (amiibo): the driver exists for apps, the Wii U link does not use it
- [ ] The sensor bar when a game asks for it: the same
- [ ] The screen's refresh in step with the console's
- [ ] The settings the console sends the pad (taken, not applied)
- [ ] Wii mode on the GamePad: not looked at

## On its own

- [x] TV remote, brightness, volume, battery level, Wi-Fi settings, power off
- [ ] Turning the Wii U on from the GamePad
- [ ] Dimming and turning off when left alone
- [ ] Quick Start Menu, and notifications while the pad is off

## Finding out how Nintendo's does it

Run the stock firmware in the emulator and log what it does (the power chip, flash, the radio), then write our own from
those notes; none of its code goes in here. First: pairing, low battery, the special starts, turning the Wii U on.

## Not planned

- The dev-kit menu, and firmware updates sent by the console
