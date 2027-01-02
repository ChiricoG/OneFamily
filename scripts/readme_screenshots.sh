#!/usr/bin/env bash
# Draws the README screenshots of the Companion App with the real UI code (tests/ui_preview.cpp).
# Needs g++, pkg-config, FreeType, ImageMagick and the toolchain of scripts/setup_toolchain.sh.
# Run it again after a change to the UI or to the version number.
set -euo pipefail
cd "$(dirname "$0")/.."
OUT=assets/screenshots
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# The test uses the longest possible names: show normal ones here
sed -e 's/Player_Name_16ch/Player/g' -e 's/Twin USB Joystick (PS2 dual adapter)/Generic HID Gamepad/' \
    -e 's/0810/2DC8/g; s/0x0001/0x3012/g; s/ADD(xbox, 12)/ADD(xbox, 2)/' \
    -e 's/silent.battery = -1; silent.silent = 1; silent.vibration = false;/silent.battery = 45; silent.charging = false;/' tests/ui_preview.cpp > "$TMP/ui_preview.cpp"
g++ -std=c++14 -O2 -w -DGRAPHICS_USES_FONT '-DAPP_ROOT="app"' -Itests/host -Itests -Iapp/src -Iapp/src/common -Iinclude \
    $(pkg-config --cflags freetype2) -idirafter "${OO_PS4_TOOLCHAIN:-$PWD/tools/PS4Toolchain}/include" \
    app/src/ui.cpp "$TMP/ui_preview.cpp" app/src/ps_background.cpp app/src/config_manager.cpp app/src/hid_profile.cpp \
    app/src/common/graphics.cpp app/src/i18n.cpp -Wl,--wrap=_ZN7Scene2D8DrawTextEPcP11FT_FaceRec_ii5ColorS3_ \
    -Wl,--wrap=_ZN7Scene2D13DrawRectangleEiiii5Color -lfreetype -o "$TMP/preview"
"$TMP/preview" "$TMP"
mkdir "$TMP/it" && "$TMP/preview" "$TMP/it" it

while read -r screen file; do
    convert "$TMP/$screen.ppm" -quality 90 "$OUT/$file.jpg"
done <<'LIST'
wizard_install 03_setup_guide
settings_top 04_settings_tab
tester 05_tester_calibration
extra_xbox 06_buttons
info_uptodate 07_info_tab
pad_dualsense2 08_dualsense_tab
health_not_started 09_not_running
controllers_dualsense 10_controllers
search_running 14_connect_bluetooth
link_done 15_connected
ds4_all_users 11_dualshock4_tab
diagnostics_problems 12_diagnostics
kbm_test 13_mouse_keyboard
choose1 16_dualsense_edge
controllers_joycon3 17_joycon
controllers_empty 19_no_controller
it/settings_top 18_italian
LIST
