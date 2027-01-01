#!/usr/bin/env bash
# OneFamily Linux build: counterpart of build_daemon.ps1 and build_app.ps1.
#
#   ./build.sh          daemon + Companion App PKG
#   ./build.sh daemon   daemon payload only
#
# Set OO_PS4_TOOLCHAIN to use a toolchain other than tools/PS4Toolchain.
set -euo pipefail

PROJECT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$PROJECT"

TARGET="${1:-all}"
case "$TARGET" in
    all|daemon) ;;
    *) echo "Usage: $0 [all|daemon]" >&2; exit 2 ;;
esac

export OO_PS4_TOOLCHAIN="${OO_PS4_TOOLCHAIN:-$PROJECT/tools/PS4Toolchain}"
TOOLCHAIN="$OO_PS4_TOOLCHAIN"
CONTENT_ID="UP9000-XBOX00001_00-XBOXCONFIGURATOR"

die() { echo "ERROR: $*" >&2; exit 1; }

[ -f "$TOOLCHAIN/link.x" ] || die "toolchain not found in $TOOLCHAIN (run scripts/setup_toolchain.sh)"
REQUIRED=(clang ld.lld python3)
[ "$TARGET" = daemon ] || REQUIRED+=(clang++ dotnet)
for tool in "${REQUIRED[@]}"; do
    command -v "$tool" >/dev/null || die "'$tool' is not installed"
done

COMMON_FLAGS=(
    --target=x86_64-pc-freebsd12-elf
    -fPIC -funwind-tables -c -Wall
    -isysroot "$TOOLCHAIN"
)
LDFLAGS=(-m elf_x86_64 -pie --script "$TOOLCHAIN/link.x" --eh-frame-hdr "-L$TOOLCHAIN/lib")

# compile_all <obj dir> <compiler + flags...> -- <sources...>; fills OBJS in source order
compile_all() {
    local objdir="$1"; shift
    local cmd=() pids=() src obj pid failed=0
    while [ "$1" != "--" ]; do cmd+=("$1"); shift; done
    shift
    mkdir -p "$objdir"
    OBJS=()
    for src in "$@"; do
        obj="$objdir/$(basename "${src%.*}").o"
        OBJS+=("$obj")
        echo "  Compiling $src"
        "${cmd[@]}" -o "$obj" "$src" &
        pids+=("$!")
    done
    for pid in "${pids[@]}"; do wait "$pid" || failed=1; done
    [ "$failed" = 0 ] || die "compilation failed"
}

mkdir -p bin
python3 scripts/generate_version.py

echo "=== Building daemon payload ==="
D=daemon/src
# -mno-red-zone: parts of bt_driver.c and ble_search.c run in Ring 0, where an interrupt overwrites the memory below the stack pointer
compile_all daemon/obj clang "${COMMON_FLAGS[@]}" \
    -fno-delete-null-pointer-checks -mno-red-zone \
    -isystem "$TOOLCHAIN/include" -isystem "$TOOLCHAIN/include/orbis/_types" \
    -Idaemon/include -Iinclude -D__PS4__ -D__ORBIS__ -- \
    $D/daemon_syscalls.c $D/main.c $D/vpad.c $D/usb_driver.c $D/config.c \
    $D/log.c $D/controller_detect.c $D/translator.c $D/generic_hid.c $D/bt_driver.c $D/app_link.c $D/kbm.c $D/ble_search.c $D/usb_pair.c
ld.lld "${LDFLAGS[@]}" -o bin/onefamily.elf "${OBJS[@]}" -lc -lkernel
cp bin/onefamily.elf bin/onefamily.bin
echo "=== Daemon ready: bin/onefamily.bin ==="
[ "$TARGET" = all ] || exit 0

