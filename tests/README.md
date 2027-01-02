## Twin USB Joystick host test

Run from the repository root on Linux with GCC and the OpenOrbis SDK headers.
Set `OO_PS4_TOOLCHAIN` to the SDK directory containing `include/orbis`.

```sh
gcc -std=gnu11 -O1 -g -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -no-pie -fsanitize=address,undefined -Idaemon/include -Iinclude \
    -idirafter "$OO_PS4_TOOLCHAIN/include" -idirafter "$OO_PS4_TOOLCHAIN/include/orbis/_types" \
    tests/twin_usb.c daemon/src/generic_hid.c daemon/src/translator.c -o /tmp/onefamily-twin
/tmp/onefamily-twin
```

The test uses a hardware descriptor and synthetic reports. It mocks virtual slots, time, profile reads and USB transfers. It checks join deferral, simultaneous input, shortcuts, stale reports, rumble routing, disconnect and single-pad fallback.

The wake tests require a released button sample followed by 500 ms of Cross alone on the same port. They cover a held button at plug-in, a short tap, invalid button combinations, interrupted reports and two concurrent holds.

The power tests cover the five-second hold boundary, short taps, interrupted input, releasing buttons before wake, deferred joins and reverse-order reconnection. Short and held PS presses must leave the connection unchanged. A simulated three-second hold on a single pad also checks directional input after release. Profile selection and menu navigation still require a console test.

On a console, boot with the adapter attached and leave both pads idle. Verify that no user picker appears. Join with port 2 first, then port 1. Disconnect each in turn, including the last active pad. Verify that both stay idle until another button press. Verify separate players in a local multiplayer game, independent in-game rumble and a clean reconnect after unplugging the adapter.

The shortcut tests cover both PS release orders and independent direction input. Gain tests check every pair of motor values on both ports at 150 percent for auto mode and the single-port template. They also cover invalid values, reload defaults, disabled rumble and single-pad isolation.

## Generic controllers host test

`generic_hid.c` runs the real driver and HID parser with simulated controllers. Build it like `multi_usb.c` below, with `-lm`. It checks that the controllers in the built-in list are read from their own descriptor, that the fragile chipsets are never asked for it, the settings for Home, Back / View, triggers and bumpers, the Switch vibration values, the axes of the profile file (also on the controllers with a fixed layout, and on one without an Rz axis), and the change to generic mode for a controller of a PS4 brand that does not send PS4 reports. On a console, check a controller of the built-in list, the vibration of a Switch Pro Controller, and that a real PS4 controller of one of those brands still works.

## Multiple USB controllers host test

`multi_usb.c` runs the real driver, detection and HID parser on a simulated USB bus. Build it like the test above, adding `daemon/src/controller_detect.c`:

```sh
gcc -std=gnu11 -O1 -g -w -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -no-pie -fsanitize=address,undefined -Idaemon/include -Iinclude \
    -idirafter "$OO_PS4_TOOLCHAIN/include" -idirafter "$OO_PS4_TOOLCHAIN/include/orbis/_types" \
    tests/multi_usb.c daemon/src/kbm.c daemon/src/app_link.c daemon/src/generic_hid.c daemon/src/translator.c \
    daemon/src/controller_detect.c -lm -o /tmp/onefamily-multi
/tmp/onefamily-multi
```

It also runs the real link with the Companion App (`daemon/src/app_link.c`): the list of controllers, USB and Bluetooth together, "press the button you want" and the vibration of a single controller. The extra buttons are here too: the place of the Xbox Share button in reports of every known length, a short press, the rules for Mute and the DualSense Edge, and that the PS4 never gets their bits.

On a console, check Share on an Xbox Series controller, and Mute, back and Fn buttons on a DualSense and a DualSense Edge in Extended mode: each does nothing at first, then only what was chosen.

It checks two identical XInput controllers (separate input and rumble), unplugging one of them, a quick replug, a keyboard on the same bus, a two-player arcade encoder, the button and the stick that the Companion App asks for, the `multi_usb = 0` setting, and that a DualShock 4 on the cable is left to the PS4 while its copies are used. On a console, also check the input latency with two controllers and one of them idle, and that Rest Mode still works.

## Several controllers in one USB device

