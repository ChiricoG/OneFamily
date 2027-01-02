# Changelog - OneFamily

All notable changes to the OneFamily project are documented in this file.

## [Unreleased]

### Added
- **Choose the Controller, Not the Brand**: **Controllers > Connect by Bluetooth** now asks which controller you want to connect: DualSense, DualSense Edge, Xbox, Switch Pro and Joy-Con, or an older Xbox One S. OneFamily turns on what the PS4 needs, shows the steps to pair it and says when the buttons arrive.
  - If the new brand takes the place of another one, the page says it before.
  - **Square** turns off a brand that you no longer use, or the cable pairing of the DualSense. If controllers of that brand are connected, it asks for a second press.
  - **More Bluetooth Controllers**, **DualSense Edge** and **Pair DualSense by Cable** are no longer in Settings: everything is in this page.
- **Switch and Xbox by Bluetooth at the Same Time**: On FW 9.00 and later the PS4 can accept both brands next to the DualSense. Until now there was room for one. OneFamily rewrites the brand check of the PS4 in the same space, without adding code.
  - It is used only when you add a second brand. With one brand everything stays as before.
  - If the code of the PS4 is not exactly what OneFamily expects, nothing is changed and one brand at a time is used. If the PS4 stops twice, this function stays off.
  - The new check was executed on a PC with all the possible brands, from the code of FW 9.00. It was not tried on a console yet.
