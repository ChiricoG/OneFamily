<p align="center">
  <img src="assets/logo.png" alt="OneFamily Logo" width="220"/>
</p>

<h1 align="center">OneFamily</h1>
<p align="center">
  <b>Use almost any controller on your PlayStation 4, by USB or Bluetooth</b><br>
  <i>"No more console war - we are a family!"</i>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/GoldHEN-≥%202.4b18.10-0070D1?style=for-the-badge&logo=playstation" alt="GoldHEN >= 2.4b18.10"/>
  <img src="https://img.shields.io/badge/Version-v1.4.0--beta8-blueviolet?style=for-the-badge" alt="Version v1.4.0-beta8"/>
  <img src="https://img.shields.io/badge/Polling-250%20Hz%20(4ms)-brightgreen?style=for-the-badge" alt="250 Hz Polling"/>
  <img src="https://img.shields.io/badge/Platform-PlayStation%204-blue?style=for-the-badge" alt="Platform PS4"/>
  <img src="https://img.shields.io/badge/License-MIT-orange?style=for-the-badge" alt="License MIT"/>
</p>

<p align="center">
  <a href="https://paypal.me/chiricogdev"><img src="assets/donate.svg" alt="Donate with PayPal" width="230"/></a>
</p>

<p align="center">
  <a href="#quick-start--installation"><b>Install it</b></a> &nbsp;•&nbsp;
  <a href="#controller-guides"><b>Controller guides</b></a> &nbsp;•&nbsp;
  <a href="#supported-controllers"><b>Is my controller supported?</b></a> &nbsp;•&nbsp;
  <a href="#troubleshooting"><b>Something does not work</b></a>
</p>

---

## Table of Contents

