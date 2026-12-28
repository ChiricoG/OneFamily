#!/usr/bin/env bash
# Installs the pinned OpenOrbis PS4 Toolchain into tools/PS4Toolchain (Linux x86_64).
# Host packages needed by build.sh (Ubuntu/Debian):
#   apt-get install clang lld python3 curl dotnet-runtime-8.0
set -euo pipefail

VERSION="v0.5.4"
ARCHIVE="toolchain-llvm-18.tar.gz"
SHA256="3c7cd5bb593ca74fa1c13fd59f3938dc0fc07985167f7275063019e63abe4526"
URL="https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases/download/$VERSION/$ARCHIVE"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST="$ROOT/tools/PS4Toolchain"

if [ -e "$DEST" ]; then
    echo "Toolchain already present in $DEST (remove that directory to reinstall)"
    exit 0
fi

mkdir -p "$ROOT/tools"
TMP="$(mktemp -d "$ROOT/tools/.download.XXXXXX")"
trap 'rm -rf -- "${TMP:?}"' EXIT

echo "=== Downloading OpenOrbis PS4 Toolchain $VERSION (~150 MB) ==="
curl -fL --retry 3 -o "$TMP/$ARCHIVE" "$URL"
echo "$SHA256  $TMP/$ARCHIVE" | sha256sum -c -

tar -xzf "$TMP/$ARCHIVE" -C "$TMP" --no-same-owner
mv "$TMP/OpenOrbis/PS4Toolchain" "$DEST"
echo "=== Toolchain ready in $DEST ==="
