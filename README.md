<p align="center">
  <img src="assets/logo.png" alt="OneFamily Logo" width="220"/>
</p>

<h1 align="center">OneFamily</h1>
<p align="center">
  <b>Universal USB & Bluetooth (DualSense) Controller Daemon & Companion App for PlayStation 4</b><br>
  <i>"No more console war - we are a family!"</i>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/GoldHEN-≥%202.4b18.10-0070D1?style=for-the-badge&logo=playstation" alt="GoldHEN >= 2.4b18.10"/>
  <img src="https://img.shields.io/badge/Version-v1.3.2--beta1-blueviolet?style=for-the-badge" alt="Version v1.3.2-beta1"/>
  <img src="https://img.shields.io/badge/Polling-250%20Hz%20(4ms)-brightgreen?style=for-the-badge" alt="250 Hz Polling"/>
  <img src="https://img.shields.io/badge/Platform-PlayStation%204-blue?style=for-the-badge" alt="Platform PS4"/>
  <img src="https://img.shields.io/badge/License-MIT-orange?style=for-the-badge" alt="License MIT"/>
</p>

---

## Table of Contents

- [Overview](#overview)
- [Screenshots](#screenshots)
- [Key Features](#key-features)
- [Supported Controllers](#supported-controllers)
- [System Requirements](#system-requirements)
- [Quick Start / Installation](#quick-start--installation)
- [Troubleshooting](#troubleshooting)
- [Bug Reports & Requesting New Controllers](#bug-reports--requesting-new-controllers)
- [Building from Source](#building-from-source)
- [Credits & Acknowledgements](#credits--acknowledgements)
- [License](#license)

---

## Overview

**OneFamily** lets you use almost any controller on a jailbroken PlayStation 4 with **GoldHEN**: Xbox, Nintendo Switch Pro, Google Stadia, DualShock 3, PC gamepads and arcade encoders over USB, and the PS5 **DualSense** over Bluetooth. The Switch Pro, Joy-Con and Xbox One S controllers can also connect over Bluetooth, as an experiment.

It has two parts:

- **The daemon** runs in the background and shows each controller to the PS4 as a virtual DualShock 4. It works everywhere, not only in some games: home screen, quick menu, user login, settings and local multiplayer.
- **The Companion App** installs the daemon, changes the settings, tests the controllers and remaps their buttons.

---

## Screenshots

<p align="center">
  <b>OneFamily starts with GoldHEN</b><br>
  <img src="assets/screenshots/02_daemon_notification.jpg" width="85%" alt="OneFamily message on the PS4 home screen"/>
</p>

| Setup | Settings |
| :---: | :---: |
| <img src="assets/screenshots/03_setup_guide.jpg" alt="Setup page"/> | <img src="assets/screenshots/04_settings_tab.jpg" alt="Settings page"/> |
| **Controllers** | **Buttons** |
| <img src="assets/screenshots/10_controllers.jpg" alt="List of the connected controllers"/> | <img src="assets/screenshots/06_buttons.jpg" alt="Buttons of an Xbox controller"/> |
| **DualSense** | **Input Tester** |
| <img src="assets/screenshots/08_dualsense_tab.jpg" alt="DualSense page"/> | <img src="assets/screenshots/05_tester_calibration.jpg" alt="Input Tester with vibration test and stick drift check"/> |
| **Info and updates** | **DualShock 4** |
| <img src="assets/screenshots/07_info_tab.jpg" alt="Info page"/> | <img src="assets/screenshots/11_dualshock4_tab.jpg" alt="DualShock 4 page"/> |
| **Diagnostics and bug report** | **Mouse and keyboard** |
| <img src="assets/screenshots/12_diagnostics.jpg" alt="Diagnostics page"/> | <img src="assets/screenshots/13_mouse_keyboard.jpg" alt="Mouse and keyboard page"/> |

---

## Key Features

**Controllers**
- **Up to 4 controllers by USB and up to 4 by Bluetooth**, with at most 4 virtual controllers in total. Each one can be used by a different PS4 user.
- **Plug and play:** connect, disconnect or swap controllers at any time, also during a game.
- **Vibration** with separate strong and light motors.
- **Motion sensors** of the DualSense, the Switch Pro Controller and third-party PS4 controllers. If the aim moves by itself, lay the controller on a table for a few seconds: OneFamily measures the drift and removes it, each time you connect the controller.
- **Guide / Home button** works as the PS button: tap for the home screen, hold for the quick menu.
- **Shortcuts** for controllers without a PS button or a touchpad. Hold **Share** (Back, View, Minus or Select) and press:

  | With Share | Result |
  | :--- | :--- |
  | D-pad Down | PS button |
  | D-pad Up, or Options / Start | Touchpad click in the middle |
  | D-pad Left or L1 | Touchpad click on the left |
  | D-pad Right or R1 | Touchpad click on the right |
  | Right stick | Touchpad swipe |

  Share alone still works. The button can be changed to L3, or the shortcuts turned off, in Settings.

**DualSense over Bluetooth (firmware 9.00 and later, experimental below)**
- Buttons, sticks, triggers and touchpad click from firmware 9.00 on.
- With **Extended mode**: vibration, touchpad, motion sensors, lightbar, player lights, battery level and adaptive triggers (*Hair Trigger*, *Continuous Resistance*, *Vibration / Bow*, *End-Stop Resistance*). See [the firmware table](#bluetooth-and-firmware).
- **Game audio (firmware 9.00, optional):** sounds that a game sends to the controller speaker, for example phone calls in GTA V, play on the DualSense. It is off by default: turn on **Game Audio** in the DualSense settings of the Companion App and plugins in the GoldHEN settings, then restart the game. Tested with GTA V only ([#154](https://github.com/ChiricoG/OneFamily/issues/154)).

**More controllers over Bluetooth (experimental, off by default)**
- Switch Pro, Joy-Con (together or one sideways), Xbox One S or Xbox Series, together with a DualSense or alone. Not tested on a console yet, see [More Bluetooth Controllers](#more-bluetooth-controllers).

**Companion App**
- **Setup:** installs the daemon and adds it to the GoldHEN AutoRun list. After an update it replaces the old daemon and keeps your settings.
- **Running check:** when OneFamily is not running, the app tells what was checked and what to do.
- **Settings:** stick deadzone (0 to 25%), trigger sensitivity, swapped bumpers and triggers, vibration, Switch button layout, notifications, Back / View button, shortcut button, More Bluetooth Controllers. Changes apply at once.
- **Input Tester:** sticks, triggers and all buttons, vibration test, and a 3 second drift check that suggests the deadzone. Press R3 for Test Mode, where no button controls the app. Hold R3 for 1 second to leave.
- **Controllers:** all connected controllers with their player, connection and battery. Press Square to make one vibrate and find it. A DualSense also has its own settings here, which apply to every connected DualSense.
- **Buttons:** open it from Controllers, for any controller that OneFamily uses. Select an action, press Cross, then press the button you want. The choice applies to every controller of the same model. After saving, confirm within 10 seconds, or the old buttons come back.
- **Sticks:** for generic gamepads, at the bottom of their Buttons page. If a stick moves the wrong way, select it, press Cross, push it up and then to the right. Try it, then keep it within 15 seconds, or the old setting comes back.
- **Original DualShock 4 (optional, only in games):** buttons, deadzones and vibration for each PS4 user. See [Original DualShock 4](#original-dualshock-4).
- **Diagnostics:** what works, what does not and what to do, and one report file for a bug report. See [Reporting Bugs](#reporting-bugs).
- **Mouse and keyboard (optional, by USB):** together they are one player, in games and in the PS4 menus. See [Mouse and Keyboard](#mouse-and-keyboard).
- **Updates:** finds new stable versions and downloads the PKG to `/data/pkg/`. Install it from the GoldHEN Package Installer. Pre-releases are only on the [Releases](../../releases) page.

---

## Supported Controllers

| Controller | Connection | Vibration | Motion | Notes |
| :--- | :---: | :---: | :---: | :--- |
| **Xbox Series X\|S, Xbox One, Elite** | USB | Yes | — | Official and licensed (PowerA, PDP, Razer, Hori, Nacon, GameSir and others) |
| **Xbox 360** | USB | Yes | — | Wired, and the wireless receiver (first controller only) |
| **PC controllers in XInput mode** | USB or 2.4 GHz dongle | Yes | — | 8BitDo, GameSir, EasySMX, Flydigi, Machenike and others |
| **Generic HID / DirectInput** | USB or 2.4 GHz dongle | Depends on the model | — | Logitech, 8BitDo, ShanWan, Betop and most PC gamepads |
| **Nintendo Switch Pro Controller** | USB | Yes | Yes | Third-party Switch controllers too, some without vibration or motion. Capture clicks the touchpad |
| **Nintendo Switch Pro Controller** | Bluetooth | If the PS4 allows it | If the PS4 allows it | Experimental and off by default, not tested on a console yet, see [below](#more-bluetooth-controllers) |
| **Joy-Con, together or one sideways** | Bluetooth | If the PS4 allows it | If the PS4 allows it | The same |
| **Xbox One S, with older software** | Bluetooth | Yes, from 9.00 | — | The same. Also controllers that connect as one (some 8BitDo, GuliKit and GameSir models) |
| **Xbox Series X\|S, Xbox One and Elite 2 with software 5 or later** | Bluetooth | Yes | — | Firmware 9.00 and later, connected from the app. Never tried with a real controller, see [below](#newer-xbox-controllers-by-bluetooth) |
| **Third-party PS4 controllers** | USB | Yes | Yes | Hori, Nacon, Razer, Brook, Qanba and others |
| **Google Stadia** | USB | Yes | — | |
| **DualShock 3** | USB | Yes | — | |
| **Arcade encoders for two players** | USB | — | — | Player 2 joins with the first button press |
| **PS2 adapter for two controllers** | USB | Yes | — | `0810:0001`, see below |
| **Mouse and keyboard** | USB | — | — | Off by default, not tested on a console yet, see [below](#mouse-and-keyboard) |
| **DualSense** | Bluetooth | Extended mode | Extended mode | Firmware 9.00 and later. Below 9.00: experimental, buttons only |

The original DualShock 4 is left to the PS4, which already supports it. Its buttons, deadzones and vibration can be changed in games, see [Original DualShock 4](#original-dualshock-4).

**Not supported today**
- DualSense over USB: the cable only charges it.
- DualSense Edge: the PS4 refuses it over Bluetooth (`0x802F3701` in the log). Earlier versions of this page said that it worked, which was wrong.
- Xbox Series controllers over Bluetooth, and Xbox One controllers updated to software 5 or later: they use Bluetooth Low Energy. From firmware 9.00 OneFamily can [connect them](#newer-xbox-controllers-by-bluetooth), but nobody has tried it yet: use a cable if you do not want to experiment.
- Other controllers, mice and keyboards over Bluetooth.
- Joy-Con 2 and the Switch 2 Pro Controller.
- Paddles of the Xbox Elite controllers.

<a id="dualsense-and-firmware"></a>

### Bluetooth and Firmware

USB controllers work the same on every supported firmware. Bluetooth depends on it:

| PS4 firmware | DualSense | Switch Pro, Joy-Con or Xbox One S (off by default) |
| :--- | :--- | :--- |
| 9.00, 12.50, 13.02, 13.04, 13.50, 13.52 | All functions (Extended mode) | Experimental. Nintendo: buttons and sticks, then motion sensors and vibration if the PS4 lets them through. Xbox One S: buttons, sticks, triggers and vibration |
| 10.01 | All functions, new in v1.3.2-beta1 and not tested with OneFamily yet | The same |
| Other versions from 9.00 to 14.02 | Safe mode: buttons, sticks, triggers and touchpad click. Extended mode is experimental | The same |
| 5.05 to 8.52 | Experimental: Safe mode, if OneFamily finds what it needs. [Read this first](#dualsense-by-bluetooth-below-firmware-900) | Experimental: no motion and no vibration, only where the DualSense is found too |

The last column, 10.01 in the DualSense column and everything below 9.00 are new in v1.3.2-beta1 and were not tested on a console yet. The Diagnostics page of the Companion App tells what works on your PS4.

**Pairing a DualSense** (for the others see [here](#more-bluetooth-controllers))
1. With the controller off, hold **Create** and **PS** until the lightbar blinks quickly.
2. On the PS4 open **Settings > Devices > Bluetooth Devices**.
3. Select **Wireless Controller** and confirm.

### Extra Buttons

New in v1.3.2-beta1, not tested on a console yet. Some controllers have buttons that a DualShock 4 does not have:

| Controller | Extra buttons |
| :--- | :--- |
| Xbox Series X\|S by USB, and licensed controllers with a Share button | Share |
| DualSense, Extended mode | Mute |

They do nothing until you choose: in the Companion App open **Controllers**, choose the controller, press **Cross** and go down to **Extra buttons**. They work in addition to the other buttons, so with Cross on the Share button of an Xbox controller, Cross still works too.

### Original DualShock 4

New in v1.3.2-beta1, not tested on a console yet. The PS4 reads its own controllers without OneFamily, so a GoldHEN plugin (`onefamily_dualshock4.prx`) changes what each **game** gets from them. The home screen and the PS4 menus stay as they are.

1. In the Companion App open **Controllers**, choose the DualShock 4 and press **Triangle**.
2. Turn on **Changes in Games**. Plugins must also be on in the GoldHEN settings. Then restart the game.
3. Change the buttons, the deadzones of sticks and triggers, or the vibration. A button set to **None** does nothing in games, which helps when it is broken and is pressed by itself. PS and Share belong to the PS4 and cannot be changed.

**All users** is the default for everybody. Choose a **User** to give them different settings: they follow the PS4 user, not the controller. Do not use it together with the GoldHEN plugin `gamepad_helper`, which changes the same buttons.

If a game does not start or the controller behaves strangely, turn the changes off on the same page. When you report it, attach `/data/onefamily/ds4_plugin.log`.

### Mouse and Keyboard

New in v1.3.2-beta1, not tested on a console yet. A USB mouse and a USB keyboard work together as **one** virtual DualShock 4. One wireless receiver for both is fine too. It is off by default.

1. In the Companion App open **Controllers > Mouse and keyboard** and turn on **Use as a Controller**.
2. Press a key or click. Only now they join as a player, and the PS4 asks who uses the controller. That first key does nothing else.
3. Set **Mouse Speed** with **Try the aim** on the same page (press R3). If slow movements do nothing in a game, raise **Deadzone of the Game**.

| Keys | Action | Keys | Action |
| :--- | :--- | :--- | :--- |
| W A S D | Left stick (Left Alt: walk slowly) | Mouse | Right stick |
| Space | Cross | Left / right click | R2 / L2 |
| Left Ctrl | Circle | Q / E | L1 / R1 |
| R | Square | Left Shift / V | L3 / R3 |
| F | Triangle | Esc / Tab | Options / Touchpad |
| Arrow keys | D-pad | End / Home | Share / PS |
| F11 | Driving mode: W and S press R2 and L2 | F12 | Pause, and back |

All of them can be changed on the **Keys** page, also to the side buttons or the wheel of the mouse.

**Good to know**
- **One player, one controller:** if you choose the user of your DualShock 4, the mouse and the keyboard take its place. Press PS on the DualShock 4 to go back. Choose another user or a guest to play as a second player.
- **Typing on the PS4 stops** while this is on. To type again, turn it off, then unplug the keyboard and plug it in again. F12 only pauses.
- **Games with their own mouse and keyboard support**, such as Final Fantasy XIV, work better with this off.
- **The aim is still a stick for the game:** it has the highest turning speed of a stick, so a very quick movement turns less than on a PC. Aim assist stays on.
- **Online games** can forbid it. Use it at your own risk.

The settings are in `/data/onefamily/kbm.ini`.

### PS2 Adapter for Two Controllers

<details>
<summary><b>Twin USB Joystick (0810:0001, experimental)</b></summary>

You can leave the adapter connected. With matching joystick collections (report IDs 1 and 2), each port waits for all buttons to be released. Hold **Cross (physical button 3) for half a second** on either controller, then release it. This requests the first available virtual pad and consumes the wake press. Brief taps, other buttons and stick movement cannot request a slot.

In Auto mode, choose a user, then repeat the Cross hold on the other controller for a second user or guest. Allow a few seconds between logins. Each controller keeps its physical port for input and vibration regardless of login order.

With the standard profile, hold **Select + Start for five seconds** on either controller to disconnect its virtual pad, including the last one. Release all buttons, then hold Cross for half a second to join again. This leaves the USB adapter connected and the wireless handset powered. Turning off only the handset can leave its virtual pad active if the receiver continues to stream idle reports. A short Select + Start still clicks the touchpad on release with the default shortcut settings.

**Select + D-pad Down** sends the PS button without changing the virtual connection. After disconnecting a pad from the PS4 quick menu, hold **Select + Start** for five seconds to clear the old virtual pad, release both buttons and hold Cross for half a second to rejoin.

Both ports use the same `0810_0001.ini` mapping. In-game rumble targets each port separately with `rumble = auto` or `rumble = 01 00 00 l r`. With both controllers in use, the Companion vibration test starts only the one shown in the Input Tester.

For this adapter, set `rumble_gain = 150` in the profile's `[Rumble]` section to boost both motors on both ports. The default is 100 percent. Use an integer from 0 to 200. Auto mode and the lowercase `l r` tokens saturate independently at 127. A profile reload applies changes to subsequent motor commands. `rumble = none` still disables output.

For PS, press Select first and then Down. Releasing Select before Down suppresses the remaining Down press until you release the direction. A direction pressed before Select reaches the game immediately.

</details>

---

## System Requirements

| | Minimum | Notes |
| :--- | :--- | :--- |
| **PS4 firmware** | 5.05 to 14.02 | Bluetooth: 9.00 or later, experimental below. See [the table](#bluetooth-and-firmware) |
| **GoldHEN** | **2.4b18.10** | 2.4b18.12 or newer recommended |

Any exploit that starts GoldHEN works. OneFamily was also reported to work with **nexHEN** ([#140](https://github.com/ChiricoG/OneFamily/issues/140)): load `onefamily.bin` there like other payloads.

> [!IMPORTANT]
> **GoldHEN 2.4b18.10 or newer is required.** Older versions cannot start payloads by themselves (AutoRun), and have a bug that stops controllers from being assigned to a user. Also turn on **Settings > GoldHEN > PayLoader > Enable AutoRun**.

---

## Quick Start / Installation

1. Download `onefamily_companion.pkg` from the [Releases](../../releases) page and install it with the GoldHEN Package Installer.
2. Open **OneFamily Companion**. It installs the daemon and adds it to AutoRun.
3. Check that **Settings > GoldHEN > PayLoader > Enable AutoRun** is on.
4. Turn the PS4 off and on again, then start GoldHEN. The message **"OneFamily Daemon ... Active"** appears.
5. Connect your controller.

**To update:** install the new PKG, **open the app once** so that it replaces the old daemon, then restart the PS4.

### Settings by Hand

The app writes its settings to `/data/onefamily/onefamily.ini`. These are only in the file:

| Setting | Values |
| :--- | :--- |
| `guide_action` | What the Guide / Home button does: `ps` (default), `share`, `touchpad` |
| `mode` | User of the controllers: `auto` (default), `merge` (always the first user), `secondary` (second user) |
| `multi_usb` | `1` (default) for up to 4 USB controllers, `0` for one |
| `disable_speaker` | `1` turns off the speaker of USB PS4 controllers. Default `0` |
| `dualsense_search` | `1` (default) searches what the DualSense needs over Bluetooth on firmwares without a table of addresses. `0` turns it off: on those firmwares only USB controllers work |
| `dualsense_pairing_fix` | `1` (default) for a DualSense that works right after pairing, on firmware 9.00 and 14.02. `0` turns the fix off |

Every controller can also have its own file, `/data/onefamily/controllers/<VID>_<PID>.ini`. The Buttons page of the app writes it. For controllers that are not generic it has one line per changed button, for example `l3 = touchpad` or `share = none`.

For generic gamepads the file has every button by number, for example `button3 = square`, and it can have the axes of the sticks. This right stick has its two axes swapped, and up and down inverted:

```ini
[Axes]
rx = rz
ry = z
[Invert]
invert_ry = 1
```

---

## Troubleshooting

### OneFamily does not start

Open the Companion App: if OneFamily is not running, it shows what is missing. The usual causes are a GoldHEN version older than 2.4b18.10, or AutoRun turned off.

<p align="center">
  <img src="assets/screenshots/09_not_running.jpg" width="70%" alt="Page shown when OneFamily is not running"/>
</p>

### DualSense connects, but no buttons respond

Sometimes the controller connects and then sends nothing ([#120](https://github.com/ChiricoG/OneFamily/issues/120), [#125](https://github.com/ChiricoG/OneFamily/issues/125)).

**Right after pairing:**
- **Firmware 9.00 and 14.02:** fixed since v1.3.1 (9.00 since v1.3.0), nothing to do.
- **Other firmwares:** the fix is still a test. While OneFamily is running, create the empty file `/data/onefamily/pairing.test` by FTP and wait for the message, then remove the DualSense from the Bluetooth devices and pair it again. It lasts until the PS4 restarts. It changes the Bluetooth code of the kernel in memory and could freeze the PS4, so close your games first.

**When it reconnects:** this can be a separate problem, not solved yet. Hold **PS** for about 10 seconds until the lightbar turns off, do not touch the controller for 6 minutes, then press **PS** once. In a test on firmware 14.02 this worked at the first attempt ([#152](https://github.com/ChiricoG/OneFamily/issues/152)), while quick retries failed for about five minutes. USB controllers are not affected.

### DualSense stays in Safe Mode even when Extended is saved

Extended 78-byte Bluetooth mode (`0x31`, required for wireless rumble, lightbar control, adaptive triggers, gyro, and touchpad) requires a verified kernel `bthid` context offset for your exact PS4 firmware (`FW 9.00`, `12.50`, `13.02`, `13.04`, `13.50`, `13.52`). On other firmware versions (such as `9.60`, `11.00`, `11.02`, `12.00`, `12.52`, `14.00`, `14.02`), OneFamily automatically stays in **Safe Mode (`0x01`, 10-byte)** to prevent kernel panics and packet drops while keeping all buttons, sticks, D-Pad, triggers, and the PS button working reliably.

**Firmware 10.01** also uses Extended mode since v1.3.2-beta1. The address comes from [AnyzBluetooth](https://github.com/z330/AnyzBluetooth), which used it on a console, and OneFamily uses it only if the kernel code of your PS4 gives the same one. Nobody has tried it with OneFamily yet. If the console stops, OneFamily goes back to Safe Mode at the next start; to try again, select Safe Mode and then Extended.

On the other firmwares you can opt in to **Companion App → Controllers → DualSense settings → Bluetooth Mode → Extended (Experim.)** (`dualsense_bt_mode = 2`). OneFamily then uses the context address it reads from the kernel code of your console. This has not been verified on your firmware and **may crash the console**: save your game first. If the console crashes while the mode is being tried, OneFamily goes back to Safe Mode at the next start; to try again, select another mode and then Experimental. Please report the result with your `onefamily.log`, so the offset can be added to the verified list.

### DualSense by Bluetooth below firmware 9.00

New in v1.3.2-beta1, **experimental**: nobody has tried it on a console yet.

Below 9.00 the addresses in the kernel are not known. OneFamily searches them when it starts, and there are two results:

- **Found:** pair the DualSense in the PS4 Bluetooth settings. Buttons, sticks and triggers work, vibration and motion sensors do not.
- **Not found:** nothing is changed, and the DualSense works only with a cable. The Diagnostics page of the Companion App and `/data/onefamily/onefamily.log` say it.

The PS4 may stop, as it did with an early version on 5.05, so **do not start OneFamily while a game is open**. If it stops, turn it on again: OneFamily starts without Bluetooth, and tries once more at the next restart. After a second time it stays off. To turn the search off yourself, add `dualsense_search = 0` to `/data/onefamily/onefamily.ini`.

Please report the result in an [issue](https://github.com/ChiricoG/OneFamily/issues), with your firmware and `onefamily.log`.

### More Bluetooth Controllers

New in v1.3.2-beta1, **experimental** and off by default: nobody has tried it on a console yet.

| Companion App > Settings > **More Bluetooth Controllers** | Controllers |
| :--- | :--- |
| **Nintendo** | Switch Pro Controller and Joy-Con |
| **Nintendo, Simple** | The same, buttons and sticks only. Choose it if a controller stops answering |
| **Xbox One** | Xbox One S controller with older software, and controllers that connect as one (some 8BitDo, GuliKit and GameSir models) |
| **Xbox Series** | Xbox Series, and Xbox One and Elite 2 with software 5 or later. The first time, connect them [from the app](#newer-xbox-controllers-by-bluetooth) |

One brand at a time, together with the DualSense, up to 4 Bluetooth controllers in all. By USB nothing changes, and both ways use the buttons that you changed for the controller.

1. Choose the brand. The Diagnostics page says when it is ready.
2. On the PS4, open **Settings > Devices > Bluetooth Devices**. Hold the pairing button until the lights move or blink, then choose the controller in the list. On the Switch Pro it is the small **sync button** next to the USB port, on a Joy-Con the one between **SL** and **SR**, on the Xbox controller the one at the top.
3. Press a button.

**Joy-Con:** as on the Nintendo Switch, two buttons choose how you hold them. The PS4 asks who uses the controller only after this.
- **L + R:** left and right Joy-Con together, as one controller.
- **SL + SR:** one Joy-Con sideways, for one player. It has no D-pad, right stick, Share, touchpad and R3. The Buttons page shows what each button does.
- **To change it:** turn the Joy-Con off with its small round button and on again, then press the other two buttons in the first 10 seconds.

**Nintendo:** OneFamily first uses buttons and sticks, then asks the controller for motion sensors and vibration. If the PS4 does not let those larger messages through, it goes back to buttons and sticks after 1.5 seconds. A Joy-Con with buttons and sticks only has a stick with eight directions.

**Xbox:** buttons, sticks, triggers and vibration. Xbox Series controllers, and Xbox One controllers updated to software 5 or later, use Bluetooth Low Energy: see [below](#newer-xbox-controllers-by-bluetooth).

**Below firmware 9.00** it is even more uncertain: it needs that OneFamily first finds what the [DualSense](#dualsense-by-bluetooth-below-firmware-900) needs, and there is no motion and no vibration.

If your PS4 does not have the expected code, nothing is changed, and the Diagnostics page says it. If the PS4 stops while the function is new, it stays off at the next start: turn it off and on again to retry. To use a Nintendo controller with a Nintendo Switch again, pair it there.

Please report the result in issue [#154](https://github.com/ChiricoG/OneFamily/issues/154), with your firmware and `onefamily.log`.

### Newer Xbox controllers by Bluetooth

New in v1.3.2-beta1, experimental, for firmware 9.00 and later. For Xbox Series controllers, and Xbox One and Elite 2 controllers updated to software 5 or later: they use Bluetooth Low Energy.

- **The search** was tried on one console with 9.00. It found 16 devices nearby, and the DualSense kept working.
- **The connection has never been tried with a real controller.** It follows the analysis of the kernel of 9.00.
- **Later firmwares:** nobody has tried it yet. The kernel is changed only if exactly six places have everything that is known from 9.00. If not, nothing is changed and the app says it.

The PS4 connects these controllers with its own Bluetooth driver, as it does with a DualShock 4. OneFamily asks for it, makes the kernel accept the model, and reads the buttons. After the first time, the Xbox button should be enough.

1. Save and close your game. Turn on the controller and hold the small button at the top until the Xbox logo blinks fast.
2. Open **Companion App → Diagnostics → Controllers** and press **Cross**, then **Cross** again to search. It lasts 30 seconds.
3. When the controller appears, press **Cross** to connect it, then a button on the controller. Meanwhile, press some buttons on your other controllers: they must keep working. OneFamily sets **Settings → More Bluetooth Controllers** to **Xbox Series**. A Nintendo or older Xbox One controller by Bluetooth stops working, the DualSense does not.
4. Press **Square** for the report and attach it to issue [#154](https://github.com/ChiricoG/OneFamily/issues/154).

Phones, watches and other devices nearby are only counted. Their names and addresses are not shown and not in the report.

If the PS4 stops, turn it on again: OneFamily does not search or connect until you ask for it. If the controller does not connect again by itself, connect it from the app and please report it. To use it with an Xbox or a PC again, pair it there. The battery level is not shown.

### Help with other Bluetooth controllers

New in v1.3.2-beta1.

OneFamily may support more Bluetooth controllers in the future. A small check tells what your console can do. It only reads and changes nothing.

1. While OneFamily is running, create the empty file `/data/onefamily/bluetooth.check` by FTP. Firmware 9.00 or later.
2. Wait for the message on the TV.
3. Add the lines with `Bluetooth check` from `/data/onefamily/onefamily.log`, and the lines below them, to issue [#154](https://github.com/ChiricoG/OneFamily/issues/154), with the model of your PS4 (CUH-...).

### Several USB controllers at the same time

Up to 4 USB controllers work at the same time, each as its own virtual DualShock 4. Two-player arcade encoders that expose both players in one USB interface are supported: player 2 joins on the first button press. Controllers are read in turn, so with two or more connected the latency can be a few milliseconds higher. To go back to a single controller, add `multi_usb = 0` to `/data/onefamily/onefamily.ini`.

### PS2 Classics games (Start / Select on PS3, Xbox, Switch, or HID controllers)

PS2 Classics on PS4 map PS2 **START** to the **right side of the DualShock 4 touchpad** and PS2 **SELECT** to the **left side of the touchpad** rather than Options/Share. Use the built-in universal touchpad zone shortcuts:
- **Select / Share / View + R1** (or **+ D-Pad Right**) = **Right Touchpad Click** (PS2 START)
- **Select / Share / View + L1** (or **+ D-Pad Left**) = **Left Touchpad Click** (PS2 SELECT)
- **Select / Share / View + D-Pad Up** (or **+ Start / Options**) = **Center Touchpad Click**
- **Select / Share / View + D-Pad Down** = **PS Button (Home / Quick Menu)**
- **Select / Share / View + Right Stick** = **4-Way Capacitive Touchpad Swipe**

### How to temporarily disable or uninstall OneFamily

To prevent the OneFamily background daemon from loading on boot:
1. Open `/data/GoldHEN/payloads.ini` via FTP or a PS4 file manager and remove (or change `= 1` to `= 0` on) the line `/data/payloads/onefamily.bin = 1`.
2. Optionally delete `/data/payloads/onefamily.bin` and uninstall the **OneFamily Companion** app from the PS4 home screen, then reboot the console.
3. If you used **Game Audio** or **Changes in Games**, turn them off in the app first, or remove the lines with `onefamily_` from `/data/GoldHEN/plugins.ini`.

---

## Bug Reports & Requesting New Controllers

Encountered a bug, crash, or have a controller that isn't recognized yet? We're actively expanding OneFamily and welcome community feedback!

Please open an issue on our [GitHub Issues Tracker](https://github.com/ChiricoG/OneFamily/issues).

### Requesting Support for a New Controller

To help us add support for your gamepad quickly, please include:
1. **Controller Brand & Exact Model** (e.g., *Razer Wolverine V2*, *8BitDo Ultimate 2.4G*, *Flydigi Vader 3 Pro*).
2. **Connection Type** (USB or 2.4 GHz wireless USB dongle).
3. **OPTIONAL: Hardware Identifiers (VID & PID)**:
   - Check `/data/onefamily/onefamily.log` on your PS4, or connect the controller to a PC (Device Manager > Hardware IDs).
   - Attach the report of **Companion App → Diagnostics** if you can, or `onefamily.log`: they also show how the controller answers.
4. **Behavior on PS4**: What happens when plugged in (e.g., does the notification appear, is it detected as Generic HID, or completely ignored?).

### Reporting Bugs

1. Open **Companion App → Diagnostics**. It shows what works, what does not and what to do.
2. Press **Cross** to create `/data/onefamily/report.txt`: the checks, your settings and the logs in one file. The names of the PS4 users and the Bluetooth addresses are hidden. If OneFamily has stopped, create it before you restart the PS4.
3. Copy the file to a PC by FTP, open an issue with the **Bug Report template** and attach it. Add your GoldHEN version: the app cannot read it.

**Triangle** shows the log on the TV, so a photo of it can help if you have no FTP. On versions without the Diagnostics page, attach `/data/onefamily/onefamily.log` and write your OneFamily and PS4 firmware versions.

---

## Building from Source

### Prerequisites
- OpenOrbis PS4 Toolchain
- LLVM Clang / LLD (`clang`, `ld.lld`)
- .NET 8 / 9 SDK (for `PkgTool.Core`)
- Python 3.x

### Build Commands (PowerShell)

```powershell
# 1. Build the OneFamily background daemon payload
.\build_daemon.ps1

# 2. Build and package the Companion App PKG
.\build_app.ps1
```

### Build Commands (Linux x86_64)

```bash
# Host tools (Ubuntu / Debian)
sudo apt-get install clang lld python3 curl dotnet-runtime-8.0

# 1. Download the pinned OpenOrbis toolchain (v0.5.4) into tools/ - first time only
./scripts/setup_toolchain.sh

# 2. Build the daemon and the Companion App PKG (or only the daemon: ./build.sh daemon)
./build.sh
```

`build.sh` always packages the daemon it has just compiled and leaves the tracked `app/assets/payload/onefamily.bin` untouched. For a release, copy `bin/onefamily.bin` over it before committing.

`scripts/readme_screenshots.sh` draws the app screenshots of this page again after a change to the UI.

The compiled binaries will be output to:
- `bin/onefamily.bin` (Daemon payload)
- `bin/onefamily_companion.pkg` (PS4 Companion Package)

---

## Credits & Acknowledgements

- **[Diram1x](https://github.com/Diramix)**: **Special thanks** for the pioneering research on PS4 Bluetooth allowlist patching and DualSense wireless HID communication, which inspired and served as the technical foundation for OneFamily's native Bluetooth DualSense integration.
- **[pedrond654](https://github.com/pedrond654)**: PS2 adapter support for two controllers.
- **[MaCHeaMaRoBi](https://github.com/MaCHeaMaRoBi)**: DualSense speaker audio, the analysis of the pairing problem and of Bluetooth Low Energy on firmware 9.00, and the first test of the search.
- **[ezecernadas](https://github.com/ezecernadas)**: found where the pairing problem happens in the kernel.
- **[GoldHEN Plugins SDK](https://github.com/GoldHEN/GoldHEN_Plugins_SDK)** (MIT): used by the game audio plugin.
- **[ItsJokerZz](https://github.com/ItsJokerZz)**: cause and first fix of the freeze under nexHEN.
- **[IceBorz](https://github.com/IceBorz)** and **[olvlid007](https://github.com/olvlid007)**: many console tests of the DualSense connection.
- **[z330](https://github.com/z330)** (AnyzBluetooth): results of a console with firmware 10.01, used for the DualSense in Extended mode.
- **AnyPad-PS4** (Vld439 / elmonomalvad0): basis of the generic HID support.
- **[Lucide](https://lucide.dev)**: icons of the Companion App.
- Everyone who tests the pre-releases and sends logs in the issues.

---

## License

This project is licensed under the **MIT License** - see the [LICENSE](LICENSE) file for details.