- [Overview](#overview)
- [Quick Start / Installation](#quick-start--installation)
- **[Controller Guides](#controller-guides): how to connect and set up each controller**
- [Supported Controllers](#supported-controllers)
- [The Companion App](#the-companion-app)
- [Troubleshooting](#troubleshooting)
- [Advanced Settings](#advanced-settings)
- [Bug Reports & Requesting New Controllers](#bug-reports--requesting-new-controllers)
- [Building from Source](#building-from-source)
- [Support the Project](#support-the-project)
- [Credits & Acknowledgements](#credits--acknowledgements)
- [License](#license)

---

## Overview

**OneFamily** lets you use the controller you like on a jailbroken PlayStation 4 with **GoldHEN**: Xbox, Nintendo Switch, PS5 DualSense, Google Stadia, DualShock 3, PC gamepads, arcade sticks, and also a mouse and keyboard.

- **It works everywhere:** in games, on the home screen, in the quick menu and at the user login. For the PS4 each controller is a normal DualShock 4.
- **Up to 4 players**, each with a different controller, by USB and by Bluetooth together.
- **Plug and play:** connect, disconnect or swap controllers at any time, also during a game.
- **One app for everything:** the Companion App installs OneFamily, connects and tests the controllers, and changes their buttons. It speaks [seven languages](#languages).

| Your controllers in one place | Change any button |
| :---: | :---: |
| <img src="assets/screenshots/10_controllers.jpg" alt="List of the connected controllers"/> | <img src="assets/screenshots/06_buttons.jpg" alt="Buttons of an Xbox controller"/> |

> [!NOTE]
> **This is v1.4.0-beta8, a test version.** The functions marked **New** are complete, but most of them were checked only with simulated controllers, not on a real PS4. If one does not work, please open an [issue](https://github.com/ChiricoG/OneFamily/issues) with the [report](#reporting-bugs) of the Companion App. The latest stable version is on the [Releases](../../releases/latest) page.

---

## Quick Start / Installation

<a id="system-requirements"></a>

**You need** a PS4 with firmware **5.05 to 14.02** and **GoldHEN 2.4b18.10 or newer** (2.4b18.12 or newer recommended).

1. Download `onefamily_companion.pkg` from the [Releases](../../releases) page and install it with the GoldHEN Package Installer.
2. Open **OneFamily Companion** and press **Cross**. It installs everything for you.
3. On the PS4 check that **Settings > GoldHEN > PayLoader > Enable AutoRun** is on.
4. Turn the PS4 off and on again, then start GoldHEN. The message **"OneFamily Daemon ... Active"** appears.
5. Connect your controller. Choose its [guide](#controller-guides) below.

<p align="center">
  <img src="assets/screenshots/02_daemon_notification.jpg" width="70%" alt="OneFamily message on the PS4 home screen"/>
</p>

**To update:** install the new PKG, **open the app once** so that it replaces the old version, then restart the PS4. Your settings are kept.

> [!IMPORTANT]
> Versions of GoldHEN older than 2.4b18.10 cannot start OneFamily by themselves, and do not assign controllers to a user correctly.

OneFamily was also reported to work with **nexHEN** ([#140](https://github.com/ChiricoG/OneFamily/issues/140)): load `onefamily.bin` there like other payloads.

---

<a id="controller-guides"></a>

## Controller Guides

> [!TIP]
> **Find your controller here, open its guide and follow the steps.** Install OneFamily first: [Quick Start](#quick-start--installation).

| I want to use... | How it connects | Guide |
| :--- | :--- | :--- |
| Xbox, Switch Pro, Stadia, DualShock 3, PC or arcade controller | USB cable or its 2.4 GHz dongle | [**Controllers by USB**](#controllers-by-usb) |
| PS5 DualSense | Bluetooth | [**DualSense**](#dualsense) |
| PS5 DualSense Edge | Bluetooth | [**DualSense Edge**](#dualsense-edge) (New) |
| Xbox Series, Xbox One, Elite 2 | Bluetooth | [**Xbox by Bluetooth**](#xbox-controllers-by-bluetooth) (New) |
| Switch Pro, Joy-Con | Bluetooth | [**Switch by Bluetooth**](#switch-controllers-by-bluetooth) (New) |
| My original DualShock 4, with other buttons or a drifting stick | As always | [**Original DualShock 4**](#original-dualshock-4) (New) |
| Mouse and keyboard | USB | [**Mouse and Keyboard**](#mouse-and-keyboard) (New) |

**And then:** [more players](#playing-with-more-people) • [PS button and touchpad on every controller](#ps-button-and-touchpad-on-every-controller) • [change the buttons](#change-the-buttons) • [extra buttons](#extra-buttons) • [fix a stick](#fix-a-stick)

### Controllers by USB

For Xbox 360, One and Series, Switch Pro, Stadia, DualShock 3, third-party PS4 controllers, arcade sticks and most PC gamepads.

1. Connect the cable, or the 2.4 GHz dongle of the controller, to the PS4.
2. If the controller has a mode switch, choose **PC**, **X** or **XInput**.
3. Press a button. The PS4 asks who uses the controller.

**Good to know**
- The **Guide / Home** button is the PS button: tap for the home screen, hold for the quick menu.
- **New:** the wireless receiver of the Xbox 360 works with up to four controllers. The others join with the first button press.
- **Switch Pro:** the buttons follow their position, so the bottom one is Cross. To follow the letters, open it in **Controllers** and change **Layout**.
- If a button does the wrong thing, [change it](#change-the-buttons). If a stick moves the wrong way, [fix it](#fix-a-stick).

**If it does not work,** open **Controllers** in the Companion App. If your controller is not in the list, tell us its name: [Requesting Support for a New Controller](#requesting-support-for-a-new-controller).

### DualSense

You play by Bluetooth. The cable charges it and can pair it.

**Pair it with the cable (New, firmware 9.00 and later)**

1. Connect the DualSense to the PS4 with a USB cable that also carries data.
2. Press **PS**. The message "DualSense paired with this PS4" appears, and the controller connects by Bluetooth.
3. Press a button on it and choose a user. You can take the cable off.

It works with more than one DualSense, each with its own **PS** button. If nothing happens, take the cable off and connect it again. It is confirmed on firmware 12.50 ([#164](https://github.com/ChiricoG/OneFamily/issues/164)). On the others nobody has tried it yet: if OneFamily does not find the code that it needs, nothing is changed and you can pair it without the cable.

> **A DualSense of another console:** as soon as the cable is connected, OneFamily turns its Bluetooth off, so that **PS** does not turn on that console. It comes back when you press **PS**, which pairs it with the PS4, or when you take the cable off. If you only want to charge it, open **Controllers > Connect by Bluetooth**, choose **DualSense** and press **Square**: **Cable pairs it: Off**.

**Pair it without a cable**

1. With the controller off, hold **Create** and **PS** until the light blinks quickly.
2. On the PS4 open **Settings > Devices > Bluetooth Devices**, choose **Wireless Controller** and confirm.
3. Press a button on it and choose a user. The next time, just press **PS**.

**Log Out of PS4** turns off the DualSense of that user, as with a DualShock 4 (**New**). Press **PS** to turn it on and choose a user again. Below firmware 9.00 it turns off only if OneFamily recognises the code of the PS4. Otherwise it stays on, and **PS** asks for the user.

**Vibration, motion sensors, touchpad, lights and adaptive triggers** need **Extended** mode: Companion App > **Controllers** > **DualSense** > **Bluetooth Mode**. It is made for firmware **9.00 or later**. Below 9.00 it is **New** and confirmed only on 5.05: [read this first](#dualsense-by-bluetooth-below-firmware-900).

<p align="center">
  <img src="assets/screenshots/08_dualsense_tab.jpg" width="75%" alt="DualSense page of the Companion App"/>
</p>

On the same page:
- **Buttons:** [change them](#change-the-buttons).
- **Lights:** color and brightness of the lightbar, and the player lights.
- **Vibration Strength (New):** five levels, from *Off* to *Full*. Press **Square** to feel the one you chose. If games vibrate too much, try *Medium*.
- **Adaptive Triggers:** *Hair Trigger*, *Resistance*, *Vibration* or *Stop at the End*.
- **Sound > Mute Button:** what the button below PS does.
- **Sound > Game Audio (from firmware 9.00):** sounds that a game sends to the controller, for example phone calls in GTA V, play on the DualSense. Turn it on, turn on plugins in the GoldHEN settings too, then restart the game. It is confirmed on 9.00. On the later firmwares it is **New** and nobody has tried it yet: it works only if OneFamily recognises the Bluetooth code of your PS4, and Diagnostics tells you if it does not. If the console stops, Game Audio stays off at the next start.

**Good to know**
- These settings are for every connected DualSense.
- If the aim moves by itself, lay the controller on a table for a few seconds. OneFamily measures the drift and removes it.

**If it does not work:** [no buttons respond](#dualsense-connects-but-no-buttons-respond) • [it stays in Safe Mode](#dualsense-stays-in-safe-mode-even-when-extended-is-saved) • [firmware below 9.00](#dualsense-by-bluetooth-below-firmware-900)

### DualSense Edge

**New.** The PS4 accepts only the normal DualSense, so this model has to be turned on first.

1. In the Companion App open **Controllers > Connect by Bluetooth** and choose **DualSense Edge**. This turns it on.
2. With the controller off, hold **Create** and **PS** until the light blinks quickly.
3. On the PS4 open **Settings > Devices > Bluetooth Devices** and choose it.

The app follows these steps and says when the buttons arrive.

<p align="center">
  <img src="assets/screenshots/16_dualsense_edge.jpg" width="75%" alt="Connect by Bluetooth page with the DualSense Edge selected"/>
</p>

From here it works like a [DualSense](#dualsense), also next to one. It was confirmed on firmware 13.02, with the Fn buttons ([#91](https://github.com/ChiricoG/OneFamily/issues/91)). The two back buttons and the two Fn buttons can do what you want: see [Extra Buttons](#extra-buttons).

**If it does not work,** open **Diagnostics** and look at **DualSense**. If your PS4 does not have what the Edge needs, nothing is changed. If the PS4 stopped twice, it stays off: in **Connect by Bluetooth** turn it off with **Square**, then choose it again.

### Xbox Controllers by Bluetooth

**New.** For Xbox Series X|S, Xbox One and Elite 2. No adapter is needed. On firmware **below 9.00** it works only if OneFamily finds what it needs in the PS4: the app tells you when you choose **Xbox**. Nobody has tried it there yet.

**The first time**
1. Save and close your game. If the controller was never updated, update it once with the **Xbox Accessories** app on a PC.
2. Turn the controller on and hold the small button at the top until the Xbox logo blinks fast.
3. In the Companion App open **Controllers > Connect by Bluetooth**, choose **Xbox** and press **Cross** to search. It lasts up to 30 seconds.
4. When your controller appears, press **Cross** to connect it, then press a button on it.

| Search | Connected |
| :---: | :---: |
| <img src="assets/screenshots/14_connect_bluetooth.jpg" alt="Search for Xbox controllers nearby"/> | <img src="assets/screenshots/15_connected.jpg" alt="The steps of the connection, all done"/> |

**After that,** just press the Xbox button: the PS4 connects it by itself while OneFamily is running.

**Good to know**
- Buttons, sticks, triggers and vibration work, and the Share button [can do what you want](#extra-buttons). The battery level is not shown.
- A DualSense keeps working next to it. For Switch controllers see [Switch and Xbox at the Same Time](#switch-and-xbox-at-the-same-time).
- To use the controller with an Xbox or a PC again, pair it there.
- Phones and other devices nearby are only counted. Their names and addresses are not shown and not saved.

**Older Xbox One S:** with its first software it uses another kind of Bluetooth. In **Controllers > Connect by Bluetooth** choose **Older Xbox One S**, then follow the steps to pair it in the PS4 settings. The same goes for controllers that connect as one (some 8BitDo, GuliKit and GameSir models).

**If it does not work,** the app says what to do. If the PS4 stopped twice, turn it off with **Square** in **Connect by Bluetooth** and choose it again.

### Switch Controllers by Bluetooth

**New.** For the Switch Pro Controller and Joy-Con.

1. In the Companion App open **Controllers > Connect by Bluetooth** and choose **Switch Pro and Joy-Con**. Wait for **The PS4 accepts this controller now**.
2. Hold the sync button until the lights move: on the Switch Pro next to the USB port, on a Joy-Con between **SL** and **SR**.
3. On the PS4 open **Settings > Devices > Bluetooth Devices**, choose the controller and press a button.

**With Joy-Con there is one more step,** as on the Nintendo Switch. Press two buttons to choose how you hold them:

| Press | You get |
| :---: | :--- |
| **L + R** | Left and right Joy-Con together, as one controller. Two pairs can play together, next to two other controllers |
| **SL + SR** | One Joy-Con sideways, for one player. It has no D-pad, right stick, Share, touchpad and R3 |

<p align="center">
  <img src="assets/screenshots/17_joycon.jpg" width="75%" alt="Controllers page: the app asks how you hold the Joy-Con"/>
</p>

To change it, turn the Joy-Con off with its small round button and on again, then press the other two buttons in the first 10 seconds.

**Good to know**
- Motion sensors and vibration work if your PS4 lets them through. Otherwise OneFamily goes back to buttons and sticks.
- A DualSense keeps working next to them. For Xbox controllers see [Switch and Xbox at the Same Time](#switch-and-xbox-at-the-same-time).
- To use the controller with a Nintendo Switch again, pair it there.

**If it does not work:** if a controller stops answering, open it in **Controllers** and turn on **Simple Mode** (buttons and sticks only). If the PS4 stopped twice, turn it off with **Square** in **Connect by Bluetooth** and choose it again. **Diagnostics** says if this PS4 has what is needed.

### Switch and Xbox at the Same Time

**New, on firmware 9.00 or later. It was not tried on a console yet.** A DualSense, Switch and Xbox controllers can be connected by Bluetooth together.

1. Connect the first brand as above.
2. Save and close your game, open **Controllers > Connect by Bluetooth** again and choose a controller of the other brand.
3. The card on the right says what happens:

| The card says | Meaning |
| :---: | :--- |
| **Together with…** | Both brands stay on |
| **It replaces…** | This PS4 accepts one of them at a time. The other works again when you choose it here, without pairing it again |

With only one brand nothing changes. OneFamily adds the second one only if the code of your PS4 is exactly what it expects. If the PS4 stops, turn it on again. After the second time this function stays off, and one brand at a time still works. To try it again, turn one of them off with **Square** in the same page, then choose it again. **Square** is also the way to use only one brand.

### Original DualShock 4

**New.** The PS4 uses its own controller without OneFamily, so there is nothing to connect. But you can change its buttons, deadzones and vibration **in games**. Useful for a broken button or a drifting stick.

1. In the Companion App open **Controllers > DualShock 4**.
2. Turn on **Changes in Games**. Plugins must also be on in the GoldHEN settings.
3. Change what you want, then restart the game.

<p align="center">
  <img src="assets/screenshots/11_dualshock4_tab.jpg" width="75%" alt="DualShock 4 page of the Companion App"/>
</p>

**Examples**
- **A button that is pressed by itself:** open **Buttons** and set it to **None**.
- **A stick that drifts:** raise its **Deadzone**.
- **Too much vibration:** choose **Medium**, **Weak** or **Off**.

**Good to know**
- **All users** is for everybody. Choose a **User** to give them different settings: they follow the PS4 user, not the controller.
- The home screen and the PS4 menus stay as they are. PS and Share cannot be changed.
- You can charge it from the PS4 while you play with another controller: OneFamily leaves it alone.
- Do not use it together with the GoldHEN plugin `gamepad_helper`, which changes the same buttons.

**If a game does not start,** turn the changes off on the same page. When you report it, attach `/data/onefamily/ds4_plugin.log`.

### Mouse and Keyboard

**New.** A USB mouse and a USB keyboard together are **one** controller. One wireless receiver for both is fine too.

1. In the Companion App open **Controllers > Mouse and keyboard** and turn on **Use as a Controller**.
2. Press a key or click. Only now they join as a player, and the PS4 asks who uses the controller.
3. Set **Mouse Speed**, and press **R3** on the same page to try the aim.

<p align="center">
  <img src="assets/screenshots/13_mouse_keyboard.jpg" width="75%" alt="Mouse and keyboard page"/>
</p>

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
- **Slow movements do nothing in a game?** Raise **Deadzone of the Game**.
- **Typing on the PS4 stops** while this is on. To type again, turn it off, then unplug the keyboard and plug it in again. F12 only pauses.
- **Games with their own mouse and keyboard support**, such as Final Fantasy XIV, work better with this off.
- **The aim is still a stick for the game,** so a very quick movement turns less than on a PC. Aim assist stays on.
- **Online games** can forbid it. Use it at your own risk.

<a id="several-usb-controllers-at-the-same-time"></a>

### Playing with More People

Just connect the next controller and choose another user or a guest. **At most 4 players**, by USB and Bluetooth in any mix.

- **Which controller is which?** In the Companion App open **Controllers**, choose one and press **Square**: it vibrates.
- **Two-player arcade boards and sticks:** player 2 joins with the first button press. **New:** also when each player has an own USB interface, like the X-Arcade Tankstick. Its trackball stays with the PS4.
- **PS2 adapter for two controllers:** hold **Cross for half a second** on each controller to join. More in the details below.

<a id="ps2-adapter-for-two-controllers"></a>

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

<a id="ps2-classics-games-start--select-on-ps3-xbox-switch-or-hid-controllers"></a>

### PS Button and Touchpad on Every Controller

No PS button or touchpad on your controller? Hold **Share** (Back, View, Minus or Select) and press:

| Share + | Result | In PS2 Classics games |
| :--- | :--- | :--- |
| D-pad Down | PS button | |
| D-pad Right or R1 | Touchpad click on the right | **START** |
| D-pad Left or L1 | Touchpad click on the left | **SELECT** |
| D-pad Up, or Options / Start | Touchpad click in the middle | |
| Right stick | Touchpad swipe | |

Share alone still works. To use L3 instead, or to turn this off, open your controller in **Controllers** and change **Touchpad Shortcut**. It is for every controller.

### Change the Buttons

For every controller, except the DualShock 4 that has [its own page](#original-dualshock-4).

1. In the Companion App open **Controllers**, choose the controller, then **Buttons**.
2. Choose an action, press **Cross**, then press the button you want for it.
3. Press **Circle** to save, then confirm within 10 seconds. Without an answer the old buttons come back.

The change is for every controller of the same model.

### Extra Buttons

**New.** Some controllers have buttons that a DualShock 4 does not have. They do nothing until you choose.

| Controller | Extra buttons |
| :--- | :--- |
| Xbox Series X\|S, and licensed controllers with a Share button | Share |
| DualSense, Extended mode | Mute |
| DualSense Edge, Extended mode | Mute, the two back buttons, the two Fn buttons |

1. In the Companion App open **Controllers**, choose the controller, then **Buttons**.
2. Go down to **Extra buttons**, choose what each one does with **left** and **right**, then press **Circle** to save.

The other buttons stay as they are: with Cross on the Share button, the Cross button still works too.

### Fix a Stick

- **It moves by itself (drift):** open **Input Tester** and press **Triangle**. The drift check lasts 3 seconds and suggests the right deadzone. You can also change it in **Settings > Stick Deadzone**.
- **It moves the wrong way, on a generic gamepad (New):** open **Controllers**, choose the controller, press **Cross** and go down to **Sticks**. Choose the stick, press **Cross**, push it up and then to the right. Try it, then keep it within 15 seconds, or the old setting comes back.

<p align="center">
  <img src="assets/screenshots/05_tester_calibration.jpg" width="75%" alt="Input Tester with vibration test and stick drift check"/>
</p>

---

## Supported Controllers

| Controller | Connection | Vibration | Motion | Notes |
| :--- | :---: | :---: | :---: | :--- |
| **Xbox Series X\|S, Xbox One, Elite** | USB | Yes | — | Official and licensed (PowerA, PDP, Razer, Hori, Nacon, GameSir and others) |
| **Xbox Series X\|S, Xbox One, Elite 2** | Bluetooth | Yes | — | **New.** [Guide](#xbox-controllers-by-bluetooth) |
| **Xbox One S with its first software** | Bluetooth | Yes | — | **New.** Also controllers that connect as one. [Guide](#xbox-controllers-by-bluetooth) |
| **Xbox 360** | USB | Yes | — | Wired, and the wireless receiver (up to four controllers, **New**) |
| **DualSense** | Bluetooth | Extended mode | Extended mode | Firmware 9.00 and later. Below 9.00: **New**, confirmed on 5.05. [Guide](#dualsense) |
| **DualSense Edge** | Bluetooth | Extended mode | Extended mode | **New**, confirmed on 13.02. [Guide](#dualsense-edge) |
| **DualShock 3** | USB | Yes | — | |
| **Third-party PS4 controllers** | USB | Yes | Yes | Hori, Nacon, Razer, Brook, Qanba and others |
| **Switch Pro Controller** | USB | Yes | Yes | Third-party ones too, some without vibration or motion. Capture clicks the touchpad |
| **Switch Pro Controller, Joy-Con** | Bluetooth | If the PS4 allows it | If the PS4 allows it | **New.** [Guide](#switch-controllers-by-bluetooth) |
| **PC controllers in XInput mode** | USB or 2.4 GHz dongle | Yes | — | 8BitDo, GameSir, EasySMX, Flydigi, Machenike and others |
| **Generic HID / DirectInput** | USB or 2.4 GHz dongle | Depends on the model | — | Logitech, 8BitDo, ShanWan, Betop, MSI GC300 and most PC gamepads |
| **Google Stadia** | USB | Yes | — | |
| **Arcade boards and sticks for two players** | USB | — | — | Player 2 joins with the first button press |
| **PS2 adapter for two controllers** | USB | Yes | — | `0810:0001`. [Guide](#playing-with-more-people) |
| **Mouse and keyboard** | USB | — | — | **New.** [Guide](#mouse-and-keyboard) |

**Not supported today**
- Playing with a DualSense or DualSense Edge by USB: the cable charges them, and it can [pair the DualSense](#dualsense).
- Other controllers by Bluetooth: use a cable.
- Mice and keyboards by Bluetooth.
- Joy-Con 2 and the Switch 2 Pro Controller.
- Paddles of the Xbox Elite controllers.

<a id="dualsense-and-firmware"></a>

### Bluetooth and Firmware

By USB everything works the same on every supported firmware. Bluetooth depends on it:

| PS4 firmware | DualSense | Xbox controllers | Switch Pro, Joy-Con |
| :--- | :--- | :--- | :--- |
| 9.00, 10.01, 11.00, 12.50, 13.02, 13.04, 13.50, 13.52 | All functions (Extended mode) | Yes (New) | Buttons and sticks, then motion and vibration if the PS4 allows it (New) |
| Other versions from 9.00 to 14.02 | All functions (New). If they do not work on your PS4, [Safe Mode](#dualsense-stays-in-safe-mode-even-when-extended-is-saved): buttons, sticks, triggers and touchpad click | The same | The same |
| 5.05 to 8.52 | Only if OneFamily finds what it needs: Extended mode or Safe Mode (New). Both are confirmed on 5.05. [Read this first](#dualsense-by-bluetooth-below-firmware-900) | Only if OneFamily finds what they need (New). Nobody has tried it yet | Only where the DualSense works too. Motion and vibration only where it has Extended mode (New) |

OneFamily changes the Bluetooth of the PS4 only if it finds everything it needs in the system, otherwise nothing is changed. The **Diagnostics** page of the Companion App tells what works on your PS4.

---

<a id="screenshots"></a>
<a id="key-features"></a>

## The Companion App

Press **L1** and **R1** to change page.

| Controllers | Diagnostics |
| :---: | :---: |
| <img src="assets/screenshots/19_no_controller.jpg" alt="Controllers page without a controller: how to connect one"/> | <img src="assets/screenshots/12_diagnostics.jpg" alt="Diagnostics page"/> |
| **Setup** | **Info and updates** |
| <img src="assets/screenshots/03_setup_guide.jpg" alt="Setup page"/> | <img src="assets/screenshots/07_info_tab.jpg" alt="Info page"/> |

- **Controllers:** the first page. It shows who is connected, with player and battery, and how to connect another one. **Cross** opens a controller: its buttons, its settings and **Try It**. **Square** makes it vibrate, to find it. Here are also the mouse and keyboard and the DualShock 4.
- **Input Tester:** sticks, triggers, all buttons, vibration and drift. Press **R3** for Test Mode, where no button controls the app. Hold **R3** for 1 second to leave.
- **Settings:** what is the same for all controllers: deadzone, trigger sensitivity, bumpers and triggers, vibration, notifications and the [language](#languages) of the app. Changes apply at once.
- **Diagnostics (New):** what works, what does not and what to do. It also creates one [report file](#reporting-bugs) for a bug report.
- **Info:** finds new stable versions and downloads them to `/data/pkg/`. Install them with the GoldHEN Package Installer. Test versions are only on the [Releases](../../releases) page.

### Languages

**New.** The app follows the language of the PS4. You can choose another one in **Settings > Language**, the last row.

| Language | Translation file |
| :--- | :--- |
| English | the texts of the app |
| Italian | [`it.po`](app/assets/lang/it.po) |
| Spanish | [`es.po`](app/assets/lang/es.po) |
| Portuguese (Brazil) | [`pt.po`](app/assets/lang/pt.po) |
| French | [`fr.po`](app/assets/lang/fr.po) |
| German | [`de.po`](app/assets/lang/de.po) |
| Chinese (Traditional) | [`zh_Hant.po`](app/assets/lang/zh_Hant.po) |

<img src="assets/screenshots/18_italian.jpg" alt="Settings page in Italian" width="640"/>

A text without a translation appears in English. The pop-up messages of OneFamily in games, the report and the logs are always in English.

**Did you find a mistake?** The translations still need a check by people who speak these languages. Open the file on GitHub, press the pencil and correct the line `msgstr` below the English text, or write the correction in an [issue](https://github.com/ChiricoG/OneFamily/issues). You do not need to know the code. For a new language, please open an issue first.

---

## Troubleshooting

**Start here:** open **Diagnostics** in the Companion App. It shows what is wrong and what to do.

### OneFamily does not start

Open the Companion App: if OneFamily is not running, it shows what is missing. The usual causes are a GoldHEN version older than 2.4b18.10, or AutoRun turned off.

<p align="center">
  <img src="assets/screenshots/09_not_running.jpg" width="70%" alt="Page shown when OneFamily is not running"/>
</p>

### The PS4 stopped after I turned on a Bluetooth controller

Turn it on again. OneFamily notices it: the Xbox and Switch controllers and the DualSense Edge are tried once more, and stay off after the second time. Pairing a DualSense by cable stays off for one start, then is tried again. To try again after that, open **Controllers > Connect by Bluetooth**, choose the controller, turn it off with **Square** and choose it again. For a DualSense, **Square** turns the cable pairing off and on. Please also open an issue with the [report](#reporting-bugs).

### DualSense connects, but no buttons respond

Sometimes the controller connects and then sends nothing ([#120](https://github.com/ChiricoG/OneFamily/issues/120), [#125](https://github.com/ChiricoG/OneFamily/issues/125)).

OneFamily has a fix for each of the two causes. Both are on by default from firmware 9.00 on, if OneFamily recognises the Bluetooth code of your PS4. If not, nothing is changed.

**Right after pairing:** confirmed on firmware 9.00, 12.50 and 14.02. Where this fix is not on, hold **PS** for 10 seconds until the light turns off, then press **PS** once. A PS4 notification reminds you.

**When it reconnects:** this happens mostly with the newer model, CFI-ZCT2W (the number is on the back of the controller). OneFamily changes the moment in which the PS4 takes control of the connection. Confirmed on 14.02 ([#152](https://github.com/ChiricoG/OneFamily/issues/152)) and on 12.50 ([#120](https://github.com/ChiricoG/OneFamily/issues/120)), where it reconnected 20 times out of 20 in a test, before 10 out of 24. Buttons can pause for about half a second right after it connects.

- **On the other firmwares** nobody has tried them yet. They change the Bluetooth code of the kernel in memory: if the PS4 stops, turn it on again. OneFamily starts once without the fix. After a second time in a row it stays off with that version. Please open an issue with the [report](#reporting-bugs).
- **To turn them off:** `dualsense_pairing_fix = 0` and `dualsense_reconnect_fix = 0` in `/data/onefamily/onefamily.ini`.
- **Below 9.00** they are not available. OneFamily only compares the code and writes the result in the log.
- **If it still happens:** hold **PS** for about 10 seconds until the lightbar turns off, do not touch the controller for 6 minutes, then press **PS** once. In a test on firmware 14.02 this worked at the first attempt ([#152](https://github.com/ChiricoG/OneFamily/issues/152)), while quick retries failed for about five minutes. USB controllers are not affected.

### DualSense stays in Safe Mode even when Extended is saved

Extended mode is needed for vibration, motion sensors, touchpad, lights and adaptive triggers. Since v1.4.0 it works without any change to the PS4 kernel: OneFamily asks the PS4 to send one larger message to the controller, and starts the mode only if the PS4 accepts it. In Safe Mode the buttons, sticks, triggers and touchpad click still work.

The **Diagnostics** page of the Companion App tells why a DualSense is in Safe Mode:
- **Firmware below 9.00**: OneFamily did not find what Extended mode needs, or the PS4 stopped after the last try. [More about these firmwares](#dualsense-by-bluetooth-below-firmware-900).
- **The PS4 did not accept Extended mode**: turn the controller off and on again.
- **No buttons arrived with Extended mode**: on a firmware where it was not confirmed yet, OneFamily goes back to Safe Mode after two connections without buttons. To try again, open the DualSense in **Controllers** and set **Bluetooth Mode** to **Safe**, then to **Extended**.

If it stays in Safe Mode on firmware 9.00 or later, please open an issue with the report of the Diagnostics page.

### DualSense by Bluetooth below firmware 9.00

**New.** Older firmwares are different inside. OneFamily looks for what it needs when it starts, and there are two results:

- **Found:** pair the DualSense in the PS4 Bluetooth settings. Buttons, sticks and triggers should work. If OneFamily also recognises the code that allows larger messages, it tries Extended mode, with vibration and motion sensors. Otherwise the controller stays in Safe Mode.
- **Not found:** nothing is changed, and the DualSense cannot be used. Other controllers work by USB. The Diagnostics page of the Companion App says it.

**On 5.05** four DualSense worked at the same time on a PS4 Pro, in Extended mode ([#161](https://github.com/ChiricoG/OneFamily/issues/161)). This needs v1.4.0-beta7 or newer.

**No buttons right after pairing?** Hold **PS** for 10 seconds until the light turns off, then press **PS** once. On 5.05 this is needed only the first time.

The PS4 may stop, as it did with an early version on 5.05, so **do not start OneFamily while a game is open**. If it stops, turn it on again: OneFamily starts without Bluetooth, and tries once more at the next restart. After a second time it stays off. If it stops within 30 seconds after the DualSense connects, OneFamily uses Safe Mode from the next start. To try Extended mode again, choose **Safe Mode** and then **Extended** in its settings. To turn the search off yourself, add `dualsense_search = 0` to `/data/onefamily/onefamily.ini`.

**Other Bluetooth controllers:** below 9.00 vibration and motion of Switch and Xbox controllers, and turning the DualSense off when its user logs out, are **New** and nobody has tried them yet. OneFamily uses them only where it can also try Extended mode. If the PS4 stops right after the first time, OneFamily starts once without them. After a second time in a row they stay off with that version: buttons and sticks keep working.

If the DualSense is found but does not work, open an [issue](https://github.com/ChiricoG/OneFamily/issues) with the [report](#reporting-bugs).

### How to temporarily disable or uninstall OneFamily

To prevent the OneFamily background daemon from loading on boot:
1. Open `/data/GoldHEN/payloads.ini` via FTP or a PS4 file manager and remove (or change `= 1` to `= 0` on) the line `/data/payloads/onefamily.bin = 1`.
2. Optionally delete `/data/payloads/onefamily.bin` and uninstall the **OneFamily Companion** app from the PS4 home screen, then reboot the console.
3. If you used **Game Audio** or **Changes in Games**, turn them off in the app first, or remove the lines with `onefamily_` from `/data/GoldHEN/plugins.ini`.

---

## Advanced Settings

<details>
<summary><b>Files and settings that are not in the app</b></summary>

The app writes its settings to `/data/onefamily/onefamily.ini`. These are only in the file:

| Setting | Values |
| :

With two or more USB controllers connected they are read in turn, so the latency can be a few milliseconds higher. `multi_usb = 0` goes back to one.

Other files in `/data/onefamily/`: `kbm.ini` (mouse and keyboard) and `dualshock4.ini` (original DualShock 4).

</details>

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
- **[ezecernadas](https://github.com/ezecernadas)**: found where the pairing problem happens in the kernel, and wrote the pairing of a DualSense by cable.
- **[GoldHEN Plugins SDK](https://github.com/GoldHEN/GoldHEN_Plugins_SDK)** (MIT): used by the game audio plugin.
- **[ItsJokerZz](https://github.com/ItsJokerZz)**: cause and first fix of the freeze under nexHEN, and of the DualShock 4 that stopped next to a DualSense.
- **[IceBorz](https://github.com/IceBorz)** and **[olvlid007](https://github.com/olvlid007)**: many console tests of the DualSense connection.
- **[ilkekaratas](https://github.com/ilkekaratas)**: analysis of the DualSense search on firmware 5.05, and its tests with four controllers.
- **[z330](https://github.com/z330)** (AnyzBluetooth): results of the DualSense in Extended mode on a console with firmware 10.01.
- **AnyPad-PS4** (Vld439 / elmonomalvad0): basis of the generic HID support.
- **[Lucide](https://lucide.dev)**: icons of the Companion App.
- **[Montserrat](https://github.com/JulietaUla/Montserrat)** and **[Noto Sans TC](https://fonts.google.com/noto/specimen/Noto+Sans+TC)** (SIL Open Font License): fonts of the Companion App.
- Everyone who tests the pre-releases and sends logs in the issues.

---

## License

This project is licensed under the **MIT License** - see the [LICENSE](LICENSE) file for details.