- **More Bluetooth Functions Below FW 9.00**: Until now they were turned off there, because nobody had seen these kernels. The reports from 5.05 ([#161](https://github.com/ChiricoG/OneFamily/issues/161), [#164](https://github.com/ChiricoG/OneFamily/issues/164)) show that the Bluetooth code has the same parts as on 9.00.
  - **Xbox Series, Xbox One and Elite 2**: They can be searched and connected from the Companion App. This needs the six places that accept a model, the commands of the Bluetooth driver, the list of the devices that were found and the data of the driver. If one is missing, nothing is changed and the app says to use a cable. On 5.05 all of them are there.
  - **Switch Pro and Joy-Con**: Vibration and motion sensors. Before, only buttons and sticks.
  - **Older Xbox One S**: Vibration.
  - **Log Out of PS4**: The DualSense of that user turns off, as from 9.00 on.
  - **Protection**: They are used only where OneFamily recognises the code. If the PS4 stops right after one of them is used for the first time, the next start is without it. After a second time in a row it stays off with that version.
  - Switch and Xbox at the same time still needs FW 9.00 or later. Checked with simulated controllers and the numbers of the reports from 5.05, not on a console yet.

### Changed
- **Companion App, New Order of the Pages**: The app opens on **Controllers**. Each controller has its own page with everything that is about it, and Settings keeps only what is the same for all.
  - Without a controller the first page shows the two ways to connect one: by Bluetooth or with a cable.
  - **Cross** opens a controller: buttons, layout, Back or Minus button, touchpad shortcut, and for the DualSense also lights, vibration, adaptive triggers and sound. The selected row is explained on the right.
  - **Try It** opens the Input Tester on that controller, and **Circle** comes back.
  - After a connection the new controller is the selected one in the list.
  - Settings went from 12 rows to 6. The DualSense page went from 12 rows to 8, with pages for lights, triggers and sound. **Triangle** is no longer needed.
  - Texts are larger and shorter on every page.
- **Message After Pairing on Every Firmware**: When a DualSense sends nothing right after it is paired and the pairing fix is not on, a PS4 notification says to hold PS for 10 seconds, then press it again. Until now it appeared only below FW 9.00. From 9.00 on it is for the PS4 where OneFamily does not recognise the code, or where the fix was turned off.
- **Second Chance After a Stop**: Xbox, Switch and DualSense Edge by Bluetooth stay off only after the PS4 stopped twice in a row. Until now once was enough, also when the PS4 was simply turned off within 30 seconds.

### Fixed
Found in a review of the Bluetooth code. Checked with simulated controllers, not on a console.
- **Joy-Con and Number of Players**: OneFamily kept four Bluetooth controllers, and each Joy-Con is one. With two pairs of Joy-Con a third player could not join. Now there is room for eight: two pairs and two other controllers can play together.
- **New Controller Refused for 10 Minutes**: The place of a Bluetooth controller that turns off is kept for 10 minutes. With all four places taken, a new controller had to wait. Now it gets the place of the one that has been off the longest, by USB too.
- **Light Bar Color of the Game**: Saving a setting no longer turns it blue.
- **Touchpad Swipe with Share or L3 and the Right Stick**: The finger moves also with Xbox and Switch controllers that send nothing while the stick is held at its end.
- **Button Held for More Than 30 Seconds**: On the same controllers it was released. Now it takes 5 minutes without any other movement.
- **Vibration That Could Continue on Switch Controllers**: The command that stops it is repeated until it is sent.
- **Brand Turned Off with Its Controller Connected**: The controller no longer takes a place or fills the log.
- **Game Audio**: If the PS4 refuses to put back the limit that the sound needs, OneFamily tries again until it works.

## [v1.4.0-beta8] - Pre-release (2027-01-02)

> The DualSense turns off when its user logs out, and a DualShock 4 keeps working next to it.
>
> This is a beta. Turning off was checked with simulated users and controllers only. The correction for the DualShock 4 was tested on a console with firmware 11.00 by its author, in their own build.

### Added
- **Log Out of PS4 with a DualSense ([#166](https://github.com/ChiricoG/OneFamily/issues/166))**: When a user logs out, the DualSense of that user turns off and its virtual controller is released, as with a DualShock 4. Before, it stayed on and its place stayed taken. Requested by @ezecernadas.
  - With more users, only the controller of the one who left turns off. In Auto mode the PS4 does not tell who uses a controller, so OneFamily finds it out by itself. If it cannot, that controller stays on until everybody has logged out.
  - Below FW 9.00 turning it off was never tried, so only the virtual controller is released: press PS to use the DualSense again.
  - USB controllers and the other Bluetooth brands do not change. Checked with simulated controllers, not on a console yet.

### Fixed
- **DualShock 4 That Stops When a DualSense Joins or Leaves ([#157](https://github.com/ChiricoG/OneFamily/issues/157))**: The correction of v1.3.2 and v1.4.0-beta2 did not work on every PS4. In Auto and Secondary mode OneFamily no longer uses `scePadSetConnection`, which can silence the other controllers, and no mode uses it to disconnect. The PS4 already asks who uses the controller without it. Cause and solution by @ItsJokerZz, tested on FW 11.00. The same call was behind [#152](https://github.com/ChiricoG/OneFamily/issues/152) (found by @pedrond654) and a report in [#76](https://github.com/ChiricoG/OneFamily/issues/76).
  - Not tested yet: a PS4 where the new controller is the only one.

### Confirmed
- **Extended Mode on FW 5.05 ([#161](https://github.com/ChiricoG/OneFamily/issues/161))**: @ilkekaratas used four DualSense at the same time for 40 minutes, with vibration, adaptive triggers and battery level.
- **DualSense Edge by Bluetooth ([#91](https://github.com/ChiricoG/OneFamily/issues/91))**: @kiuiVibes confirmed it on FW 13.02, with the Fn buttons.
- **X-Arcade Tankstick ([#163](https://github.com/ChiricoG/OneFamily/issues/163))**: @kokosgate999-ship-it confirmed both players in XInput and in DirectInput mode.

## [v1.4.0-beta7] - Pre-release (2027-01-01)

> Pair a DualSense with its cable, and Extended mode on firmware 5.05.
>
> This is a beta. Pairing by cable was tested on a console with firmware 12.50 in its first form. Everything else new was checked with simulated controllers only.

### Fixed
- **Extended Mode on FW 5.05 ([#161](https://github.com/ChiricoG/OneFamily/issues/161))**: The kernel of 5.05 allows the reports of Extended mode too, but chooses their size in a register, so OneFamily did not recognise the code and used Safe Mode. Found by @ilkekaratas. Nobody has tried Extended mode there yet, and the crash guard is the same as before.

### Added
- **Message After Pairing Below FW 9.00**: A DualSense can send nothing right after it is paired. There the pairing fix is not available, but the next connection works: a message now says to hold PS for 10 seconds, then press it again. Diagnostics says the same.
- **Pair a DualSense by Cable ([#164](https://github.com/ChiricoG/OneFamily/issues/164))**: Connect the DualSense to the PS4 with a cable and press PS: it is paired with this PS4 and connects by Bluetooth. Found, written and tested on FW 12.50 by @ezecernadas.
  - The PS4 blocks the cable of a DualSense in its USB code. OneFamily leaves this one controller out, then uses the function of the PS4 that pairs a DualShock 4 by cable. Everything is restored when it is turned off.
  - Known places for FW 9.00 and 12.50. On the other firmwares from 9.00 on, OneFamily searches for the same code: if something is different, or is there twice, nothing is changed. Checked on the kernel of FW 9.00 and with simulated controllers, not on a console yet, except for 12.50.
  - More than one DualSense on the cable, each with its own PS button. One that is in use by Bluetooth is left alone, and other controllers are not slowed down.
  - A DualSense of another console has its Bluetooth off from the moment it is connected until PS is pressed or the cable is taken off, so PS does not turn on that console.
  - **Settings > Pair DualSense by Cable** turns it off (`dualsense_usb_pair = 0`). Diagnostics tells if it works on this PS4.
  - If the PS4 stops, the next start goes without it. After a second time it stays off for that version.
  - The key of the connection is never written to the log or to a file.

## [v1.4.0-beta6] - Pre-release (2027-01-01)

> Two-player arcade sticks such as the X-Arcade Tankstick, and up to four controllers on the Xbox 360 wireless receiver.
>
> This is a beta. Everything new was checked with simulated controllers, not on a console yet.

### Fixed
- **Switch Controllers by Bluetooth on FW 5.05**: The code that lets the PS4 accept a Switch Pro Controller or Joy-Con is there, but one comparison is written in another way, so OneFamily did not recognise it. Found in the report of @ilkekaratas ([#161](https://github.com/ChiricoG/OneFamily/issues/161)) and checked with the code in it. Nobody has tried it on a console yet, and it needs a firmware where the DualSense works by Bluetooth.
- **Generic USB Controllers**: Three cases where a profile file edited by hand did something else than what the Companion App shows:
  - A trigger turned off with `none` could come back on a controller without a right stick.
  - `none` after the name of an axis that the controller does not have was ignored for the right stick.
  - The D-pad (`hat`) was accepted as a trigger. Now the line is ignored.
- **Settings File**: A number with too many digits is now limited like the other values that are too large.

### Added
- **Two Players in One USB Device ([#163](https://github.com/ChiricoG/OneFamily/issues/163))**: Arcade sticks where each player has an own USB interface, like the X-Arcade Tankstick, and the Xbox 360 wireless receiver with up to four controllers. Until now only the first player worked. Requested by @kokosgate999-ship-it, whose log shows the interfaces.
  - Works in XInput and in DirectInput mode. The other players join with the first button press, so nothing changes when you play alone.
  - Every player has own buttons, vibration and light. The button profile is the same for both players.
  - The trackball of the stick stays with the PS4. A wireless controller that is turned off leaves after 10 seconds.
  - Checked with simulated devices, not on a console yet. `multi_usb = 0` turns it off.
- **Low Energy Check Below FW 9.00**: The log tells if the PS4 has what Xbox controllers need by Bluetooth: the commands, the list of the devices that were found, and a chip with Low Energy. It only reads, and changes nothing. These controllers still need a cable there. Addresses are never written.

## [v1.4.0-beta5] - Pre-release (2027-01-01)

> The DualSense works by Bluetooth again on the firmwares where the v1.4.0 betas refused it, for example 12.00 and 13.04, and it can now be found on 5.05.
>
> This is a beta. The correction was checked with the code of a real kernel (FW 9.00) and the numbers of a report from 5.05. It still needs a test on a console.

### Fixed
- **DualSense Refused on Many Firmwares ([#160](https://github.com/ChiricoG/OneFamily/issues/160), [#161](https://github.com/ChiricoG/OneFamily/issues/161))**: From v1.4.0-beta1 to beta4 the DualSense could not be used by Bluetooth on every firmware without known addresses: all except 9.00, 11.00, 12.50, 13.02, 13.50, 13.52, 14.00 and 14.02. The stable versions did not have this problem.
  - **Cause**: OneFamily gave up when the kernel compares a controller with the DualShock 4 more than 64 times. Real kernels do it about 160 times. That list was only for the log, so it no longer counts.
  - **Why the tests missed it**: The example kernel had only a few of these comparisons. Now it has as many as the real ones, and the old code fails there.
  - Reports by @chianbe20droid (13.04) and @ilkekaratas (5.05).
- **DualSense on Firmware 5.05 ([#161](https://github.com/ChiricoG/OneFamily/issues/161))**: The five places that accept the DualSense are there, at slightly different distances. OneFamily now also follows the jump from the vendor to the product in the code, and accepts only five places in a row near the usual distances. In the kernel of 9.00 this finds exactly the known places. Analysis and solution by @ilkekaratas.
- **Search After a Crash**: When the search only reads the kernel and changes nothing, its crash guard is now removed from the disk at once. A console turned off right after the start could look like a crash.

### Confirmed
- **DualSense Reconnection on FW 12.50 ([#120](https://github.com/ChiricoG/OneFamily/issues/120))**: @ezecernadas confirmed it with v1.3.2, with a CFI-ZCT2W and an original DualShock 4 at the same time.

## [v1.4.0-beta4] - Pre-release (2026-12-31)

> The Companion App speaks seven languages, Game Audio is no longer limited to FW 9.00, the two DualSense fixes are on by default from FW 9.00 on, and Extended mode can also be tried below 9.00.
>
> This is a beta: these changes were checked with simulated controllers and with the kernel of FW 9.00. They still need a test on a real console.

### Added
- **Support the Project**: The Info page shows a QR code of the donation page, the same one as in the README. Donations are optional and unlock nothing. It is hidden while OneFamily is not running.
- **Game Audio After Firmware 9.00 ([#133](https://github.com/ChiricoG/OneFamily/issues/133), [#154](https://github.com/ChiricoG/OneFamily/issues/154))**: The sounds that a game sends to the controller can now play on a DualSense also on firmwares after 9.00. Nobody has tried it on a console yet.
  - **How it works**: OneFamily looks for the functions of the kernel that change the speed of the Bluetooth link, and uses them only if every part is recognised. The kernel code is not changed. In the kernel of 9.00 the search finds exactly the places already in use.
  - **If it is not recognised**: Game Audio stays off, and Diagnostics and the log say so.
  - **After a crash**: Game Audio is off at the next start. After a second time in a row it stays off with that version.
  - **Off by default**, as before: Companion App > Controllers > DualSense settings > Game Audio.
- **Extended Mode Below Firmware 9.00**: Vibration, motion sensors, touchpad, lights and adaptive triggers of a DualSense can now be tried also from 5.05 to 8.52. Nobody has tried it on a console yet.
  - **Only if the PS4 allows it**: OneFamily must first find the five places that accept the DualSense, as before. Then it looks beside the first one for the code that allows messages of 78 bytes, as on 9.00. If it is not there, the controller stays in Safe Mode and the log says so. Nothing more is changed in the kernel.
  - **If it does not work**: Safe Mode when the PS4 refuses the message, or after two connections without buttons, as on the other firmwares.
  - **After a crash**: If the PS4 stops in the first 30 seconds, the DualSense uses Safe Mode from the next start. Safe Mode and then Extended in its settings tries again.
- **Companion App in Seven Languages**: Italian, Spanish, Portuguese (Brazil), French, German and Traditional Chinese, in addition to English.
  - **Automatic**: The app follows the language of the PS4. **Settings > Language** changes it at once, and it is saved as `language` in `onefamily.ini`.
  - **Still in English**: The pop-up messages of OneFamily in games, the report and the logs.
  - **Translations are text files**: Everybody can correct them on GitHub, in `app/assets/lang`. The first translations still need a check by people who speak the languages.

### Changed
- **DualSense Fixes on More Firmwares ([#120](https://github.com/ChiricoG/OneFamily/issues/120), [#152](https://github.com/ChiricoG/OneFamily/issues/152))**: The two fixes for a DualSense that sends nothing, after pairing and when it reconnects, are now on by default on every firmware from 9.00 on. Before, this was only on 9.00 and 12.50, and on 14.02 for pairing. The files `pairing.test` and `reconnect.test` are no longer needed.
  - **Only if the code is recognised**: Every place in the kernel is compared with the expected code first. If one is different, nothing is changed and the log says so.
  - **Where it is confirmed**: Pairing on 9.00, 12.50 and 14.02. Reconnection on 14.02 by @IceBorz, also after a restart, and on 12.50 by @ezecernadas with the same solution. On the other firmwares nobody has tried it yet.
  - **After a crash**: The next start is without the fix, as before. If the console stops a second time in a row, the fix now stays off with that version of OneFamily, and Diagnostics shows it for the pairing fix.
  - **Turn it off**: `dualsense_pairing_fix = 0` and `dualsense_reconnect_fix = 0` in `onefamily.ini`.
- **MSI GC300**: It works by cable, confirmed on FW 11.50 with v1.3.0 ([#151](https://github.com/ChiricoG/OneFamily/issues/151)).
- **Firmware Below 9.00**: OneFamily compares the Bluetooth code of the kernel with the one of the two fixes and writes the result in the log ("Fixes check"). It only reads, and changes nothing.

### Fixed
- **Report**: The section "Crash guards" now lists every function that OneFamily turned off after a crash. Some were missing.
- **Setup Page**: The last step no longer touches the border of its box when there are many steps.
- **Pairing Fix After Loading OneFamily Again**: On firmwares other than 9.00, 12.50 and 14.02, a fix left on by a payload that did not close cleanly is now recognised.

## [v1.3.2] - Official Release (2026-12-31)

> The DualSense reconnects without being paired again, and an original DualShock 4 is no longer disturbed. Only fixes: the new functions of the v1.4.0 betas are not included.
>
> Checked with simulated controllers. The reconnection was confirmed on a console with the same code in v1.4.0-beta2. The two DualShock 4 fixes are not confirmed on a console yet.

### Fixed
- **DualSense That Does Not Reconnect ([#120](https://github.com/ChiricoG/OneFamily/issues/120), [#152](https://github.com/ChiricoG/OneFamily/issues/152))**: When a paired DualSense connects, the PS4 takes control of the connection at once, and the model CFI-ZCT2W often goes silent. Now this happens after the controller is ready. @ezecernadas found the cause and the solution.
  - **Where**: On by default on FW 9.00, 12.50 and 14.02. On 14.02 @IceBorz confirmed it, also after a restart of the PS4. On 12.50 @ezecernadas measured 20 reconnections out of 20 with the same solution, before 10 out of 24. On 9.00 it was only checked against the kernel code.
  - **Other firmwares from 9.00 on**: Still a test. Create the empty file `/data/onefamily/reconnect.test` while OneFamily is running. It lasts until the PS4 restarts.
  - **Only the DualSense**: Every other controller, also the original DualShock 4, connects as before.
  - **Pause**: Reports can stop for about half a second right after the connection. OneFamily releases buttons and sticks in that time.
  - **Safety**: The kernel is changed in memory only if every place is recognised, and put back when OneFamily closes. If the console stops before a DualSense has worked for 30 seconds, the next start goes without it. `dualsense_reconnect_fix = 0` in `/data/onefamily/onefamily.ini` turns it off.
- **Buttons Ignored After a Reconnection ([#120](https://github.com/ChiricoG/OneFamily/issues/120))**: OneFamily announced the virtual controller a second time when the DualSense came back within 10 minutes, and the PS4 could ignore its buttons. This is no longer done. There may be another cause (thanks to @ezecernadas).
- **DualSense Right After Pairing on FW 12.50 ([#120](https://github.com/ChiricoG/OneFamily/issues/120))**: The fix of v1.3.0 is now on by default there too. `dualsense_pairing_fix = 0` turns it off.
- **DualShock 4 Taken While It Charges ([#157](https://github.com/ChiricoG/OneFamily/issues/157))**: OneFamily took some original DualShock 4 (`054C:05C4`, manufacturer "Sony Interactive Entertainment") for a copy when they were connected by USB. The controller left and came back about every 16 seconds, with a message each time. Now a controller with a Sony name and the audio interfaces of a DualShock 4 is always left to the PS4. Copies without these interfaces, or with another name, work as before (report and logs by @ItsJokerZz).
- **DualShock 4 That Stops When a DualSense Joins ([#157](https://github.com/ChiricoG/OneFamily/issues/157))**: With an original DualShock 4 as player 1, another controller that connected could stop its input until it was turned off and on. OneFamily made a request to the PS4 that can act on the other controllers too. Now it leaves it out when another controller is connected, also an original one. The question "Who is using this controller?" can then appear only after a button is pressed (report by @ItsJokerZz).

## [v1.4.0-beta3] - Pre-release (2026-12-31)

> A DualShock 4 can charge from the PS4 without being taken by OneFamily, and the vibration of the DualSense has five levels.
>
> This is a beta: these changes were checked with simulated controllers and still need a test on a real console.

### Added
- **Vibration Strength of the DualSense ([#133](https://github.com/ChiricoG/OneFamily/issues/133))**: Five levels in the DualSense page of the Companion App: Off, Weak, Medium, Strong and Full. Square makes the controller vibrate for a moment with the chosen level. It is for the DualSense and the DualSense Edge, starts at Full, and does not change the adaptive triggers or other controllers. In `onefamily.ini` it is `dualsense_vibration`, in percent (request by @IxzzyRa).

### Fixed
- **DualShock 4 Taken While It Charges ([#157](https://github.com/ChiricoG/OneFamily/issues/157))**: Some DualShock 4 of the first model (`054C:05C4`) have the manufacturer name "Sony Interactive Entertainment". OneFamily took them for a copy when they were connected by USB, and read them together with the PS4. This gave errors, so the controller left and came back about every 16 seconds, with a message and the question "Who is using this controller?" each time. Now a controller with a Sony name and the audio interfaces of a DualShock 4 is always left to the PS4. Copies without these interfaces, or with another name, work as before. v1.3.1 has the same problem (report and logs by @ItsJokerZz).

## [v1.4.0-beta2] - Pre-release (2026-12-31)

> The DualSense reconnects without being paired again, a second controller does not stop an original DualShock 4, and Xbox controllers vibrate as they should.
>
> This is a beta: these changes were checked with simulated controllers and, for the reconnection, by running the kernel code of FW 9.00 and 12.50 in an emulator. They still need a test on a real console.

### Fixed
- **DualSense That Does Not Reconnect ([#120](https://github.com/ChiricoG/OneFamily/issues/120), [#152](https://github.com/ChiricoG/OneFamily/issues/152))**: When a paired DualSense connects, the PS4 takes control of the connection at once, and the model CFI-ZCT2W often goes silent. Now this happens after the controller is ready. @ezecernadas found the cause and the solution: on FW 12.50 it reconnected 20 times out of 20, before 10 out of 24.
  - **Where**: On by default on FW 9.00 and 12.50. The changed kernel code was run in an emulator for both, on FW 12.50 by @ezecernadas. On the other firmwares from 9.00 on, create the empty file `/data/onefamily/reconnect.test` while OneFamily is running.
  - **Only the DualSense**: Every other controller, also the original DualShock 4 and the DualSense Edge, connects as before.
  - **Pause**: Reports can stop for about half a second right after the connection. OneFamily releases buttons and sticks in that time.
  - **Safety**: The kernel is changed in memory only if every place is recognised, and put back when OneFamily closes. If the console stops before a DualSense has worked for 30 seconds, the next start goes without it. `dualsense_reconnect_fix = 0` in `onefamily.ini` turns it off.
- **Buttons Ignored After a Reconnection, First Attempt ([#120](https://github.com/ChiricoG/OneFamily/issues/120))**: With one controller, off and on again within 10 minutes, the PS4 could ignore its buttons. OneFamily announced the virtual controller a second time, which is no longer done. The buttons also worked in some reconnections with it, so there may be another cause (thanks to @ezecernadas).
- **DualShock 4 That Stops When a DualSense Joins ([#157](https://github.com/ChiricoG/OneFamily/issues/157))**: With an original DualShock 4 as player 1, connecting another controller could stop its input until it was turned off and on. OneFamily made a request to the PS4 that can act on the other controllers too. Now it leaves it out when another controller is connected, also an original one. The question "Who is using this controller?" can then appear only after a button is pressed (report by @ItsJokerZz).
- **Vibration of Xbox Controllers by Bluetooth**: Xbox Series, Elite 2 and newer Xbox One controllers got the vibration values one byte too late, so it was wrong or missing. Buttons and sticks were not affected, and neither was the older Xbox One S. Found in the kernel of FW 9.00, not yet tried on a console.

### Changed
- **Extended Mode on FW 11.00 ([#133](https://github.com/ChiricoG/OneFamily/issues/133))**: Confirmed by @IxzzyRa with vibration, gyroscope and touchpad, so it is now one of the tested firmwares.

## [v1.4.0-beta1] - Pre-release (2026-12-30)

> Xbox, Switch Pro, Joy-Con and DualSense Edge controllers by Bluetooth, mouse and keyboard, extra buttons, settings for the original DualShock 4, all the functions of the DualSense from firmware 9.00 on, and a Diagnostics page. The README has a new guide for each controller.
>
> This is a beta: the functions are complete, but most of them were checked only with simulated controllers. If something does not work, open an issue with the report of the Companion App (Diagnostics > Cross).

### Added
- **Xbox Controllers by Bluetooth**: Xbox Series, Xbox One and Elite 2 connect to the PS4 without a cable or adapter, also together with a DualSense. For firmware 9.00 and later (thanks to @MaCHeaMaRoBi for the analysis of the kernel and the tests).
  - **Connect by Bluetooth**: A new line of the Controllers page. It finds the controllers nearby, connects the one you choose and shows each step, or why it stopped and what to do.
  - **Only the first time**: After that, the Xbox button is enough while OneFamily is running.
  - **What works**: Buttons, sticks, triggers, vibration, and a function for the Share button. No battery level.
  - **How**: These controllers use Bluetooth Low Energy. The PS4 connects them with its own Bluetooth driver. OneFamily makes the kernel accept the model in six places, only if exactly those six are found, and puts them back when it closes.
  - **Older Xbox One S**: With its first software it uses the other kind of Bluetooth: choose "Xbox One" in More Bluetooth Controllers and connect it in the PS4 settings. Also for controllers that connect as one.
  - **Privacy**: Phones and other devices nearby are only counted. Their names and addresses are never shown or written.
- **Switch Pro and Joy-Con by Bluetooth**: Settings > More Bluetooth Controllers > Nintendo, then connect the controller in the PS4 settings.
  - **Joy-Con**: As on the Nintendo Switch, L + R joins the left and the right one, SL + SR uses one sideways. The PS4 asks who uses the controller only after this choice.
  - **Buttons and sticks first**: Then OneFamily asks for motion sensors and vibration. If the PS4 does not let these larger messages through, it goes back to buttons and sticks. "Nintendo, Simple" does not ask.
  - **Below 9.00**: Only where the DualSense works too, without motion and vibration.
- **For Both**: One brand at a time, next to the DualSense and to controllers by USB. The kernel is changed only if every place is found, and put back when OneFamily closes. Changed buttons, layout, deadzone and shortcuts are the same as by USB. If the PS4 stops right after the change or a connection, the brand stays off until you turn it off and on.
- **Original DualShock 4, Only in Games**: Until now OneFamily left this controller to the PS4. A new GoldHEN plugin, `onefamily_dualshock4.prx`, changes what games get from it. **Off by default**: Companion App > Controllers > DualShock 4 > Triangle > Changes in Games, with plugins on in the GoldHEN settings, then restart the game.
  - **Buttons**: Move a button, or set it to None, for example when R2 is broken and is pressed by itself. PS and Share belong to the PS4 and cannot be changed.
  - **Deadzones and vibration**: Separate deadzones for the left stick, right stick, L2 and R2, and less or no vibration.
  - **For each PS4 user**: "All users" is the default for everybody. Choose a user to give them different settings. They follow the PS4 user, not the controller.
  - **Other controllers**: The ones that OneFamily uses keep their own settings and are not changed twice.
  - **Files**: Settings in `/data/onefamily/dualshock4.ini`, log of the last game in `/data/onefamily/ds4_plugin.log`.
- **Mouse and Keyboard**: By USB they are one virtual DualShock 4, in games and in the PS4 menus. **Off by default**: Companion App > Controllers > Mouse and keyboard.
  - **Joins at the first key**: The PS4 asks who uses the controller only after a key or a click, not each time it starts.
  - **Aim**: The mouse moves the right stick, with the deadzone of the game taken into account. Speed, speed while aiming, smoothing and up / down can be changed, and tried in the app.
  - **Keys**: Every key and mouse button can be changed. F11 is a driving mode, F12 pauses.
  - **Files**: Settings in `/data/onefamily/kbm.ini`.
- **Extra Buttons**: Buttons that a DualShock 4 does not have can now do something: Companion App > Controllers > Cross > Extra buttons. They do nothing until you choose, and nothing is taken away from the other buttons.
  - **Xbox Series**: The Share button, by USB. Also on licensed controllers that have one.
  - **DualSense in Extended mode**: Mute. The setting "Mute Button" of the DualSense page still works, and a choice in Buttons comes first.
  - **Files**: In `/data/onefamily/controllers/`, for example `mute = cross`. Names: `xbox_share`, `mute`.
- **Sticks of Generic Gamepads**: For a stick that moves the wrong way, for example right and left when you push it up: Companion App > Controllers > Cross > Sticks.
  - **Two movements**: Push the stick up, then to the right. OneFamily finds the axes, also when they are inverted, exchanged with the other stick or with the triggers.
  - **Try it**: The app shows the stick. Without an answer in 15 seconds the old setting comes back.
  - **Files**: The same lines as before in `/data/onefamily/controllers/`, for example `rx = rz` and `invert_ry = 1`. Files that you already changed by hand stay valid.
- **Diagnostics Page**: A new tab of the Companion App for when something does not work.
  - **Checks**: The payload, the automatic start, the firmware, the DualSense, the controllers, the game plugins and the last problem in the log, each with what to do.
  - **Report**: Cross writes `/data/onefamily/report.txt`, one file to attach to an issue: checks, settings, changed buttons and logs. The names of the PS4 users and the Bluetooth addresses are hidden.
  - **Log**: Triangle shows it on the TV, all lines or only the problems.
- **DualSense by Bluetooth on More Firmwares**: On a firmware without a table of addresses, OneFamily searches the five places of the kernel that accept the DualSense, by the distances between them that are the same from 9.00 to 14.02. Until now it did this only from 9.00 on.
  - **Below 9.00**: Buttons, sticks and triggers only (Safe mode). The places may not be there on these firmwares: then nothing is changed, the log and the Diagnostics page say it, and USB controllers work as before. The kernel is read in a way that returns an error instead of stopping the console. The old explanation of the crash on 5.05 (v1.2.2: the kernel code ends at 4.5 MB) was wrong, and its cause is not known (#28).
  - **Safer from 9.00 on**: The kernel is changed only if all five places, each with its product, are where they are expected. Before, the nearest one was taken. OneFamily no longer calls two functions of the kernel at an estimated address, which is wrong on 9.00.
  - **Crash guard**: If the PS4 stops in the first 30 seconds, the next start is without Bluetooth, and the one after tries once more. After a second time it stays off for this version. Only for the first start of each version.
  - **Turn it off**: `dualsense_search = 0` in `/data/onefamily/onefamily.ini`. Firmwares with a table (9.00, 11.00, 12.50, 13.02, 13.50, 13.52, 14.00, 14.02) do not use the search.
- **DualSense Edge by Bluetooth**: Off by default, turn it on in **Settings > DualSense Edge**, then pair it in the PS4 settings. It works like a DualSense, also next to one and next to another brand. Not tried on a console yet.
  - **How**: The PS4 refused every product but the DualSense (`0x802F3701` in the log). OneFamily changes one byte in each of the five checks, only if all five are as expected, and puts them back when it is turned off. For the DualShock 4 and the other PS4 controllers nothing changes. The README and earlier notes said that the Edge worked, which was wrong.
  - **Back and Fn buttons**: They can get a function in Extended mode, as the other extra buttons.
  - **Crash guard**: If the PS4 stops, the Edge stays off until the setting is turned off and on.
- **DualSense in Extended Mode From Firmware 9.00 On**: Vibration, motion sensors, touchpad, lights and adaptive triggers, no longer only on six firmwares ([#107](https://github.com/ChiricoG/OneFamily/issues/107), [#117](https://github.com/ChiricoG/OneFamily/issues/117), [#128](https://github.com/ChiricoG/OneFamily/issues/128), [#149](https://github.com/ChiricoG/OneFamily/issues/149)).
  - **How**: The PS4 already allows the larger messages of a DualSense. OneFamily asks for them with the normal command of the Bluetooth driver, and no longer changes the kernel for this. If the PS4 does not accept them, the controller stays in Safe Mode.
  - **If no buttons arrive**: On a firmware where nobody used it yet, OneFamily goes back to Safe Mode after two such connections, until you select Safe Mode and then Extended.
  - **Extended (Experim.) removed**: It is not needed any more. If it was selected, Extended is used.
  - Thanks to @MaCHeaMaRoBi for the analysis of the kernel, and to [@z330](https://github.com/z330/AnyzBluetooth) for the results on 10.01.
- **DualSense on 13.52**: One more place of the kernel compares the product of the controller, and OneFamily did not know it on this firmware. Now it is changed too, only if the comparison is there. It may help a DualSense that was already connected when OneFamily starts.
- **Motion Sensors Without Drift**: When a controller lies still for 2 seconds, OneFamily measures the error of its gyroscope and removes it, so the aim no longer moves by itself. For the DualSense in Extended mode, the Switch Pro Controller and third-party PS4 controllers. A line with `motion drift corrected` in the log shows the values.

### Changed
- **README**: Rebuilt around the player. A **Controller Guides** section has the steps for each controller, and the installation comes first.
- **Issue Template**: It asks for the report of the Diagnostics page.

### Fixed
- **DualSense Right After Pairing on FW 12.50 ([#120](https://github.com/ChiricoG/OneFamily/issues/120))**: The fix is now on by default there too. It worked with a CFI-ZCT1W and a CFI-ZCT2W (@ezecernadas). `dualsense_pairing_fix = 0` in `/data/onefamily/onefamily.ini` turns it off. A CFI-ZCT2W that does not reconnect after it was turned off is a separate problem, not solved yet.
- **ShanWan, Betop and Logitech Gamepads**: The lines for the axes in the file of the controller (`rx = rz`, `invert_ry = 1`) had no effect on these controllers (IDs that start with 2563 or 20BC, and four Logitech models).
- **Generic Gamepads Without an Rz Axis**: The profiles that come with the app put half of the right stick on a trigger, and L2 and R2 on the stick. Now such a controller keeps the sticks and triggers that it describes.
- **Switch Capture Button**: It clicks the touchpad also on controllers that send short reports, as on the Switch Pro. The Buttons page now shows it, so you can move it.
- **Windows Build**: `build_app.ps1` did not compile `health.cpp`, so the Companion App could not be linked.

### Known Limits
- **Bluetooth**: One brand at a time next to the DualSense. Xbox controllers need firmware 9.00 or later. One Joy-Con sideways has no D-pad, right stick, Share, touchpad and R3.
- **DualShock 4 in games only**: On the home screen, in the PS4 menus and in the Companion App the controller stays as it is.
- **Extra buttons**: Not in Safe mode of the DualSense, where the controller does not send them. The paddles of the Xbox Elite controllers are not supported.
- **Typing with the keyboard**: While mouse and keyboard are used as a controller, the PS4 cannot use them. Turn it off, then plug them in again.
- **Mouse and keyboard by USB only**: Not by Bluetooth. Leave it off in games with their own support.
- **gamepad_helper**: This GoldHEN plugin changes the same buttons. The app does not turn the changes on while it is in `plugins.ini`.
- **After the update, restart the PS4**: The plugin changes nothing while an older OneFamily is still running with a controller connected.

## [v1.3.1] - Official Release (2026-12-30)

> Fixes for the first reports on v1.3.0. Checked with simulated controllers only, not on a console.

### Fixed
- **Vibration Test With Several Controllers ([#132](https://github.com/ChiricoG/OneFamily/issues/132))**: Only the controller shown in the Input Tester vibrates. Before, the first USB controller started too. With several controllers the test needs Controller Vibration turned on in Settings, and the app says so.
- **Switch Controllers ([#132](https://github.com/ChiricoG/OneFamily/issues/132))**: The strong vibration is now on the left and the light one on the right, as on a DualShock 4. Before, both sides received the same vibration. To be confirmed on a GameSir T4K.

### Changed
- **DualSense Right After Pairing on FW 14.02 ([#152](https://github.com/ChiricoG/OneFamily/issues/152))**: The fix is now on by default there too. It worked in both tests by @IceBorz, and a DualShock 4 was not affected. `dualsense_pairing_fix = 0` in `/data/onefamily/onefamily.ini` turns it off.

### Confirmed on Hardware
- **v1.3.0 on FW 9.00 ([#154](https://github.com/ChiricoG/OneFamily/issues/154))**: Game audio, DualSense reconnect and a DualShock 4 work with the pairing fix on (@MaCHeaMaRoBi).
- **nexHEN ([#140](https://github.com/ChiricoG/OneFamily/issues/140))**: Works on the latest version (@darkchieff).

### Known Limits
- **DualSense That Does Not Reconnect**: Not solved yet. On FW 14.02 a DualSense had to be paired again after it was turned off.

## [v1.3.0] - Official Release (2026-12-29)

> New Companion App, up to 4 USB controllers at once, button remapping for every controller, and a DualSense that works right after pairing on firmware 9.00. It includes everything from v1.2.5-beta1 to beta7, plus the changes made after beta7. Many parts were confirmed on consoles by the community. The connection fixes listed under "Controllers" and the final build were checked with simulated controllers only.

### Companion App
- **New Look**: Every page uses the same layout, with all settings visible without scrolling and clearer texts.
- **Controllers Page**: All connected controllers, USB and Bluetooth, with player, connection, battery and state. Square makes the selected one vibrate.
- **Buttons for All Controllers**: The remap page works for Xbox, Switch, DualShock 3, Stadia, third-party PS4, DualSense and generic controllers. Select an action, press Cross, then press the button you want. Without a confirmation the old buttons come back after 10 seconds.
- **Is OneFamily Running?**: If the payload does not answer, a page shows what was checked and what to do.
- **Input Tester**: Shows all buttons. Test Mode, where no button controls the app, starts with R3 and ends when R3 is held for 1 second. The drift check measures the stick without the deadzone.
- **Updates**: An incomplete PKG is rejected. The old payload stays in place until the new one is complete, and your settings are kept.

### DualSense over Bluetooth
- **Works Right After Pairing on FW 9.00 ([#120](https://github.com/ChiricoG/OneFamily/issues/120), [#125](https://github.com/ChiricoG/OneFamily/issues/125), [#152](https://github.com/ChiricoG/OneFamily/issues/152), [#154](https://github.com/ChiricoG/OneFamily/issues/154))**: The PS4 opened the input channels twice, and the controller stopped after two reports. The second opening is now skipped. Cause found by @ezecernadas and @MaCHeaMaRoBi, confirmed on FW 9.00 by @MaCHeaMaRoBi and @olvlid007.
  - **Other firmwares**: Off. Create the empty file `/data/onefamily/pairing.test` while OneFamily is running to turn it on until the PS4 restarts. It worked on FW 14.02 (@IceBorz).
  - **Safety**: It changes the Bluetooth code of the kernel in memory, for all Bluetooth controllers. If the console stops within 30 seconds, the next start goes without it. `dualsense_pairing_fix = 0` in `/data/onefamily/onefamily.ini` turns it off.
- **Game Audio on the Controller Speaker ([#154](https://github.com/ChiricoG/OneFamily/issues/154))**: Written by @MaCHeaMaRoBi and tested with GTA V on FW 9.00. Sounds that a game sends to the controller speaker play on the DualSense. FW 9.00 only and **off by default**: Companion App > Controllers > DualSense settings > Game Audio, with plugins on in the GoldHEN settings, then restart the game. The app installs the GoldHEN plugin `onefamily_audio_tap.prx`. Speaker Volume changes its volume.
- **Up to 4 DualSense at Once ([#150](https://github.com/ChiricoG/OneFamily/issues/150), [#152](https://github.com/ChiricoG/OneFamily/issues/152))**: The second one no longer connects without input. Two controllers were confirmed on FW 14.02 (@IceBorz). Analysis of the virtual pads by @pedrond654.
- **Extended (Experimental) ([#107](https://github.com/ChiricoG/OneFamily/issues/107), [#117](https://github.com/ChiricoG/OneFamily/issues/117), [#128](https://github.com/ChiricoG/OneFamily/issues/128), [#133](https://github.com/ChiricoG/OneFamily/issues/133), [#149](https://github.com/ChiricoG/OneFamily/issues/149))**: Optional mode with vibration, touchpad and motion for firmwares that are not verified yet. It may crash the console. After a crash OneFamily goes back to Safe Mode.
- **Start**: If Bluetooth is not ready after boot or Rest Mode, OneFamily tries again for about one minute.

### Controllers
- **Up to 4 USB Controllers at Once ([#137](https://github.com/ChiricoG/OneFamily/issues/137), [#144](https://github.com/ChiricoG/OneFamily/issues/144))**: Each one has its own virtual pad and vibration, also with identical models. `multi_usb = 0` goes back to one.
- **Arcade Encoders for Two Players**: Player 2 joins with the first button press.
- **Twin USB Joystick `0810:0001` ([#152](https://github.com/ChiricoG/OneFamily/issues/152))**: Both ports of the PS2 adapter, by @pedrond654. Confirmed on FW 14.00.
- **Flydigi Vader 5S ([#143](https://github.com/ChiricoG/OneFamily/issues/143))**: Works by cable. Confirmed on a PS4.
- **Known Generic Controllers**: About 30 models (8BitDo, GameSir, Xiaomi, iPega, Razer and others) could send wrong sticks and buttons since v1.2.2.
- **Generic Controllers**: Models that answer slowly, have several interfaces or send long reports are read correctly. The keyboard parts of controllers that also act as a keyboard are all taken over, which may help the MSI GC300 ([#151](https://github.com/ChiricoG/OneFamily/issues/151)), to be confirmed.
- **Nacon, Qanba, Brook, Zeroplus and Similar Brands**: Models that do not send PS4 reports are used as generic controllers. Before, no button worked.
- **Switch**: Vibration uses the right strength. Pressing L + R on clones no longer loses the report.
- **Xbox**: No button stays pressed after a very short tap, or when a wireless 360 controller is switched off.
- **Triggers**: Remapped L2/R2 and trigger axes also work in games that read the analog value.
- **Controllers That Only Return Errors**: Paused for 15 seconds, without a message every second.
- **Keyboards and Headsets**: Their media keys are left to the PS4.

### System
- **nexHEN ([#140](https://github.com/ChiricoG/OneFamily/issues/140), [#153](https://github.com/ChiricoG/OneFamily/issues/153))**: Fix for the freeze at start, found by @ItsJokerZz. Not confirmed on a console yet.
- **Kernel Code**: The parts of OneFamily that run in the kernel no longer keep data where an interrupt could overwrite it.
- **Settings File**: Settings written by hand are kept, files are replaced in one step, and out-of-range values can no longer block the triggers or the sticks.
- **Log**: Timestamps, every USB device once with its interfaces, and the state of each Bluetooth connection.

### Known Limits
- **DualSense That Does Not Reconnect**: Sometimes it stays silent when it reconnects. This is a separate problem, not solved yet. See the [Troubleshooting](README.md#dualsense-connects-but-no-buttons-respond) section.
- **DualShock 4 on FW 9.00**: Pairing one with the pairing fix on has not been checked yet.
- **Game Audio**: Not tested with other games or with two DualSense controllers.

### Documentation
- **README**: New screenshots and texts, checked against the code, with a list of what is not supported.
- **License**: The copyright line names ChiricoG and OneFamily. The terms are the same (MIT).

## [v1.2.5-beta7] - Pre-release (2026-12-29)

> Adds an optional test for the DualSense that stops sending input right after pairing. It is off by default: without the file below, Bluetooth works as in beta6. Checked with host tests only, not on a console.

### DualSense Connected Without Input ([#120](https://github.com/ChiricoG/OneFamily/issues/120), [#125](https://github.com/ChiricoG/OneFamily/issues/125), [#152](https://github.com/ChiricoG/OneFamily/issues/152), [#154](https://github.com/ChiricoG/OneFamily/issues/154))
The probable cause is known: right after pairing, the PS4 opens the input channels twice, and the DualSense stops after two reports. @ezecernadas found where this happens on FW 12.50, and @MaCHeaMaRoBi found the same code on FW 9.00 and showed the double event with the same controller that works in a normal connection.
- **Pairing Test**: Create the empty file `/data/onefamily/pairing.test` while OneFamily is running. A message appears within a few seconds, and until the PS4 restarts the second opening is skipped. Then remove the DualSense from the Bluetooth devices of the PS4 and pair it again.
- **How It Works**: It changes four bytes of the Bluetooth code of the kernel, in memory only, for all Bluetooth controllers. They are restored when OneFamily stops. On FW 9.00 and 12.50 the place is the one found by the testers. On other firmwares it is used only if the whole sequence of instructions is found exactly once, otherwise nothing is changed.
- **Risk**: It has never run on a console and could freeze the PS4. The file is deleted before the change, so the test never starts again by itself after a restart.
- **Log**: Counts how many times the controller becomes ready in each connection: once when it works, twice in the silent ones.
- **Next Connections**: This test is about the first connection after pairing. A DualSense that does not reconnect for some minutes may be a separate problem.

### Fixed
- **Kernel Code**: The parts of OneFamily that run in the kernel no longer keep data below the stack pointer, where an interrupt could overwrite it. In rare cases this could have stopped the console while OneFamily starts. Found by reading the compiled code, not from a report.

### Documentation
- **License**: The copyright line names ChiricoG and OneFamily, together with the old project name (`xbox_controller_plugin`). The terms are the same (MIT).

## [v1.2.5-beta6] - Pre-release (2026-12-29)

> Removes the two DualSense changes of beta5, which did not work. Replaces beta5, also with the new Companion App. Checked with host tests only, not on a console.

### DualSense Connected Without Input ([#120](https://github.com/ChiricoG/OneFamily/issues/120), [#125](https://github.com/ChiricoG/OneFamily/issues/125), [#152](https://github.com/ChiricoG/OneFamily/issues/152))
Not fixed yet. @IceBorz tested beta5 on FW 14.02:
- **Bluetooth Device**: No longer opened again after a silent connection. In that test the DualSense did not come back at all afterwards, not even after 6 minutes.
- **Virtual Pad**: Created at the first report again. The controller was already silent before it was created, so it is not the cause.
- **Log**: Still records every Bluetooth event except the one of each input report. In the silent connection the event "controller ready" (`0x1A`) came twice, and the input stopped after the second one.

## [v1.2.5-beta5] - Pre-release (2026-12-29)

> New look for the Companion App, with a page for all controllers and button remapping for every type. It also tells why OneFamily is not running, tries two possible fixes for a DualSense that connects but sends nothing, and fixes generic, Switch and PS4-brand controllers. Checked on Linux with images of every screen and simulated controllers and consoles, not on a console.

### DualSense Connected Without Input ([#120](https://github.com/ChiricoG/OneFamily/issues/120), [#125](https://github.com/ChiricoG/OneFamily/issues/125), [#152](https://github.com/ChiricoG/OneFamily/issues/152))
The cause is still unknown. These two changes are attempts and need a test on a console.
- **First Connection**: The virtual pad of a new DualSense is created one second later, when the Bluetooth link is complete. In the logs of #152 the connections that went silent created it at the first report.
- **Next Connections**: When a DualSense that sent nothing is switched off, OneFamily opens the Bluetooth device again, so the PS4 may accept the controller without the wait of about five minutes. The player keeps the account. It is not done while another DualSense is linked.
- **Log**: Records every Bluetooth event of the PS4 except the one of each input report, not only connections and disconnections.

### Added
- **Controllers Page**: Lists every connected controller, USB and Bluetooth together, with player, connection, battery and state. Square makes the selected controller vibrate, to find out which one it is. A DualSense that is connected but sends nothing ([#120](https://github.com/ChiricoG/OneFamily/issues/120), [#125](https://github.com/ChiricoG/OneFamily/issues/125)) is shown as such, with what helps today: turn it off, do not touch it for 6 minutes, then press PS once (found with @IceBorz in [#152](https://github.com/ChiricoG/OneFamily/issues/152), on one console). The DualSense settings open from here.
- **Buttons for All Controllers**: The remap page also works for Xbox, Switch, DualShock 3, Stadia, third-party PS4 and DualSense controllers, not only for generic ones, and shows the names printed on the controller. Changed buttons have a blue dot.
- **Press the Button You Want**: Select an action, press Cross and then the button on the controller. The press is not sent to the PS4. An action that loses its button gets the old one of the other action.
- **Keep the New Buttons?**: After saving, the old buttons come back in 10 seconds without a confirmation, so a wrong choice cannot leave you without Cross or Circle.
- **Is OneFamily Running?**: When it opens, the Companion App asks the payload for an answer. If none comes, a page shows what was checked and what to do: restart the PS4, update GoldHEN to 2.4b18.10 or newer and turn on AutoRun, or report a crash with the log. The app can be used anyway, and the message stays in the sidebar and in Info. GoldHEN has no call that tells its version, so the app cannot tell an old GoldHEN from AutoRun switched off.
- **Setup Page**: Names the oldest GoldHEN version that can start payloads by itself, before the first restart.
- **Bug Report Form**: Asks for the PS4 firmware and the GoldHEN version.

### Changed
- **Companion App Layout**: Every page uses the same margins, header, footer and card style. All settings are visible without scrolling, in the Settings page (8) and in the DualSense page (9).
- **Input Tester**: Shows the D-pad, the action buttons, Share, Options, PS and the touchpad click, not only sticks and triggers.
- **Clearer Texts**: Shorter descriptions, one icon style ([Lucide](https://lucide.dev)), semibold titles (Montserrat) and a darker wallpaper.
- **Faster Drawing**: One full-screen copy less per frame.
- **Test Mode**: R3 still enters it, but now only a 1 second press of R3 leaves it, so R3 can be tested too. The Input Tester lights up the buttons only in Test Mode, because outside of it some of them control the app.
- **Circle**: No longer closes the app in the Input Tester and Controllers pages. Options does.

### Controllers
- **Known Generic Controllers (8BitDo, GameSir, Xiaomi, iPega, Razer and others)**: About 30 models in the built-in list could send wrong sticks and buttons since v1.2.2, because their layout was guessed instead of read from the controller. It is read again. ShanWan, Betop and Logitech keep their fixed layout.
- **Analog Triggers**: A profile that names a trigger axis the controller does not have no longer leaves L2/R2 at 0 in games that read the analog value.
- **Switch Pro Vibration**: The strength was sent on the wrong scale: weak vibrations could be lost and strong ones went over the recommended maximum.
- **Back / View Button**: Also works for the Switch Minus button, as the setting says.
- **Swap Bumpers & Triggers, Trigger Sensitivity**: Also work for generic controllers.
- **guide_action**: This `onefamily.ini` setting also works for generic controllers and for the DualSense over Bluetooth.
- **Nacon, Qanba, Brook, Zeroplus and Similar Brands**: A model that does not send PS4 reports is now used as a generic controller. It connected but no button worked.
- **Profiles**: Saving a generic profile while a button is held no longer leaves its old action pressed.

### Documentation
- **README**: New app screenshots and shorter texts, checked against the code. Wrong statements corrected: Back + Start clicks the touchpad, a DualSense connected by USB only charges, Extended mode depends on the firmware. Added what is not supported, how to update and the settings that are only in the file.

### Fixed
- With a USB controller and a Bluetooth DualSense together, the app only knew the one that had written its state last.
- Saving the buttons of a generic controller added default axes to a profile that had none. Comments and the order of the file are kept too.
- The update badge was hidden behind the Test Mode card.
- The download progress bar was longer than its card.
- Confirmation messages covered the drift result and the vibration test. They are now in the footer.
- Descriptions and values overlapped in the DualSense page, and the logo text overlapped the Input Tester and Remap pages.
- After an update, the setup page said that the settings had been replaced with defaults. They are kept. It also said "completed" when a step had failed. Now it shows which step failed and how to fix it.
- The app now uses the regular font if a font file cannot be loaded.
- Input Tester: a player selected with the D-pad was deselected at once by the controller that pressed it.
- Input Tester: the vibration test could run during the drift check and spoil the result.
- A diagonal on the D-pad or on the stick could change a setting while moving to another row.
- The current page could change by itself when a controller connected or disconnected.
- A button that is still held when the app opens or a PS4 menu closes is no longer a command.

## [v1.2.5-beta4] - Pre-release (2026-12-29)

> Fixes from a full review of the code. Checked with host tests only, not on a console.

### Controllers
- **Xbox 360 Wireless Receiver**: Switching the pad off with a button or stick held no longer leaves that input pressed.
- **L2/R2 Remapping**: The analog value now follows the rule (USB and DualSense). A remapped or disabled trigger still worked in games that read the analog axis.
- **Xbox One / Series**: A very short tap can no longer stay pressed until the next report. The Guide button now follows the remap rules and no longer releases a held View button.
- **Switch Pro Clones**: Pressing L + R (or Y + R) on pads that send short reports no longer drops the report.
- **DualSense Bluetooth Start**: If `/dev/bt` is not ready after boot or Rest Mode, OneFamily tries again for about one minute instead of giving up until the next restart.
- **Latency with USB and Bluetooth Together**: An idle USB controller no longer holds up a Bluetooth DualSense for up to 16 ms.
- **Interrupted Connections**: A controller that disappears while starting is released completely and no longer shown as connected.
- **`disable_speaker`**: Applied when a USB DualShock 4 connects, not only at the first vibration.
- **Malformed HID Descriptors**: Can no longer block the daemon.

### Settings
- **Hand-Made Settings Kept**: The app no longer removes `mode` and `guide_action`, or rounds `stick_deadzone` and `trigger_threshold`, at every save and update. HID profiles keep their axes, inversion and `rumble_gain`, and a button set to None stays None.
- **No Fallback to Defaults While Saving**: The daemon could read the file while the app was rewriting it and use the defaults for a moment. Files are now replaced in one step.
- **Limits**: `trigger_threshold = 0` no longer keeps L2/R2 pressed, and a very high `stick_deadzone` no longer inverts the stick or stops the daemon. Comments after a value are accepted.

### Companion App
- **Update Download**: An incomplete PKG is now rejected instead of being reported as complete.
- **Installation**: The old payload stays in place until the new one is complete. An unreadable `payloads.ini` is no longer replaced, which removed the other payloads from the list, and write errors are shown.
- **Drift Calibration**: It measured the stick after the deadzone and suggested a value that was too low. The result is now applied at once.
- **Remap HID**: Swapping two different controllers no longer edits the profile of the first one.
- **Text**: Accented letters and bullets are displayed correctly.

### Diagnostics
- **Link Fields on FW 9.00 and 13.52 (Issues #120, #125)**: The fields added in v1.2.5-beta3 were never logged on these two firmwares.
- **Disconnect Test (Issues #120, #125)**: Turning a silent DualSense off and on often makes it work. If `/data/onefamily/disconnect.test` exists, OneFamily asks one controller to disconnect, once, with the kernel request found by @MaCHeaMaRoBi (#154). FW 9.00 only. The controller may have to be paired again: this is what the test has to find out before OneFamily can do it by itself.

### Confirmed on Hardware
- **First DualSense Speaker Sound (Issue #154)**: The beeps of the speaker test were heard on FW 9.00 (@MaCHeaMaRoBi), so the audio format is correct. The link carries only about 7 KB/s, while the current format needs about 37 KB/s: game audio is still not available.

---

## [v1.2.5-beta3] - Pre-release (2026-12-28)

### Diagnostics
- **Silent DualSense Connections (Issues #120, #125)**: Known problem, not fixed yet: some connections deliver two input reports and then nothing. `onefamily.log` now has timestamps, the first output results of each connection (including "link busy", which was discarded silently), the first input reports of every reconnection, and a summary after 3 seconds without input. The calibration is then requested once more, to check that the controller still answers. On firmwares with a verified `bthid` offset, the log also shows the link fields that the kernel checks before delivering input (read-only, analysis by @MaCHeaMaRoBi).
- **DualSense Speaker Test (Issue #154)**: The first run on FW 9.00 was silent: 459 of 560 reports were refused because the link was busy. The test now repeats a refused report instead of skipping it and measures the wait for 78, 142 and 398 byte reports. Still FW 9.00 only and off unless requested.

### Confirmed on Hardware
- **Two DualSense Controllers over Bluetooth (Issue #150)**: Working in a game on FW 14.02 (@IceBorz). Connecting them can still take many attempts.
- **Twin USB Adapter and Multi-Pad Fix (Issue #152)**: Both ports, profile switching and in-game rumble on FW 14.00 (@pedrond654).

---

## [v1.2.5-beta2] - Pre-release (2026-12-28)

### Companion App
- **Input Tester Slot Flicker (Issue #132)**: Moving the left stick no longer switches the displayed player slot, which made one controller look active on slots 1, 2 and 4. The D-Pad now switches between connected slots only.

### Diagnostics
- **DualSense Speaker Test (Issue #154)**: Development aid, FW 9.00 only and off unless requested. If `/data/onefamily/speaker.test` exists while a DualSense is connected in Extended mode, OneFamily plays built-in beeps on the controller once, then beeps with vibration. The link report size is raised from 78 to 398 bytes only while each audio report is sent, because the kernel applies the same limit to input reports (analysis by @MaCHeaMaRoBi, #99). It writes to kernel memory and has never run on a console: it may crash it. Game audio is not supported yet.

### Confirmed on Hardware
- **`bthid` Address Detection**: On FW 9.00 the address read from the kernel code matches the verified one (log by @MaCHeaMaRoBi, #99). Extended (Experimental) itself is still unconfirmed on other firmwares.
- **Flydigi Vader 5S (Issue #143)**: The start sequence added in v1.2.5-beta1 works on the reporter's PS4.

---

## [v1.2.5-beta1] - Pre-release (2026-12-28)

> Built and checked against a simulated kernel / `libScePad` only. Needs confirmation on real consoles before v1.2.5.

### Flydigi Vader 5S (Issue #143)
- **Start Sequence**: The wired Vader 5S (`37D7:2801`) kept leaving the USB bus because it only received the GIP Power On command. It now gets identify ACK, LED, authentication and Power On, repeated while it stays silent. Candidate fix based on the user's log and on the order used by community drivers, to be confirmed on hardware.

### Multiple USB Controllers (Issues #137, #144)
- **Up to 4 USB Controllers at Once**: Each controller has its own driver state, virtual pad and rumble, including identical models. Unplugging one leaves the others working. With a single controller, timing is unchanged. `multi_usb = 0` in `onefamily.ini` restores the previous behaviour.
- **Two-Player Arcade Encoders**: Encoders that expose one joystick collection per player (e.g. Xin-Mo Dual Arcade) get a second pad when player 2 presses a button. Encoders that use one USB interface per player are not supported yet.

### Twin USB Joystick Adapter (Issue #152)
- **Both Ports of `0810:0001` PS2 Adapters**: Independent pads and rumble for the two ports, joining with a 500 ms Cross hold (contributed by @pedrond654).

### DualSense Extended Mode on More Firmwares (Issues #107, #117, #128, #133, #149)
- **Extended (Experimental)**: New opt-in Bluetooth Stream Mode for firmwares without a verified `bthid` offset. The address is read from the kernel instruction that uses it instead of being guessed. If the console crashes while the mode is being tried, OneFamily returns to Safe Mode at the next start. The existing modes behave as before.

### Multiple DualSense Controllers over Bluetooth (Issues #150, #152)
- **Second DualSense No Longer Silent**: `bt_driver_init()` registers up to 4 DualSense entries again. The `/dev/bt` registration ioctl keeps one device entry per call, so the single registration used since v1.2.2-beta6 left every DualSense after the first one connected but without input. The DualSense Edge entry is registered second, so a full table can never lock it out.
- **`scePadSetConnection` Limited to a Lone Virtual Pad**: The call is skipped while another virtual pad is active, because on FW 14.00 it silenced the other pad or routed the new one to the first user (analysis by @pedrond654, #152). Behaviour with a single controller is unchanged.

### nexHEN Support (Issues #140, #153)
- **Fixed Freeze in `sceMbusInit()`**: `libSceIpmi` and `libSceRegMgr` are loaded before `libSceMbus`, `libScePad` and `libSceUserService` when the host process does not have them, using `sceKernelLoadStartModule` so their `module_start` runs (root cause and original fix by @ItsJokerZz). Under GoldHEN, where both are already loaded, the loading path is unchanged.

### DualSense Boot-Time Connect (Issue #120)
- **Virtual Pad Subsystem Ready Before Bluetooth**: `libSceMbus` and `libScePad` are initialized before `/dev/bt` is opened, so a DualSense that reconnects during boot no longer lands in the middle of their initialization. Candidate fix, to be confirmed on FW 12.00.

### Documentation
- **DualSense Speaker Audio (Issue #154)**: The README listed speaker audio over Bluetooth as available. It is not: it is now marked as in development, and the speaker volume setting has no audible effect yet.

### Diagnostics
- **Rumble (Issue #155)**: `onefamily.log` now records the `scePadVirtualDeviceGetRemoteSetting` return code, the motor bytes and the first 32 raw bytes when they change (limited per connection).
- **`bthid` Code Export (Issue #154)**: Development aid for DualSense speaker audio. If `/data/onefamily/bthid.request` exists at start, the kernel code window already read by the allowlist scan is saved once to `/data/onefamily/bthid_<FW>.bin`. Read-only, and off unless requested. Do not attach this file to public issues.
- **USB (Issues #143, #151)**: Every USB device is logged once with its interfaces and endpoints, and failures to open or claim a recognized controller are no longer silent.

---

## [v1.2.4] - Official Release (2026-12-24)

### Critical System & Payload Stability (Issue #147)
- **Eliminated `ScePartyDaemon` Crash When Launching Secondary Payloads**: Updated `daemon_kernel_init()` in `daemon_syscalls.c` to resolve `sceKernelSendNotificationRequest` and `scePthreadCreate` from already-loaded modules via syscall `592` (`sceKernelGetModuleList`) first, reusing `ScePartyDaemon`'s existing `libkernel_sys.sprx` instead of loading a duplicate `libkernel.sprx` into the host process (#147).
- **Default Config Synchronization**: Synced `g_config = *cfg` immediately after `daemon_config_init_defaults()` in `config.c` so `translator.c` never runs with zeroed settings when `onefamily.ini` has not been created yet.

### DualSense Bluetooth Fixes & Expanded Firmware Tables (Issues #93, #97, #101, #102, #108, #110, #114, #115, #117, #120, #125, #128, #130, #131, #133, #135, #138, #145)
- **Fixed Padded `0x01` Input Reports & Stack OOB Guard (FW 14.00 / 14.02)**: Updated `decode_dualsense_bt_report()` in `bt_driver.c` to accept simple report `0x01` of any length `>= 9` (preventing zero-padded 78-byte `0x01` packets from being dropped as `unexpected packet (len=78, id=0x01)`) and gated battery/IMU/touchpad `extended_sample()` processing strictly on `dev->extended_mode && length == 78` (#130, #102, #108, #138).
- **Verified Static Kernel Allowlist Tables (FW 13.02, 13.50, 14.00, 14.02)**: Added verified zero-delay static allowlist and lock/unlock tables for FW `13.02`, `13.50`, `14.00`, and `14.02`, eliminating the Ring-0 AOB scan overhead on startup and GoldHEN AutoRun (#114, #118, #131, #135, #147).
- **Already-Patched AOB Recovery**: Added a strict secondary AOB pass for already-patched `0x054C:0x0CE6` allowlist clusters so restarting OneFamily without a console reboot no longer fails with `rc=-45 / detail=0x311` (#131, #147).
- **Clean Bluetooth Disconnect Event (`ev_type=0x19`) Handling**: Cleared `last_raw_len` on connect/disconnect events and cleanly transitioned devices to the 10-minute grace window on `ev_type=0x19` without pulsing PS on reconnect (#120).
- **Removed Permanent Credential Elevation & Auto PS Pulse**: Preserved native GoldHEN credentials in `vpad.c` (using temporary elevation only as fallback) and removed the automatic PS button pulse on attach in `CONFIG_MODE_AUTO` alongside a `2500 ms` `AddDevice` settle guard (#97, #101, #110).
- **FW 9.00 Extended Mode & Safe Mode Diagnostics**: Added verified FW `9.00` `bthid` context offset (`0x2613DB0`) and exposed `capacity_unsupported` / `fw_bcd` to the Companion App UI so unmapped firmwares clearly explain why Safe Mode (`0x01`) is active (#115, #117, #128, #133, #145).

### Virtual DualShock 4, Touchpad & Multi-Controller Fixes (Issues #118, #121, #122)
- **Fixed Native DualShock 4 PS Button After USB Disconnect**: Removed the erroneous `sceMbusDisconnectDevice(handle)` call in `vpad_slot_close()` (which passed a `libScePad` handle as an Mbus device ID) and flushed a neutral input frame prior to `scePadSetConnection(handle, 0)` and `scePadVirtualDeviceDeleteDevice(handle)` (#118).
- **Rolling Synthetic Touchpad Tracking ID**: Added a per-slot rolling 7-bit touch ID (`1..127`) in `vpad_send_data_slot()` for synthesized touchpad clicks so PS4 titles and PS2 Classics reliably register consecutive touchpad presses (#121, #122).

### USB Controllers, Generic HID & Switch Pro Protocol Fixes (Issues #22, #104, #105, #106, #119, #124, #139, #142, #146, #148)
- **Preserved Non-Gamepad Composite Keyboards & Headsets**: Deferred secondary composite keyboard `DetachKernelDriver`/`ClaimInterface` for `CONTROLLER_GENERIC_HID` until after `generic_hid_setup()` confirms the device is an active gamepad, preventing Orbis `ukbd` detachment on real keyboards and USB headsets (#119).
- **GameSir Cyclone 2 Switch Pro USB Handshake**: Added passive `EP_IN` detection for Switch Pro-compatible controllers with non-Nintendo strings (such as GameSir Cyclone 2 wired/dongle) that emit the Nintendo `0x81 0x01 0x00 0x03` boot announcement, completing the `0x80 0x02` -> `0x80 0x04` handshake and enabling full `0x30` mode only after verified ACK while keeping passive clones untouched (#142, #146, #148).
- **Betop 2.4 GHz (`0x20BC:0x5500`) & Legacy HID Support**: Added `0x20BC:0x5500` built-in mapping and prevented `generic_hid_setup()` from rejecting legacy `0x2563`/`0x20BC` gamepads when descriptor reads are skipped, while discarding `<= 2` byte wireless receiver status packets (#124).
- **Composite Keyboard Detection & Single Joy-Con Rejection**: Widened composite keyboard matching to `bInterfaceClass == 0x03 && bInterfaceProtocol == 1` (#139) and explicitly rejected single Nintendo Joy-Cons / Charging Grip (`0x057E:0x2006/2007/200E`) (#22).
- **Deferred Share Modifier, Log Rotation & 1000 Hz USB Latency**: Included all `v1.2.4-beta1` and `v1.2.4-beta2` improvements (Deferred Share tap/hold/combo handling, automatic `onefamily.log` -> `onefamily.prev.log` rotation, 1000 Hz USB polling, Xbox Series X|S solid Guide LED, and README Troubleshooting guide).

---

## [v1.2.4-beta1] - Pre-release (2026-11-14)

### DualSense Bluetooth Kernel Safety & Multi-Controller Fixes (Issues #74, #76, #81, #85, #86, #93, #95)
- **Firmware-Gated Kernel Link Capacity Patch**: Restricted `apply_controller_capacity()` strictly to verified firmware versions (`12.50`, `13.02`, `13.04`, `13.50`, `13.52`) and removed the blind secondary Ring-0 pointer scan (`0x2612000..0x2613000`), resolving kernel page fault crashes when connecting a DualSense via Bluetooth on FW `9.00` and `12.00` (#85, #86, #95).
- **Fixed Ring-0 Credential Elevation (`kernel_elevate_ucred`)**: Corrected FreeBSD `syscall(11)` argument wrapper unpacking (`uap->req`) and added `proc + 0x40` `p_ucred` resolution in `vpad.c`, resolving `ret=-3` credential elevation failures across all firmwares (#79, #81, #93).
- **Restored `scePadSetConnection(1)` in Auto Mode**: Restored virtual port connection state registration upon opening a slot in `CONFIG_MODE_AUTO`, allowing `SceShellCore` to accept D-Pad/Cross navigation and PS button prompts on the "Who is using this controller?" user selection screen (#74, #76, #81, #93).
- **DualSense Bluetooth Reconnection & Multi-Pad Polling**: Updated `controller_capacity()` to patch all matching `bthid` link table entries for a reconnecting MAC address (#81), and moved the per-device `ioctl(0x80206233UL)` fallback poll outside the `ready <= 0` block so a second, third, or fourth Bluetooth DualSense is never starved while Controller 1 is active (#74).

### USB Controller Compatibility, 1000 Hz Polling & Rumble Fixes (Issues #22, #23, #24, #52, #70, #77, #84, #87, #90, #94)
- **Genuine Sony DualShock 4 Charging Protection & Clone Detection**: Updated `usbd_is_sony_device()` to inspect USB Audio (`bInterfaceClass == 0x01`) interfaces present on all authentic Sony DualShock 4 v1/v2 controllers, ensuring genuine DS4 pads plugged into USB for charging are never hijacked (#87) while third-party DS4 clones lacking USB Audio (GXtrust Muta 542, GameSir Cyclone 2, generic `0x054C:0x05C4` pads) are deterministically claimed on first plug (#22, #77, #84).
- **1000 Hz High-Polling 2.4GHz Wireless Dongles**: Removed the `xfer_dur_us < 2000ULL` gate for `bInterval < 4` endpoints in `usb_driver.c` and dynamically paced the main daemon loop at `1000 Hz` (`1000 us`) when a high-polling USB receiver (such as GuliKit KK3 Max) is active, eliminating input queue buildup and dongle sleep disconnects (#24).
- **Genuine DualShock 3 USB Activation**: Aligned `CONTROLLER_DS3` initialization with Linux `hid-sony.c` (`GET_REPORT 0xF2`, single 4-byte `SET_REPORT 0xF4`, no `0xF5` on genuine DS3, and `10 ms` settle delay before LED report), preventing genuine PS3 controllers from disconnecting after the first report (#52).
- **PowerA MOGA XP-Ultra & Xbox One GIP Announce**: Restored the `is_powera_moga` (`0x20D6:0x4005`) handshake guard and added automatic GIP Power-On (`0x05`) + vendor initialization whenever a GIP Announce (`0x02`) packet arrives during polling (#23, #70).
- **Persistent Xbox One USB Rumble**: Reset `s_xone_ep_out_stalls` after GIP initialization and excluded transient USB timeouts (`0x80240007`) from the permanent endpoint stall counter so Xbox One vibration never stops during gameplay (#94).
- **Nintendo Switch Stick Scaling & Hori Taiko Drum Support**: Increased Switch clone stick axis normalization factor to `165/100` for full `0..255` deflection (#22) and added Hori Switch Taiko Drum (`0x0F0D:0x00F0`) and Hori wired Switch PIDs to `is_switch_input_only_controller()` (#90).

### Touchpad Left/Right Click, 4-Way Swipe Emulation, Rest Mode & Companion App (Issues #73, #78, #82, #83, #88, #89, #92, #96)
- **Touchpad Left/Right/Center Click & Directional Swipe Shortcuts**: Added universal combinations on both USB and Bluetooth controllers:
  - `Share + L1` or `Share + D-Pad Left`: Left Touchpad Click (`x = 400, y = 470`).
  - `Share + R1` or `Share + D-Pad Right`: Right Touchpad Click (`x = 1520, y = 470`).
  - `Share + Options / D-Pad Up / Cross / L3`: Center Touchpad Click (`x = 960, y = 470`).
  - `Share + Right Stick` (Up/Down/Left/Right): Smooth 4-way capacitive touchpad swipe without mechanical click (#82, #83, #88, #89).
- **PS4 Rest Mode & Bluetooth Resume**: Immediately release the USB handle and close the virtual pad slot on `SCE_USBD_ERROR_NO_DEVICE` (`0x80240004`) without querying the USB device list during suspend, and automatically reinitialize `/dev/bt` upon waking from Rest Mode (#92).
- **Debounced DualSense Low-Battery Alert & System Notifications Toggle**: Added a 20-sample discharging debounce (`<= 15%`) for DualSense low-battery warnings (#78) and added a `System Notifications` (`Enabled` / `Disabled`) setting card in the Companion App (#73).
- **Companion App Input Tester L2/R2 Fix**: Removed `L2` and `R2` from player slot switching in the Input Tester tab so analog trigger percentages (`0%..100%`) can be tested without switching slots (#96).

---

## [v1.2.2] - Official Release (2026-11-09)

### DualSense In-Game Speaker Audio Streaming & Volume Control (Issue #61)
- **Native Orbis Controller Speaker Integration**: Enabled in-game controller audio output directly through the DualSense internal speaker over native PS4 Bluetooth (`SCE_AUDIO_OUT_PORT_TYPE_PADSPK`). Hear walkie-talkie dispatches and phone calls in Grand Theft Auto V, flashlight clicks and tape recordings in The Last of Us Remastered, and BB cries in Death Stranding directly from the controller speaker while the primary game audio mix remains active on the TV or monitor.
- **Hardware Extended Report 0x31 Audio Control**: Enabled `0x20` (Speaker Volume) and `0x80` (Audio Control) in `valid_flag0` (`out[3]`), mapped volume to hardware range 0..255 in `out[8]`, and routed stream to mono internal speaker sink (`out[10] = 0x01`).
- **Bluetooth Active Mode Pacing**: Reduced keep-alive heartbeat interval to 500 ms while active, keeping the Bluetooth baseband channel pinned in Active Mode and eliminating Sniff Mode power-saving audio latency, buffer underruns, and crackling.
- **Companion App Volume Card & Instant Mute**: Added Card 5 in the DualSense tab for interactive speaker volume adjustment (0% to 100%) with a visual progress gauge and a Square button shortcut to immediately toggle mute.

### Centralized Version Management System
- **Single Source of Truth**: Introduced `version.properties` in the project root to centrally control version strings across all components (daemon, app, SFO, updater, and documentation).
- **Automated Synchronization**: Integrated `scripts/generate_version.py` and `set_version.ps1` to automatically update `include/onefamily_version.h`, `param.sfo`, and `README.md` in a single command.

---

## [v1.2.2-beta16] - Pre-release (2026-11-08)

### DualSense Adaptive Trigger Force Calibration (Issue #64)
- **Calibrated Motor Force for Simple Effect Modes**: Corrected trigger parameter encoding in `bt_driver.c` for Feedback (`0x01`), Weapon/Hair Trigger (`0x02`), and Vibration (`0x06`). Previously, preset values used zone indices (1-8) resulting in ~2-3% motor exertion.
- **Hair Trigger Preset (`0x02`)**: Calibrated start position (`0x20`), end position (`0x50`), and full motor force (`0xFF` / 100%) for an immediate, tactile break point.
- **Continuous Resistance Preset (`0x01`)**: Set start position (`0x00`) with medium force (`0x64` / 40%) for smooth resistance across the entire pull.
- **Trigger Vibration Preset (`0x06`)**: Configured frequency (`0x0C` / 12 Hz) and high amplitude (`0xC8` / 78%) for robust haptic feedback.
- **Active Motor Release on Trigger Off**: Changed Off command from `0x00` to `0x05`, actively releasing the trigger motor gearing to neutral.

### Companion App Performance & Input Responsiveness (Issue #65)
- **O2 Optimization**: Enabled `-O2` optimization in `build_app.ps1` for release builds of the Companion app.
- **RAM Backbuffer & Single VRAM Blit**: Re-architected `Scene2D` rendering to perform all pixel drawing, shape rendering, and alpha blending in cached heap system RAM (`ramBackBuffer`). Replaced per-pixel reads from uncached Write-Combined Direct Memory (Type 3) with a single sequential `memcpy` during `SubmitFlip()`, eliminating CPU pipeline stalls and boosting frame rates from 4-5 FPS to a solid 30-60 FPS.
- **FreeType Glyph Cache & Instant Text Measurement**: Implemented per-face character glyph rasterization caching (`CachedGlyph`) in `Scene2D`. Character bitmaps and metrics are cached upon first encounter, reducing subsequent character draws to lightweight memory blits and eliminating redundant FreeType rasterization. Centered text layout now uses `Scene2D::GetTextWidth()` without reloading glyphs each frame.
- **Hardware Input Batching (`scePadRead`)**: Replaced single-state polling (`scePadReadState`) with multi-sample batch reading (`scePadRead` up to 16 samples) in the main interaction loop and setup wizard. All buffered button events are accumulated across the frame interval, ensuring fast button taps (<80 ms) are never dropped.

---

## [v1.2.2-beta15] - Pre-release (2026-11-08)

### DualSense Bluetooth Input Freeze Resolution (Issues #60, #62)
- **Eliminated Feature Report 0x05 Stalling in Orbis Kernel `bthid`**: Removed the synchronous `ioctl(s_bt_fd, 0x8010622FUL)` Feature Report 0x05 query from `bt_driver_poll_step()`. On Orbis OS FW 13.x, requesting Feature Report 0x05 over the L2CAP control channel stalled the interrupt IN endpoint queue in `bthid`, preventing any subsequent input reports (Report `0x01` or `0x31`) from reaching the daemon and leaving the controller completely unresponsive on the "Who is using this controller?" user selection screen.
- **Native Extended Report Switch via Output Report 0x31**: Alligned switching to extended 78-byte Report `0x31` with the proven AnyPad-PS4 reference architecture. The DualSense autonomously switches to Report `0x31` upon receiving the first Output Report `0x31` (`out[41] = 0x02`, `out[44] = 0x02`), eliminating any need for control channel feature report transactions.
- **Pre-Calibrated Nominal IMU Scales**: Standardized motion sensor processing to utilize the nominal DualSense IMU scales pre-initialized in the driver (`gyro_scale = 2000 / 32768 * deg2rad`, `accel_scale = 1 / 8192`), ensuring immediate, drift-free gyroscope and accelerometer responsiveness with zero silicon delay.
- **Input Packet Telemetry**: Added diagnostic logging for the first 5 input reports received per device to track report ID and length, ensuring complete visibility into the Bluetooth stream.

---

## [v1.2.2-beta14] - Pre-release (2026-11-08)

### DualSense Bluetooth Universal Capacity & Safe-Gate (Issues #60, #62)
- **Universal Kernel Link Capacity**: Expanded `controller_capacity` support beyond FW 12.50 to FW 13.02 and FW 13.52, removing the hardcoded FW 12.50 signature check and dynamically discovering kernel `lock` and `unlock` offsets (`s_discovered_lock` / `s_discovered_unlock`).
- **Eliminated DualSense Login Screen Freeze**: Fixed an issue where DualSense controllers on FW 13.02/13.52 would connect and launch the user profile selection screen but stop responding to button inputs, caused by `bthid` dropping 78-byte reports when link capacity was left at 22 bytes.
- **Safe-Gate Invariant for Unmapped Firmwares**: On firmware versions where kernel link capacity cannot be dynamically patched (such as FW 9.00, 9.60, or 11.00), OneFamily strictly suppresses Feature Report 5 and 78-byte output reports. The DualSense operates stably in standard 10-byte Report `0x01` mode, ensuring all buttons, sticks, D-Pad, and PS button remain responsive without Bluetooth L2CAP packet drops.
- **Immediate Pairing Handshake & Output Heartbeat**: Applied link capacity patch immediately upon connection and reconnection, enabling initial handshake reports (`out[41] = 0x02`, `out[44] = 0x02`) to cleanly finish the blue pairing animation across all supported firmwares.

### Controller Remapping Engine Expansion (Issue #63)
- **Raised Maximum Remap Rules to 32**: Doubled `MAX_REMAP_RULES` from 16 to 32 per controller profile in `usb_driver.c`, allowing complex custom controller remapping configurations without truncating rules.
- **Per-Rule Diagnostic Logging**: Added detailed log output for each successfully applied button remap rule loaded from `/data/onefamily/controllers/<VID>_<PID>.ini`.

---

## [v1.2.2-beta13] - Pre-release (2026-11-08)

### Motion Sensors & Gyroscope Fixes (Issue #53)
- **Corrected IMU Sensor Mapping to PS4 ABI**: Fixed a fundamental field inversion in the Orbis OS `ScePadData` layout where angular velocity (gyroscope in rad/s) was being written into the accelerometer field and linear acceleration (in g) was being written into the angular velocity field.
- **Eliminated Uncontrollable Camera Spin / Gyroscope Drift**: Fixed the constant 57.3 deg/s (1.0 rad/s) rotational spin in games that read gyroscope rates, caused by games reading the static 1.0g gravity vector as angular velocity.
- **Neutral Motion Detection in Virtual Pad**: Updated `vpad.c` neutral detection to monitor angular velocity instead of linear acceleration, allowing the virtual pad to properly transition to 60 Hz idle state when resting.

### DualSense Bluetooth Robustness & Diagnostics (Issue #62)
- **Retrocompatible Bluetooth Packet Acceptance**: Enabled processing of Bluetooth DualSense reports when `report[1] == 0x1F` or when Report ID `0x01` / `0x31` is presented directly in `report[2]`, restoring compatibility across different Orbis kernel bluetooth stack states.
- **Support for 9-byte & 10-byte Simple Reports**: Added fallback handling for both 9-byte and 10-byte simple input reports with digital trigger mapping for L2/R2.
- **Rate-Limited Diagnostic Logging**: Added throttling for dropped packets and CRC mismatch diagnostics to facilitate debugging without flooding the daemon log.

---

## [v1.2.2-beta12] - Pre-release (2026-11-08)

### Motion Sensors & Controller Accuracy Fixes (Issue #53)
- **Orientation Quaternion for USB DS4 & Switch Pro**: Implemented real-time complementary orientation filter (`motion_fusion.h`) on USB DualShock 4 and Nintendo Switch Pro controllers, enabling full 3D tilt tracking in games that query the quaternion orientation (e.g. Gravity Rush).
- **Nintendo Switch Pro Multi-Sample IMU Averaging**: Decoded and averaged all valid motion samples in Switch Pro report `0x30` packets, and carried over previous motion samples during `0x21` subcommand replies to eliminate jitter and packet drops.
- **DualSense USB Touchpad Coordinate Scaling**: Aligned vertical capacitive touchpad coordinates from DualSense native resolution (`1920x1080`) to DualShock 4 range (`1920x942`), preventing out-of-bounds Y inputs.

---

## [v1.2.2-beta11] - Pre-release (2026-11-07)

### Controller Compatibility & Gameplay Fixes
- **User Account Selection Screen Restored**: Restored the native PlayStation 4 "Who is using this controller?" profile selection prompt whenever a USB or Bluetooth controller connects, allowing users to freely choose which account to assign the controller to.
- **DualSense Bluetooth Connection Stability**: Resolved an issue where DualSense wireless controllers could disconnect or become unresponsive shortly after connecting on Firmware 9.00 and other firmware versions, and restored full support for connecting up to 4 DualSense controllers simultaneously.
- **Logitech Cordless RumblePad 2 Vibration Stop Fix**: Added the dedicated stop command required by Logitech RumblePad 2 controllers so vibration stops immediately when a game ends a rumble effect.

---

## [v1.2.2-beta10] - Pre-release (2026-11-07)

### Controller Compatibility & Gameplay Fixes
- **User Account Binding & Unresponsive Input Fix**: Fixed an issue where connected controllers (including Bluetooth DualSense and USB PS3 controllers) could register on the console without responding to button presses or allowing user profile selection.
- **Official Nintendo Switch Pro & Third-Party Clones**: Restored reliable USB wake-up for official Nintendo Switch Pro controllers (preventing charging-only mode) while keeping third-party Switch Pro / PS4 multi-mode controllers (such as GXtrust Muta 542) stable without disconnections or stuck inputs.
- **GameSir Controllers Support (Nova 2 Lite & Cyclone 2)**: Fixed 2.4GHz wireless dongle and wired PS4 mode detection on GameSir Nova 2 Lite (preventing false keyboard detection) and resolved continuous vibration issues on GameSir Cyclone 2.
- **Logitech RumblePad 2 Stability**: Resolved self-vibration and USB disconnections on Logitech RumblePad 2 controllers.
- **DualSense Bluetooth Support on Firmware 12.00 - 13.50**: Improved Bluetooth controller registration across newer PlayStation 4 firmware versions and reduced repeated reconnection notifications after idle periods.
- **Motion Sensors & Gyroscope Support**: Added full motion sensor (gyroscope and accelerometer) translation for Nintendo Switch Pro controllers and improved gyroscope accuracy for DualShock 4 and DualSense controllers.
- **USB Headsets & Audio Dongles Coexistence**: Prevented USB audio headsets and wireless dongles (such as SteelSeries Arctis Nova Elite) from being repeatedly scanned by the controller driver.

### New Features
- **Custom Button Remapping for All Controllers**: Added support for custom button remapping via INI profiles (`/data/onefamily/controllers/VVVV_PPPP.ini`) across all supported controllers, including Xbox, Switch Pro, PlayStation, and Generic HID gamepads.

---

## [v1.2.2-beta9] - Pre-release (2026-11-06)

### Bluetooth Controller Support & Pairing
- **DualSense Bluetooth Pairing on FW 11.00 and FW 9.00**: Added native wireless pairing and connection support for DualSense and DualSense Edge controllers over Bluetooth on PlayStation 4 Firmware 11.00 and Firmware 9.00.
- **Enhanced Bluetooth Pairing Engine**: Implemented verified kernel allowlist tables and hardened pattern matching across all supported firmware versions (5.05 - 11.00).

---

## [v1.2.2-beta8] - Pre-release (2026-11-06)

### Controller Compatibility & Hardware Fixes
- **Logitech RumblePad 2 & Legacy Gamepads Native Support (Issue #41)**: Added native support for Logitech RumblePad 2 (`0x046D:0xC218`), Logitech Dual Action (`0x046D:0xC216`), and Logitech F310/F710 DirectInput mode. Adapted endpoint packet sizing (`wMaxPacketSize = 8`) and polling intervals (`bInterval`), implemented hardware quirk protection preventing microcontroller freezes, and aligned force feedback to the `hid-lg2ff` rumble protocol.
- **PSVR Coexistence & Sony USB Bus Scan Optimization (Issue #52)**: Added hardware filtering for non-gamepad Sony USB devices (PSVR headset / processor unit `0x054C:0x09AF`, PlayStation Cameras, and USB audio devices) preventing false Generic HID detection. Fixed bus scan abort logic, allowing PS3 DualShock 3 and other gamepads to connect simultaneously with PSVR hardware plugged in.
- **Official DualShock 4 Protection & Switch Pro Protocol Hardening (Issue #22)**: Hardened Sony manufacturer string detection against partial/truncated USB reads (`iManufacturer`), preventing official wired DualShock 4 controllers from being hijacked. Aligned Nintendo Switch Pro transfer buffers to 64 bytes (`wMaxPacketSize`) and enforced host kernel driver detachment (`p_sceUsbdDetachKernelDriver`) across all claimed controller interfaces.

### Companion App Features
- **Isolated Test Mode in Input Tester Tab**: Added an isolated Test Mode toggled via R3 (Right Stick Click). When active, Player slot switching via L2, R2, and analog sticks is locked, allowing users to freely test analog sticks, triggers, and full-range inputs without switching player tabs.

---

## [v1.2.2-beta7] - Pre-release (2026-11-05)

### Controller Compatibility & Gameplay Fixes
- **ShanWan & Betop Controllers Support**: Fixed connection dropouts and freezes on ShanWan (BSP-G6, ShanWan PS3/PC, Redragon G808) and Betop controllers. Fixed an issue where moving the left analog stick horizontally triggered accidental button presses and locked up the sticks.
- **PlayStation 3 (DualShock 3 / Sixaxis) USB Support**: Restored full wired USB support for original PS3 controllers, resolving the issue where the controller connected but buttons were unresponsive.
- **Wireless 2.4GHz Dongle & Xbox 360 Responsiveness**: Eliminated input lag and stuttering when playing with high-performance 2.4GHz wireless dongles (such as GuliKit KK3 Max 2.4GHz adapter and 8BitDo). Restored proper status LED illumination (Player 1) on Xbox 360 controllers.
- **Stuck Rumble Prevention**: Fixed an issue where the controller could occasionally keep vibrating indefinitely when vibration stopped. Stop commands are now safely repeated to guarantee motors shut off immediately.
- **Switch Pro Stick Direction (Y-Axis)**: Fixed inverted vertical analog stick movement on Nintendo Switch Pro and compatible controllers, ensuring pushing up and down moves in the correct direction.

### Companion App Fixes
- **Player Screen Fix in Input Tester**: Resolved an issue where two active players were displayed simultaneously for a single connected controller. Only active controllers and users are now displayed.
- **Vibration Hardware Test**: Fixed the vibration test feature (Square button) in the Input Tester tab, allowing physical motor testing across all controllers (including Xbox Series X) even when in-game vibration is disabled in general settings.

---

## [v1.2.2-beta6] - Pre-release (2026-11-05)

### Multi-DualSense & Controller Subsystem
- **Multi-DualSense Wireless Bluetooth Support**: Connect up to 4 DualSense controllers simultaneously (Players 1 to 4) over Bluetooth with independent slot binding.
- **DualSense Edge (0x0DF2) Bluetooth Support**: Native registration in kernel Bluetooth driver with optimized slot allocation.
- **Full Sensors, Touchpad & Heartbeat**: Real-time 6-axis gyroscope/accelerometer, 2-point capacitive touchpad coordinate translation, and periodic heartbeat output reports preventing idle sleep.

### USB Driver, Handshakes & Input Lag Fixes
- **Switch Pro Official Handshake & Clone Separation**: Distinguishes official Nintendo Switch Pro from third-party clones using USB string descriptors. Official controllers complete full USB lock with increased 150ms timeout; clones remain in passive mode without crash loops.
- **Zero Input Lag on 1000Hz / 500Hz Controllers**: FIFO hardware drain for high-polling USB controllers (GuliKit KK3 Max, PowerA, Xbox One) without button-state corruption (eliminating sticky buttons).
- **USB Audio Accessory & Headphone Filter**: Top-level application collection validation strictly enforces Gamepad/Joystick collections, ignoring USB headphones/headsets with volume keys (SteelSeries Arctis Nova, Corsair, HyperX).
- **Third-Party PS4 Mode Support**: Native USB translation for GameSir (G7 SE, Cyclone 2, Nova Lite) and third-party DS4 controllers.
- **60 Hz Idle Keepalive & 250 Hz Active Pacing**: Paced idle transmission to 60 Hz (~16.6ms) for frame-perfect input tracking in 60 FPS rhythm and fighting games (*Project DIVA Future Tone*, *Street Fighter*).
- **8BitDo Ultimate 2C Wireless Dongle**: Idle receiver state (controller off) ignored; dongle reboot debounce eliminates user selection screen trap.

### Companion App & In-App Updater
- **Stable-Only In-App Updater**: Companion app queries `/releases/latest` and filters pre-releases, notifying and downloading only official stable releases.
- **Multi-Controller Status & Tester**: Live 4-slot status display with automatic slot focus, battery indicators, and text geometry fixes.
- **System Requirements Clarification**: Minimum requirement documented as **GoldHEN >= 2.4b18.10** for ELF user-service stability and AutoRun support across all exploits (including VueAfterFree on FW 12.50).

---

## [v1.2.2] - Official Maintenance Release (2026-11-03)

### PS4 FW 5.05 - 7.55 Stability & Zero-Panic Kernel Guard
- **Legacy Firmware Kernel Panic Guard (`bt_driver.c`)**: Added explicit firmware boundary check (`s_current_fw_bcd < 0x0900`). On firmwares prior to 9.00 (e.g. FW 5.05, 6.72, 7.xx), the PS4 kernel binary text segment ends at ~4.5 MB (`~0x480000`), well before modern kernel addresses. The daemon cleanly and safely skips DualSense Bluetooth initialization on FW < 9.00 without touching `/dev/bt`, `kqueue`, or invoking Ring 0 allowlist scanning (`0x4E0000 - 0x660000`).
- **Ring 0 Defense-in-Depth (`patch_allowlist`)**: Added immediate kernel-mode validation abort (`args->request->fw_version < 0x0900 -> return EINVAL`) preventing any out-of-bounds kernel memory dereferencing or Trap 12 (#PF) panics.
- **Full USB Controller Support on FW 5.05**: All Xbox (Series X|S, One, 360), Nintendo Switch, Google Stadia, DualShock 3, ShanWan, Betop, 8BitDo, and Generic HID controllers operate flawlessly at full 250 Hz (4 ms) on FW 5.05 and Payload Guest / GoldHEN BinLoader.

### DirectInput & Generic HID Robustness
- **Elimination of Fragile Cancel-on-Circle State Machine (`usb_driver.c`)**: Completely removed `s_awaiting_user_pick`, `execute_picker_cancel_teardown`, and `s_replug_vid`. Physical DS4 controllers hand over full, uninterrupted control to the USB controller. Pressing Circle/B in games, menus, or single-user hot-swaps will never unexpectedly disconnect or unregister the controller.
- **Stale Mode Packet Filter (`generic_hid.c`)**: Added report length validation discarding residual packets from prior controller modes (e.g. 20-byte Xbox packets on an 8-byte DirectInput controller) when switching modes.

### Canonical User Data Path Fallback (`/user/data`)
- **Resilient Logging on FW 5.05 (`log.c`)**: Added automatic fallback to canonical `/user/data/onefamily/onefamily.log` when `/data/onefamily/onefamily.log` cannot be opened (resolving missing log files on systems where `/data` is not symlinked).
- **Configuration & Controller Profile Fallbacks (`config.c`, `generic_hid.c`, `main.c`)**: Added `/user/data/` fallback lookups for `onefamily.ini`, `/user/data/onefamily/controllers/*.ini`, IPC vibration (`onefamily.vibe`), and IPC mapping reload (`onefamily.reload`).

---

## [v1.2.1] - Official Release (2026-11-02)

### Bluetooth DualSense Multi-Firmware Architecture & FW 13.52 Support
- **Pre-verified Static Table for FW 13.52**: Integrated field-tested, native static allowlist table (`static_1352[12]`) enabling 0 ms instant wireless Bluetooth pairing for DualSense and DualSense Edge controllers on PS4 Firmware 13.52 without runtime scanning overhead.
- **Universal VID-First AOB Scanner**: Replaced generic assembly prologue anchors with an ultra-safe, kernel-bounded VID-First clustering scanner (`[0x4E0000, 0x660000)`). Completely eliminates false positives from generic x86-64 stack frames and prevents any risk of Page Faults (`#PF` / Trap 12).
- **Greedy Nearest-Pairing Engine**: Intelligently pairs each Thrustmaster Vendor ID with its companion Product ID located within the same function block, resolving ioctl `register_dualsense` failures and guaranteeing that both VID and PID are patched simultaneously.
- **Dynamic Multi-Firmware Fallback**: Automatic, universal compatibility for all other GoldHEN firmware versions (5.05 up to 11.00+) with automatic caching in Ring 0 for clean restore on shutdown.
- **Discovered Offsets Logging**: Automatically outputs discovered hex offsets and mutex positions to `/data/onefamily/onefamily.log` on newly encountered firmware versions.

### In-App Companion Updater Fix
- **HTTP 302 Large Response Header Support**: Configured `sceHttpSetResponseHeaderMaxSize` to 64 KB and expanded HTTP memory pool to 1 MB, resolving `SCE_HTTP_ERROR_HEADER_SIZE_LIMIT` (`0x80431050`) on GitHub release asset redirects to Azure/AWS S3.
- **Dedicated Diagnostic Logging**: Added persistent `/data/onefamily/updater.log` tracing network status, HTTP headers, redirect hops, and download progress.

---

## [v1.2.0] - Official Release (2026-11-01)

### DualSense (PS5) Bluetooth Wireless & USB Support
- **Ring 0 Kernel Allowlist Patch**: Native integration of the Orbis OS kernel allowlist patch, allowing PlayStation 5 DualSense and DualSense Edge controllers to pair wirelessly over Bluetooth without disabling standard DualShock 4 pads.
- **Zero-Panic Multi-Firmware Architecture**: Verified static table for FW 12.50 protected by 64-bit magic header validation (`0x56415741E5894855UL`) and synchronized `bthid_lock` / `bthid_unlock` mutexes. On unmapped firmwares (such as FW 13.52), gracefully skips Bluetooth without touching unverified kernel memory, guaranteeing 0 panics.
- **64-bit Syscall Architecture (`daemon_sys_call6`)**: Dedicated inline assembly register constraints guaranteeing clean 64-bit pointers and resolving `sys_kevent` `-EFAULT` (-14).
- **FreeBSD `sys_kexec` Argument Mapping (`struct PatchArgs`)**: Correctly maps the FreeBSD kernel `uap` structure in Ring 0 execution.
- **DualSense USB Streaming**: Added Standard HID Handshake (`GET_DESCRIPTOR 0x22`), removed disruptive `SET_IDLE`, aligned output reports strictly to 64 bytes, eliminated destructive EP0 fallbacks, and added early ClearHalt recovery.

### Dual-Slot Virtual Pad & Co-op Support
- **Dual-Slot Architecture**: Simultaneous connection support for two controllers (e.g. DualSense via Bluetooth + Xbox pad over USB).
- **Native User Selection (`sceUserServiceRequestSelectUser`)**: Prompts the official PS4 account picker when a new controller connects, assigning independent user profiles.
- **Seamless Handover & Clean Teardown**: Automatically powers off physical DS4s assigned to the same user slot and handles modal cancellations gracefully.

### Universal Generic HID Rumble
- **3-Tier Universal Rumble System**: Auto-detection, pre-configured INI presets (Logitech, ShanWan, DragonRise, GreenAsia, Betop, 8BitDo), and raw hex directives (`rumble_report = 05 L R 00 00`).
- **Non-Destructive Profile Upgrader**: Injects `[Rumble]` sections into existing user controller profiles without overwriting custom remappings.
- **Heartbeat Rumble Polling**: Reads motor offsets `[3..4]` with 100 ms keep-alive heartbeat.

### Companion App UI & Theme
- **Procedural PS4 XMB Animated Wave Background**: Multi-layered sinusoidal waves with floating particles rendered at solid 60 FPS via L1/L2 zero-stall RAM compositing cache.
- **PlayStation Blue Theme**: Restyled all UI elements, badges, icons, cards, and borders with PlayStation Blue accents (`#0070D1`, `#00A2FF`).
- **Resilient Installer**: Explicitly unlinks destination payload binaries before writing, preventing file lock conflicts.

---

## [v1.1.6] - Hotfix Release (2026-10-29)
- Hotfix maintenance release and stability updates for Xbox controller USB detection.

---

## [v1.0.0] - Initial Release (2026-10-27)

### Architecture & Engine
- **Native PS4 Daemon (`onefamily.bin`):** Transitioned to a freestanding background ELF daemon running at 250 Hz (4 ms loop) with direct system calls, bypassing user-space PRX injection limitations.
- **Virtual DualShock 4 Device:** Emulates an official Type 1 DualShock 4 device (`libScePad`), delivering full system-wide compatibility across the PS4 XMB shell and all games.
- **Kernel & Dynamic Link Resilience:** Dynamic resolution of system libraries (`libSceUsbd.sprx`, `libScePad.sprx`, `libSceMbus.sprx`) without PLT or libc crashes.

### Hardware & Controller Support
- **Multi-Brand Compatibility:** Out-of-the-box support for Xbox 360, Xbox One, Xbox Series X|S, Nintendo Switch, DualShock 3, and DualSense.
- **Rumble / Vibration:** Implemented hardware rumble packets for Xbox GIP and Xbox 360 protocols, including IPC synchronization with the companion app and OS remote setting polling.
- **Dynamic Hotplugging:** Real-time connect and disconnect handling without freezing games or requiring console reboots.

### Companion App (`onefamily_companion.pkg`)
- **1080p 60 FPS Interface:** Custom hardware-rendered UI with PlayStation/Xbox crossover aesthetics.
- **All-in-One Automated Installer:** Automatically extracts the daemon payload to `/data/payloads/onefamily.bin`, initializes `/data/GoldHEN/onefamily.ini`, and registers auto-boot in `/data/GoldHEN/payloads.ini`.
- **Hardware Input Tester:** Live visualization of analog sticks, deadzones, trigger levels, bumper states, and button presses.
- **Stick Drift Auto-Calibration:** 3-second noise analysis routine that recommends and saves the minimal optimal deadzone.
- **Vibration Feedback Tester:** Hardware test sequence for left (heavy) and right (light) motors.