`extra_players.c` runs the same driver with devices where every interface is a controller: the X-Arcade Tankstick in both modes, as in the log of issue #163, and the Xbox 360 wireless receiver. Build it like `multi_usb.c`, which has to be in the same folder. It checks that player 2 joins with a button and not before, that each player has own buttons, vibration and light, that the same buttons on two interfaces are one player, that a controller that waits takes no place from others and no time from player 1, that turning it off or errors on its interface do not touch player 1, and that the device is closed once. The end is random: any device, button, error and unplugging in any order.

On a console, check both modes of a two-player stick: nobody else joins when playing alone, separate players in a local game, the trackball, and unplugging.

## Mouse and keyboard host tests

`kbm.c` runs the real reader and the real link with the Companion App on a simulated USB bus, with transfers in the background and one after the other. It checks keyboards, gaming mice, combined receivers and keyboards that send every key as a bit; that nothing is opened while the function is off; that the player joins only at the first key or click; pause, "press the key you want", unplugging, errors, a PS4 that does not release the device, and that controllers and headsets with a keyboard interface are never touched.

`kbm_step.c` checks the conversion in `include/onefamily_kbm.h`: the camera of a simulated game has to turn as far as the mouse moved, at 30 and 60 fps.

```sh
gcc -std=gnu11 -O1 -g -w -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -no-pie -fsanitize=address,undefined -fno-sanitize=alignment -Idaemon/include -Iinclude \
    -idirafter "$OO_PS4_TOOLCHAIN/include" -idirafter "$OO_PS4_TOOLCHAIN/include/orbis/_types" \
    tests/kbm.c daemon/src/app_link.c daemon/src/controller_detect.c -lm -o /tmp/onefamily-kbm
ASAN_OPTIONS=detect_leaks=0 /tmp/onefamily-kbm
gcc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -Iinclude -idirafter "$OO_PS4_TOOLCHAIN/include" \
    -idirafter "$OO_PS4_TOOLCHAIN/include/orbis/_types" tests/kbm_step.c -lm -o /tmp/onefamily-kbm-step
/tmp/onefamily-kbm-step
```

On a console, check that the PS4 gives the mouse too (`onefamily.log`: `claim=0x00000000` for each interface), the line `reading in the background works`, that the PS4 asks for the user only after the first key, and how the aim feels at 30 and 60 fps.

## Motion sensor drift host test

`motion.c` runs the drift correction and the PS4 and Switch translators on simulated sensors: a controller on a table, in a hand, moved slowly, with vibration and with a changing error. Build it like the first test, with `tests/motion.c daemon/src/translator.c -lm`. The DualSense is tested in `bt_reconnect.c`. On a console, check with a game that uses motion that the aim stops after 2 seconds on a table, and that a slow movement in the hand is not stopped.

## bthid context host test

`bthid_context.c` runs the context resolver on a synthetic code image laid out like FW 9.00. Kernel calls are simulated.

```sh
gcc -std=gnu11 -O1 -g -w -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -no-pie -fsanitize=address,undefined -Idaemon/include -Iinclude \
    -idirafter "$OO_PS4_TOOLCHAIN/include" -idirafter "$OO_PS4_TOOLCHAIN/include/orbis/_types" \
    tests/bthid_context.c daemon/src/translator.c -lm -o /tmp/onefamily-ctx
/tmp/onefamily-ctx && /tmp/onefamily-ctx crash
```

On a console with a verified firmware (9.00, 12.50, 13.02, 13.04, 13.50, 13.52), `onefamily.log` must contain `bthid context: ... (matches the verified offset)`. The address is used for Game Audio and for Bluetooth Low Energy, not for Extended mode.

## DualSense speaker test host test (Issue #154)