echo "=== Building GoldHEN plugins ==="
mkdir -p plugin/obj
make -s -C plugin/goldhen_sdk OO_PS4_TOOLCHAIN="$TOOLCHAIN" all
for P in onefamily_audio_tap onefamily_dualshock4; do
    clang -D__FINAL__=1 --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -Wall -Wextra \
        -D__USE_PRINTF__ -D_BSD_SOURCE=1 -D__BSD_VISIBLE=1 -D__PS4__=1 -DOO=1 -D__OPENORBIS__=1 \
        -isysroot "$TOOLCHAIN" -isystem "$TOOLCHAIN/include" -isystem "$TOOLCHAIN/include/orbis/_types" \
        -Iplugin/goldhen_sdk/include -Iinclude \
        -c "plugin/$P.c" -o "plugin/obj/$P.o"
    ld.lld -m elf_x86_64 -pie -e _init --script "$TOOLCHAIN/link.x" --eh-frame-hdr \
        -L"$TOOLCHAIN/lib" -Lplugin/goldhen_sdk \
        plugin/goldhen_sdk/build/crtprx.o "plugin/obj/$P.o" \
        -lSceLibcInternal -lGoldHEN_Hook -lkernel -lSceSysmodule \
        -o "bin/$P.elf"
    OO_PS4_TOOLCHAIN="$TOOLCHAIN" "$TOOLCHAIN/bin/linux/create-fself" \
        -in "bin/$P.elf" -out "bin/$P.oelf" \
        --lib "bin/$P.prx" --paid 0x3800000000000011
    echo "=== Plugin ready: bin/$P.prx ==="
done

echo "=== Building Companion App ==="
python3 app/make_sfo_app.py
A=app/src
compile_all app/obj clang++ "${COMMON_FLAGS[@]}" \
    -fno-exceptions -fno-rtti -O2 -DGRAPHICS_USES_FONT \
    -isystem "$TOOLCHAIN/include" -isystem "$TOOLCHAIN/include/c++/v1" \
    -Iapp/src -Iapp/src/common -Iinclude -- \
    $A/main.cpp $A/config_manager.cpp $A/installer.cpp $A/hid_profile.cpp $A/controllers_page.cpp $A/kbm_page.cpp \
    $A/pkg_updater.cpp $A/ps_background.cpp $A/ui.cpp $A/health.cpp $A/connect_page.cpp $A/diagnostics_page.cpp $A/i18n.cpp \
    $A/common/graphics.cpp $A/common/controller.cpp $A/common/png.cpp
mkdir -p app/bin
ld.lld "${LDFLAGS[@]}" "$TOOLCHAIN/lib/crt1.o" "${OBJS[@]}" -o app/bin/app.elf \
    -lc -lkernel -lc++ -lSceVideoOut -lSceSysmodule -lSceFreeType -lScePad \
    -lSceUserService -lSceSystemService -lSceNet -lSceNetCtl -lSceSsl -lSceHttp

# Package from a staging copy so a development build never modifies the tracked
# app/assets/payload/onefamily.bin.
STAGE="$(mktemp -d "$PROJECT/bin/stage.XXXXXX")"
trap 'rm -rf -- "${STAGE:?}"' EXIT
cp -r app/assets app/sce_module app/sce_sys app/pkg.gp4 "$STAGE/"
mkdir -p "$STAGE/assets/payload"
cp bin/onefamily.bin "$STAGE/assets/payload/onefamily.bin"
cp bin/onefamily_audio_tap.prx bin/onefamily_dualshock4.prx "$STAGE/assets/"
"$TOOLCHAIN/bin/linux/create-fself" -in app/bin/app.elf -out app/bin/app.oelf \
    -eboot "$STAGE/eboot.bin" -paid 0x3800000000000011

# The .dll runs on the installed .NET; the bundled Linux binary needs OpenSSL 1.1.
pkgtool() { dotnet --roll-forward LatestMajor "$TOOLCHAIN/bin/windows/PkgTool.Core.dll" "$@"; }
(cd "$STAGE" && pkgtool pkg_build pkg.gp4 .)
VALIDATION="$(pkgtool pkg_validate "$STAGE/$CONTENT_ID.pkg")" || { echo "$VALIDATION"; die "PKG validation failed"; }
echo "$VALIDATION"
if grep -qv '^\[OK\]' <<<"$VALIDATION"; then die "PKG validation failed"; fi
mv "$STAGE/$CONTENT_ID.pkg" bin/onefamily_companion.pkg
echo "=== Package ready: bin/onefamily_companion.pkg ==="
