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

<p align="center">
  <a href="https://paypal.me/chiricogdev"><img src="assets/donate.svg" alt="Donate with PayPal" width="230"/></a>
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
- [Support the Project](#support-the-project)
- [Credits & Acknowledgements](#credits--acknowledgements)
- [License](#license)

---

## Overview

**OneFamily** lets you use almost any controller on a jailbroken PlayStation 4 with **GoldHEN**: Xbox, Nintendo Switch Pro, Google Stadia, DualShock 3, PC gamepads and arcade encoders over USB, and the PS5 **DualSense** over Bluetooth. Xbox, Switch Pro and Joy-Con controllers can also connect over Bluetooth.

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
| **Connect an Xbox controller by Bluetooth** | **Connected** |
| <img src="assets/screenshots/14_connect_bluetooth.jpg" alt="Search for Xbox controllers nearby"/> | <img src="assets/screenshots/15_connected.jpg" alt="The steps of the connection, all done"/> |
| **Diagnostics and bug report** | **Mouse and keyboard** |
| <img src="assets/screenshots/12_diagnostics.jpg" alt="Diagnostics page"/> | <img src="assets/screenshots/13_mouse_keyboard.jpg" alt="Mouse and keyboard page"/> |

---

## Key Features

> **v1.3.2-beta1:** the functions marked **New** are complete, but not confirmed on a console yet. If one does not work, open an [issue](https://github.com/ChiricoG/OneFamily/issues) with the [report](#reporting-bugs) of the Companion App.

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

**DualSense over Bluetooth**
- Buttons, sticks, triggers and touchpad click from firmware 9.00 on. Older firmwares: see [below](#dualsense-by-bluetooth-below-firmware-900).
- With **Extended mode**: vibration, touchpad, motion sensors, lightbar, player lights, battery level and adaptive triggers (*Hair Trigger*, *Continuous Resistance*, *Vibration / Bow*, *End-Stop Resistance*). See [the firmware table](#bluetooth-and-firmware).
- **Game audio (firmware 9.00, optional):** sounds that a game sends to the controller speaker, for example phone calls in GTA V, play on the DualSense. It is off by default: turn on **Game Audio** in the DualSense settings of the Companion App and plugins in the GoldHEN settings, then restart the game. Tested with GTA V.

**More controllers over Bluetooth (New)**
- **Xbox Series, Xbox One and Elite 2:** connect them in the Companion App. See [Xbox Controllers by Bluetooth](#xbox-controllers-by-bluetooth).
- **Switch Pro and Joy-Con**, together or one sideways. See [Switch Controllers by Bluetooth](#switch-controllers-by-bluetooth).
- They work together with a DualSense and with controllers by USB.

**Companion App**
- **Setup:** installs the daemon and adds it to the GoldHEN AutoRun list. After an update it replaces the old daemon and keeps your settings.
- **Running check:** when OneFamily is not running, the app tells what was checked and what to do.
- **Settings:** stick deadzone (0 to 25%), trigger sensitivity, swapped bumpers and triggers, vibration, Switch button layout, notifications, Back / View button, shortcut button, More Bluetooth Controllers, DualSense Edge. Changes apply at once.
- **Input Tester:** sticks, triggers and all buttons, vibration test, and a 3 second drift check that suggests the deadzone. Press R3 for Test Mode, where no button controls the app. Hold R3 for 1 second to leave.
- **Connect by Bluetooth (New):** finds the Xbox controllers nearby and connects the one you choose. On the Controllers page.
- **Controllers:** all connected controllers with their player, connection and battery. Press Square to make one vibrate and find it. A DualSense also has its own settings here, which apply to every connected DualSense.
- **Buttons:** open it from Controllers, for any controller that OneFamily uses. Select an action, press Cross, then press the button you want. The choice applies to every controller of the same model. After saving, confirm within 10 seconds, or the old buttons come back.
- **Sticks (New):** for generic gamepads, at the bottom of their Buttons page. If a stick moves the wrong way, select it, press Cross, push it up and then to the right. Try it, then keep it within 15 seconds, or the old setting comes back.
- **Original DualShock 4 (New, optional, only in games):** buttons, deadzones and vibration for each PS4 user. See [Original DualShock 4](#original-dualshock-4).
- **Diagnostics (New):** what works, what does not and what to do, and one report file for a bug report. See [Reporting Bugs](#reporting-bugs).
- **Mouse and keyboard (New, optional, by USB):** together they are one player, in games and in the PS4 menus. See [Mouse and Keyboard](#mouse-and-keyboard).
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
| **Nintendo Switch Pro Controller** | Bluetooth | If the PS4 allows it | If the PS4 allows it | New. See [below](#switch-controllers-by-bluetooth) |
| **Joy-Con, together or one sideways** | Bluetooth | If the PS4 allows it | If the PS4 allows it | New. See [below](#switch-controllers-by-bluetooth) |
| **Xbox Series X\|S, Xbox One, Elite 2** | Bluetooth | Yes | — | New. Firmware 9.00 and later, connected from the app. See [below](#xbox-controllers-by-bluetooth) |
| **Xbox One S with its first software** | Bluetooth | Yes, from 9.00 | — | New. Also controllers that connect as one (some 8BitDo, GuliKit and GameSir models) |
| **Third-party PS4 controllers** | USB | Yes | Yes | Hori, Nacon, Razer, Brook, Qanba and others |
| **Google Stadia** | USB | Yes | — | |
| **DualShock 3** | USB | Yes | — | |
| **Arcade encoders for two players** | USB | — | — | Player 2 joins with the first button press |
| **PS2 adapter for two controllers** | USB | Yes | — | `0810:0001`, see below |
| **Mouse and keyboard** | USB | — | — | New. Off by default, see [below](#mouse-and-keyboard) |
| **DualSense** | Bluetooth | Extended mode | Extended mode | Firmware 9.00 and later. Below 9.00: New, buttons only |
| **DualSense Edge** | Bluetooth | Extended mode | Extended mode | New. Off by default, see [below](#dualsense-edge) |

The original DualShock 4 is left to the PS4, which already supports it. Its buttons, deadzones and vibration can be changed in games, see [Original DualShock 4](#original-dualshock-4).

**Not supported today**
- DualSense and DualSense Edge over USB: the cable only charges them.
- Other controllers over Bluetooth, and Xbox controllers over Bluetooth below firmware 9.00: use a cable.
- Mice and keyboards over Bluetooth.
- Joy-Con 2 and the Switch 2 Pro Controller.
- Paddles of the Xbox Elite controllers.

<a id="dualsense-and-firmware"></a>

### Bluetooth and Firmware

USB controllers work the same on every supported firmware. Bluetooth depends on it:

| PS4 firmware | DualSense | Xbox controllers | Switch Pro, Joy-Con |
| :--- | :--- | :--- | :--- |
| 9.00, 10.01, 12.50, 13.02, 13.04, 13.50, 13.52 | All functions (Extended mode) | Yes (New) | Buttons and sticks, then motion and vibration if the PS4 allows it (New) |
| Other versions from 9.00 to 14.02 | All functions (New). If they do not work on your PS4, [Safe Mode](#dualsense-stays-in-safe-mode-even-when-extended-is-saved): buttons, sticks, triggers and touchpad click | The same | The same |
| 5.05 to 8.52 | Safe mode, only if OneFamily finds what it needs (New). [Read this first](#dualsense-by-bluetooth-below-firmware-900) | No, use a cable | Only where the DualSense works too: no motion and no vibration (New) |

OneFamily changes the Bluetooth of the PS4 only if it finds everything it needs in the system, otherwise nothing is changed. The Diagnostics page of the Companion App tells what works on your PS4.

**Pairing a DualSense** (others: [Xbox](#xbox-controllers-by-bluetooth), [Switch](#switch-controllers-by-bluetooth))
1. With the controller off, hold **Create** and **PS** until the lightbar blinks quickly.
2. On the PS4 open **Settings > Devices > Bluetooth Devices**.
3. Select **Wireless Controller** and confirm.

### Extra Buttons

**New in v1.3.2.** Some controllers have buttons that a DualShock 4 does not have:

| Controller | Extra buttons |
| :--- | :--- |
| Xbox Series X\|S, and licensed controllers with a Share button | Share |
| DualSense, Extended mode | Mute |
| DualSense Edge, Extended mode | Mute, the two back buttons, the two Fn buttons |

They do nothing until you choose: in the Companion App open **Controllers**, choose the controller, press **Cross** and go down to **Extra buttons**. They work in addition to the other buttons, so with Cross on the Share button of an Xbox controller, Cross still works too.

### Original DualShock 4

**New in v1.3.2.** The PS4 reads its own controllers without OneFamily, so a GoldHEN plugin (`onefamily_dualshock4.prx`) changes what each **game** gets from them. The home screen and the PS4 menus stay as they are.

1. In the Companion App open **Controllers**, choose the DualShock 4 and press **Triangle**.
2. Turn on **Changes in Games**. Plugins must also be on in the GoldHEN settings. Then restart the game.
3. Change the buttons, the deadzones of sticks and triggers, or the vibration. A button set to **None** does nothing in games, which helps when it is broken and is pressed by itself. PS and Share belong to the PS4 and cannot be changed.

**All users** is the default for everybody. Choose a **User** to give them different settings: they follow the PS4 user, not the controller. Do not use it together with the GoldHEN plugin `gamepad_helper`, which changes the same buttons.

If a game does not start or the controller behaves strangely, turn the changes off on the same page. When you report it, attach `/data/onefamily/ds4_plugin.log`.

### Mouse and Keyboard

**New in v1.3.2.** A USB mouse and a USB keyboard work together as **one** virtual DualShock 4. One wireless receiver for both is fine too. It is off by default.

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
| **PS4 firmware** | 5.05 to 14.02 | Bluetooth: 9.00 or later, only a part below. See [the table](#bluetooth-and-firmware) |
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
| `dualsense_pairing_fix` | `1` (default) for a DualSense that works right after pairing, on firmware 9.00, 12.50 and 14.02. `0` turns the fix off |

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
- **Firmware 9.00, 12.50 and 14.02:** fixed, nothing to do. 12.50 since v1.3.2, 14.02 since v1.3.1, 9.00 since v1.3.0.
- **Other firmwares:** the fix is still a test. While OneFamily is running, create the empty file `/data/onefamily/pairing.test` by FTP and wait for the message, then remove the DualSense from the Bluetooth devices and pair it again. It lasts until the PS4 restarts. It changes the Bluetooth code of the kernel in memory and could freeze the PS4, so close your games first.

**When it reconnects:** this can be a separate problem, not solved yet. Hold **PS** for about 10 seconds until the lightbar turns off, do not touch the controller for 6 minutes, then press **PS** once. In a test on firmware 14.02 this worked at the first attempt ([#152](https://github.com/ChiricoG/OneFamily/issues/152)), while quick retries failed for about five minutes. USB controllers are not affected.

### DualSense stays in Safe Mode even when Extended is saved

Extended mode is needed for vibration, motion sensors, touchpad, lights and adaptive triggers. Since v1.3.2 it works without any change to the PS4 kernel, from firmware 9.00 on: OneFamily asks the PS4 to send one larger message to the controller, and starts the mode only if the PS4 accepts it. In Safe Mode the buttons, sticks, triggers and touchpad click still work.

The **Diagnostics** page of the Companion App tells why a DualSense is in Safe Mode:
- **Firmware below 9.00**: only Safe Mode is available.
- **The PS4 did not accept Extended mode**: turn the controller off and on again.
- **No buttons arrived with Extended mode**: on a firmware where it was not confirmed yet, OneFamily goes back to Safe Mode after two connections without buttons. To try again, select **Safe Mode** and then **Extended** in Companion App → Controllers → DualSense settings → Bluetooth Mode.

If it stays in Safe Mode on firmware 9.00 or later, please open an issue with the report of the Diagnostics page.

### DualSense by Bluetooth below firmware 9.00

**New in v1.3.2.** Below 9.00 the addresses in the kernel are not known. OneFamily searches them when it starts, and there are two results:

- **Found:** pair the DualSense in the PS4 Bluetooth settings. Buttons, sticks and triggers work, vibration and motion sensors do not.
- **Not found:** nothing is changed, and the DualSense works only with a cable. The Diagnostics page of the Companion App and `/data/onefamily/onefamily.log` say it.

The PS4 may stop, as it did with an early version on 5.05, so **do not start OneFamily while a game is open**. If it stops, turn it on again: OneFamily starts without Bluetooth, and tries once more at the next restart. After a second time it stays off. To turn the search off yourself, add `dualsense_search = 0` to `/data/onefamily/onefamily.ini`.

If the DualSense is found but does not work, open an [issue](https://github.com/ChiricoG/OneFamily/issues) with the [report](#reporting-bugs).

### DualSense Edge

**New in v1.3.2.** The PS4 accepts only the normal DualSense, so this model has its own setting. It works together with a DualSense and with the brand chosen in More Bluetooth Controllers.

1. In the Companion App set **Settings > DualSense Edge** to **On**.
2. With the controller off, hold **Create** and **PS** until the light blinks quickly.
3. On the PS4 open **Settings > Devices > Bluetooth Devices** and choose it.

It works like a DualSense, and you can give the back and Fn buttons a [function](#extra-buttons).

**If it does not work,** open Diagnostics and look at **DualSense**. If this PS4 does not have what the Edge needs, nothing is changed and the DualSense works as before. If the PS4 stopped, the setting stays off: turn it off and on to try again.

### Xbox Controllers by Bluetooth

**New in v1.3.2.** For Xbox Series X|S, Xbox One and Elite 2 controllers, on firmware 9.00 and later. The PS4 connects them with its own Bluetooth, no adapter is needed.

**The first time**
1. Save and close your game. If the controller was never updated, update it once with the **Xbox Accessories** app on a PC.
2. Turn the controller on and hold the small button at the top until the Xbox logo blinks fast.
3. In the Companion App open **Controllers > Connect by Bluetooth** and press **Cross** to search. It lasts up to 30 seconds.
4. When your controller appears, press **Cross** to connect it, then press a button on it.

After that, press the Xbox button: the PS4 connects it by itself while OneFamily is running. To use the controller with an Xbox or a PC again, pair it there.

**Good to know**
- Buttons, sticks, triggers and vibration work, and you can give the Share button a function. The battery level is not shown.
- The app sets **Settings > More Bluetooth Controllers** to **Xbox Series**. A DualSense keeps working, a Switch controller by Bluetooth does not: one brand at a time.
- Phones and other devices nearby are only counted. Their names and addresses are not shown and not saved.

**An Xbox One S controller with its first software**, and controllers that connect as one, use the older kind of Bluetooth. Choose **Xbox One** in **More Bluetooth Controllers**, then connect it in the PS4: **Settings > Devices > Bluetooth Devices**.

**If it does not work,** the app says what to do. If the PS4 stopped, Bluetooth for these controllers stays off: turn **More Bluetooth Controllers** off and on to try again.

### Switch Controllers by Bluetooth

**New in v1.3.2.** For the Switch Pro Controller and Joy-Con, together with a DualSense or alone.

1. In the Companion App set **Settings > More Bluetooth Controllers** to **Nintendo**.
2. Hold the sync button until the lights move: on the Switch Pro next to the USB port, on a Joy-Con between **SL** and **SR**.
3. On the PS4 open **Settings > Devices > Bluetooth Devices**, choose the controller and press a button.

**Joy-Con:** as on the Nintendo Switch, two buttons choose how you hold them. The PS4 asks who uses the controller only after this.
- **L + R:** left and right Joy-Con together, as one controller.
- **SL + SR:** one Joy-Con sideways, for one player. It has no D-pad, right stick, Share, touchpad and R3. The Buttons page shows what each button does.
- **To change it:** turn the Joy-Con off with its small round button and on again, then press the other two buttons in the first 10 seconds.

**Motion sensors and vibration** depend on the PS4: OneFamily asks the controller for them, and goes back to buttons and sticks if the PS4 does not let them through. If a controller stops answering, choose **Nintendo, Simple**: buttons and sticks only.

**If it does not work,** open Diagnostics: it says if this PS4 has what is needed. If the PS4 stopped, turn **More Bluetooth Controllers** off and on to try again. To use the controller with a Nintendo Switch again, pair it there.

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

## Support the Project

OneFamily is free and open source, and it will stay that way. If it is useful to you, you can support its development with a donation:

<p align="center">
  <a href="https://paypal.me/chiricogdev"><img src="assets/donate.svg" alt="Donate with PayPal" width="230"/></a>
</p>

Donations are optional and go to the maintainer, [ChiricoG](https://github.com/ChiricoG). They do not unlock features, early versions or priority support. Testing pre-releases and sending logs in the [issues](https://github.com/ChiricoG/OneFamily/issues) helps just as much.

---

## Credits & Acknowledgements

- **[Diram1x](https://github.com/Diramix)**: **Special thanks** for the pioneering research on PS4 Bluetooth allowlist patching and DualSense wireless HID communication, which inspired and served as the technical foundation for OneFamily's native Bluetooth DualSense integration.
- **[pedrond654](https://github.com/pedrond654)**: PS2 adapter support for two controllers.
- **[MaCHeaMaRoBi](https://github.com/MaCHeaMaRoBi)**: DualSense speaker audio, the analysis of the pairing problem and of Bluetooth Low Energy on firmware 9.00, and many console tests.
- **[ezecernadas](https://github.com/ezecernadas)**: found where the pairing problem happens in the kernel.
- **[GoldHEN Plugins SDK](https://github.com/GoldHEN/GoldHEN_Plugins_SDK)** (MIT): used by the game audio plugin.
- **[ItsJokerZz](https://github.com/ItsJokerZz)**: cause and first fix of the freeze under nexHEN.
- **[IceBorz](https://github.com/IceBorz)** and **[olvlid007](https://github.com/olvlid007)**: many console tests of the DualSense connection.
- **[z330](https://github.com/z330)** (AnyzBluetooth): results of the DualSense in Extended mode on a console with firmware 10.01.
- **AnyPad-PS4** (Vld439 / elmonomalvad0): basis of the generic HID support.
- **[Lucide](https://lucide.dev)**: icons of the Companion App.
- Everyone who tests the pre-releases and sends logs in the issues.

---

## License

This project is licensed under the **MIT License** - see the [LICENSE](LICENSE) file for details.