`speaker_test.c` runs the one-shot speaker test against a simulated `/dev/bt` that enforces the link capacity. Build it like `bthid_context.c`, with `daemon/src/translator.c` and `-lm`. It checks the report layout, CRC, sequence numbers, timing, that the larger limit is only there while an audio report is sent, and that nothing is written on other firmwares, in Safe Mode or when the request file cannot be deleted. It also simulates a link that stays busy for 60 ms after each report, as seen on a console, and a connection that goes silent after two input reports. It cannot tell whether the controller plays the sound. It also checks the disconnect test (Issues #120, #125): one request per file, only on FW 9.00.

`speaker_audio.c` runs the game audio with a simulated game, encoder and link: when it starts and stops, vibration at the same time, more controllers, missing modules. After FW 9.00 it also checks the search in the kernel: found at any place, refused when one byte of the compared parts is different, the crash guard, and nothing sent when it is not recognised. Build it in the same way. It cannot tell whether a real console with another firmware has the same code.

`gen_speaker_tone.c` generates `daemon/include/speaker_test_tone.h` (needs `libopus-dev`) and checks the result by decoding it.

## DualSense connection host test (Issue #152)

`bt_reconnect.c` runs the whole Bluetooth driver against a simulated `/dev/bt` with the events of Issue #152: a DualSense that sends two reports and then nothing (#120, #125), and its next connection. It checks that `/dev/bt` stays open, that the virtual pad is kept, that a second DualSense is not disturbed, that a held button is released during the pause of the reconnection fix, and the event log. It also checks Extended mode: it starts without a change of the kernel, stays off when the 78-byte report is refused, is tried below 9.00 only if the kernel allows it and with its crash guard, and goes back to Safe Mode when no buttons arrive. Build it like `bthid_context.c`, with `daemon/src/translator.c` and `-lm`. It cannot tell whether a real console recovers. `VERBOSE=1` prints the log. Run it also with `crash`: the start after the console stopped.

`pairing_test.c` checks the pairing test of the same problem on a code image laid out like the FW 9.00 disassembly of Issue #154: only the four bytes of the jump change, they are restored, and any other code is refused, on every firmware from 9.00 on. Run it also with `crash`, `twice`, `after`, `blocked` and `update`: the starts after a crash of the console. Build it like `bthid_context.c`, with `daemon/src/translator.c`.

`reconnect_fix.c` checks the reconnection fix of Issue #120 in the same way: only the padding between functions and four places change, everything comes back, any other code is refused, and the crash guard stays until a DualSense has worked. It also checks the comparison below 9.00, which changes nothing. Run it also with `-`, `p`, `c`, `po`, `cr`, `crx`, `r`, `b` and `bx`: the files left on the disk by the last start. It does not run the new code. Build it like `pairing_test.c`.

`usb_pair.c` checks the DualSense on the cable, also two at once and while somebody plays with another controller: without PS only the Bluetooth of a controller from another console is turned off, one press pairs it and turns it on, a controller in use over Bluetooth is left alone, and the kernel change is refused on any other code and comes back. It checks the search for the code on firmwares without known places, where one different byte is enough to change nothing, and the crash guard. The controller and the registration in the kernel are simulated. Build it like `pairing_test.c`, without `translator.c`.

`vpad_connection.c` checks the virtual pads next to other controllers (Issues #152 and #157): `scePadSetConnection` is used only for a lone pad in Merge mode, and never to disconnect. It also lets users log out (#166) with up to four virtual pads and original controllers: only the pads of who left are turned off. It includes `daemon/src/vpad.c` and needs no other file.

## Bluetooth Low Energy controllers host test (Issue #154)

`ble_search.c` runs the search and the connection with a simulated `/dev/bt` that has the commands, events and errors of FW 9.00.
- **Search:** nothing starts without a request, the driver is always asked to end it, nothing is called when the chip has no Low Energy or when a kernel below 9.00 does not have the same parts, the numbers of 5.05 with the safe copy of the kernel, the crash guard, rest mode, how the parts that a device sends are read, and that only a real table is accepted on other firmwares.
- **Connection:** the steps, each error of the driver, a busy driver, an old pairing that is removed only after a first refusal, controllers that the PS4 connects by itself, cancel, rest mode, and that only Xbox controllers with a public address can be chosen.
- **Privacy:** names and addresses of other devices, and the address of the controller, are never in the log.

Build it like `bthid_context.c`, without other files, then run it alone and with `crash`. `VERBOSE=1` prints the log. It cannot tell what a real console and a real controller answer.

## More Bluetooth controllers host test (Issue #154)

`more_bluetooth.c` runs the whole Bluetooth driver with a simulated `/dev/bt`, a Switch Pro Controller, Joy-Con, an Xbox One S controller, a DualSense and the real bytes of FW 9.00 around the second vendor. It checks:
- **Kernel:** nothing changes while the function is off, only the products of the chosen brand are accepted, nothing is changed when one place is not as expected, the change of brand without a restart, rest mode, the crash guard, and the extra comparison of FW 13.52.
- **DualSense Edge:** off, nothing is changed and the driver is not asked. On, only Sony products from the DualSense up are accepted, for every product number. A DualSense and another brand at the same time, on and off without a restart, other code in any of the five places, the crash guard.
- **Nintendo:** a DualSense at the same time, the change to full reports and the way back when the kernel drops them, buttons that stay held without new reports, vibration.
- **Joy-Con:** no virtual pad before the choice, L + R and SL + SR, one half that goes away and comes back, the buttons, stick and motion sensors of each way.
- **Xbox One S:** both report formats, the Xbox button, the battery and vibration.
- **Limits:** four players with pairs of Joy-Con, the virtual pad of a controller that is off, a brand that is turned off while its controller is connected, the color of the game, the swipe with a controller that sends nothing, a vibration that has to end while the link is busy.
- **Xbox Series:** the sixth place, for the keys of Low Energy, nothing changed when there are not exactly six, the way back for the other brands, its buttons with Share and vibration.
- **Below 9.00:** the sixth place found by the search, nothing sent when Extended mode cannot be tried, the crash guard of the reports to other brands, also when the disk is full.

Build it like `bthid_context.c`, with `-fno-sanitize=alignment`, `daemon/src/translator.c` and `-lm`, then run it alone, with `crash` and with `crash again` (the first and the second time in a row). `VERBOSE=1` prints the log. It cannot tell whether a real console pairs with the controllers.

## Search of the DualSense places host test

`allowlist_search.c` checks the search on firmwares without a table: it finds the places of every table on an example kernel, also below 9.00 and across two blocks, and changes nothing when one is missing, in doubt, or when the kernel is not recognized. The example kernel has as many other comparisons as the real ones (Issues #160, #161), and the layout of FW 5.05 is found by its jumps. The check of Low Energy below 9.00 must find its signs, show no addresses and only read: with one part missing, twice or in another order, Xbox Series controllers stay off. It also checks which kernels allow Extended mode below 9.00, the crash guard, rest mode and a start without a restart of the console. Build it like `bthid_context.c`, with `daemon/src/translator.c`. It cannot tell if a kernel below 9.00 has these places.

## Settings host tests

`config_test.c` checks the INI parser of the daemon (an empty file while the app is writing, limits, comments) and the stick deadzone for every setting. Build it like `bthid_context.c`, with `daemon/src/translator.c` and `-lm`.

`app_config.cpp` checks the settings and controller profiles written by the Companion App: swapped buttons, defaults, names of the buttons for every type of controller, axes of the sticks, lines that must stay in the file and the way back to the old buttons. It needs no SDK: `tests/host` replaces the console functions.

```sh
g++ -std=c++14 -g -w -fsanitize=address,undefined -DAPP_ROOT='"app"' -Itests/host -Iapp/src -Iinclude \
    tests/app_config.cpp app/src/i18n.cpp -o /tmp/onefamily-app
/tmp/onefamily-app
```

## Companion App buttons

`app_input.cpp` runs the real main loop of the app with simulated controllers. It checks that no button controls the app in Test Mode, that tests do not disturb each other and that pages do not change by themselves. It also goes through the page of every kind of controller, its buttons, "Try It" and the sticks of a generic gamepad, with a controller that disappears, a held button and no answer in every dialog. The Diagnostics page is tested with real files: the checks, a long log, a report that cannot be saved, that no name of a PS4 user and no Bluetooth address gets into the report, and that the report stays in English.

On a console, check that Square makes the right controller vibrate with two controllers connected, that "press the button you want" does not open a PS4 menu with the PS button, and that the old buttons come back without an answer.

```sh
g++ -std=c++14 -g -w -fsanitize=address,undefined -DGRAPHICS_USES_FONT -DAPP_ROOT='"app"' -Itests/host -Iapp/src -Iapp/src/common -Iinclude \
    $(pkg-config --cflags freetype2) tests/app_input.cpp app/src/config_manager.cpp app/src/hid_profile.cpp app/src/i18n.cpp \
    app/src/controllers_page.cpp app/src/kbm_page.cpp app/src/connect_page.cpp app/src/diagnostics_page.cpp -o /tmp/onefamily-input
ASAN_OPTIONS=detect_leaks=0 /tmp/onefamily-input
```

## Original DualShock 4 host test

`ds4_plugin.c` runs the whole GoldHEN plugin, with its real hook code, on simulated ScePad functions: buttons, deadzones and vibration for each user, controllers of OneFamily that must not change, one ScePad function used inside another, another plugin that was there first, and the settings file (`include/onefamily_ds4.h`) that the app writes. Without AddressSanitizer: the hooks need memory close to the code.

```sh
G=plugin/goldhen_sdk
gcc -std=gnu11 -O1 -g -w -no-pie -fcf-protection=none -fsanitize=undefined -fno-sanitize=alignment -D__FINAL__=1 \
    -Iplugin -Iinclude -I$G/include -idirafter "$OO_PS4_TOOLCHAIN/include" -idirafter "$OO_PS4_TOOLCHAIN/include/orbis/_types" \
    tests/ds4_plugin.c $G/source/Detour.c $G/source/HDE64.c -o /tmp/onefamily-ds4
/tmp/onefamily-ds4
```

On a console, check with a DualShock 4 in a game that a button set to None does nothing, that an Xbox controller of another user is not changed, that turning the changes off brings everything back, and `/data/onefamily/ds4_plugin.log`: every hook should be 1.

## Is OneFamily running?

`app_health.cpp` checks the message that the app shows when the payload does not answer. It runs the real installer, the real check and the real main loop of the payload with a simulated clock: not restarted yet, never started, stopped, old version still running, Rest Mode, wrong clock, damaged files.

```sh
gcc -std=gnu11 -g -w -fsanitize=address,undefined -Dmain=daemon_main -Idaemon/include -Iinclude \
    -idirafter "$OO_PS4_TOOLCHAIN/include" -idirafter "$OO_PS4_TOOLCHAIN/include/orbis/_types" -c daemon/src/main.c -o /tmp/onefamily-main.o
g++ -std=c++14 -g -w -fsanitize=address,undefined -Itests/host -Iapp/src -Iinclude tests/app_health.cpp /tmp/onefamily-main.o \
    app/src/config_manager.cpp app/src/i18n.cpp -o /tmp/onefamily-health
ASAN_OPTIONS=detect_leaks=0:detect_stack_use_after_return=0 /tmp/onefamily-health
```

## Companion App screens

`ui_preview.cpp` draws every screen of the app with the real UI code, also with long names, errors and four controllers, and writes them as PPM images. It fails if texts overlap, are cut or leave the area that every TV shows, or if a text leaves its card. It needs FreeType (`libfreetype-dev`) and `stb_image.h` from the SDK.

```sh
mkdir -p /tmp/onefamily-ui
g++ -std=c++14 -O2 -w -DGRAPHICS_USES_FONT -DAPP_ROOT='"app"' -Itests/host -Iapp/src -Iapp/src/common -Iinclude \
    $(pkg-config --cflags freetype2) -idirafter "$OO_PS4_TOOLCHAIN/include" \
    tests/ui_preview.cpp app/src/ui.cpp app/src/ps_background.cpp app/src/config_manager.cpp \
    app/src/hid_profile.cpp app/src/common/graphics.cpp app/src/i18n.cpp \
    -Wl,--wrap=_ZN7Scene2D8DrawTextEPcP11FT_FaceRec_ii5ColorS3_ -Wl,--wrap=_ZN7Scene2D13DrawRectangleEiiii5Color -lfreetype -o /tmp/onefamily-preview
/tmp/onefamily-preview /tmp/onefamily-ui
```

A language as second argument draws the screens in that language:

```sh
/tmp/onefamily-preview /tmp/onefamily-ui it
```

## Translations

The texts of the app are written in English in the code. `app/assets/lang/*.po` has one file per language, with the English text as the key.

- New and changed texts stay in English during development. They are translated in every language when a new version is prepared, beta or stable.
- `lang_check.py` compares the files with the code. Wrong values (`%s`, `%d`), double entries and characters that the fonts do not have are errors. Missing and old translations are only counted; with `--release` they are errors too. The check of the characters needs `pip install fonttools`.

```sh
python3 tests/lang_check.py -v          # -v lists the missing texts
python3 tests/lang_check.py --release   # before every new version, then ui_preview in every language
python3 tests/lang_check.py --list      # empty file for a new language
```

A new language also needs a line in `I18n::LANGUAGES` and `console_language()` (`app/src/i18n.cpp`) and in `app/pkg.gp4`. The fonts have the Latin characters of Western Europe and 5,500 Chinese characters.

`scripts/generate_icons.js` generates the icons in `app/assets/icons` from the npm package `lucide-static`.
