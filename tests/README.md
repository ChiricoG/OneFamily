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
