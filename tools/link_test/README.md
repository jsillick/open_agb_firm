# Link test

Finds out if a GBA game can exchange data with the ARM11 while it runs, which is needed for link cable games over Wi-Fi. The GBA hardware of the 3DS has no link port, so this uses the button registers: the game writes KEYCNT, whose mirror the ARM11 can read, and the ARM11 answers with button overrides, which the game reads from KEYINPUT. See `include/arm11/link_test_proto.h`.

- `make -C tools/link_test` builds `link_test.gba`. Copy it to `/3ds/open_agb_firm/` on the SD card.
- `make LINK_TEST=1 NO_DEBUG=1` builds an open_agb_firm that starts this program and nothing else. Run `make clean` before and after it.

The test takes about 40 seconds. The result is on the top screen and, after pressing POWER, in `link_test.sav` (plain text), next to the program or in the `saves` folder. If `GBAREMOTE.BIN` is on the SD card, Wi-Fi runs at the same time.

`pc/emulator_test.c` runs the GBA program in mGBA together with the ARM11's part of the protocol, also with simulated hardware that doesn't work. It needs mGBA's static library.
