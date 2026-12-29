#!/usr/bin/env bash
# Build the borag (Motorola Moto E22) LK image with the AOSP 4.9 toolchain.
set -euo pipefail

TOOLCHAIN_DIR="${TOOLCHAIN_DIR:-$HOME/gcc-toolchain}"
PROJECT="${1:-borag}"
PREFIX="$TOOLCHAIN_DIR/bin/arm-linux-androideabi-"

cd "$(dirname "$0")/.."
chmod +x scripts/mkimage scripts/sign/SignTool scripts/sign/SignTool_2048
find scripts/ -type f -name '*.sh' -exec chmod +x {} +

export python=python2
export PYTHON=python2

echo "Building $PROJECT with $PREFIX ..."
TOOLCHAIN_PREFIX="$PREFIX" make "$PROJECT" NOVALK_DEBUG="${NOVALK_DEBUG:-0}" || {
    echo "WARNING: make reported errors (see output above)." >&2
}

if [ -f "build-$PROJECT/lk-bin.img" ]; then
    echo "OK: build-$PROJECT/lk-bin.img"
    ls -lh "build-$PROJECT/"lk*.img
else
    echo "ERROR: build-$PROJECT/lk-bin.img was not produced." >&2
    exit 1
fi

if [ "$PROJECT" = "borag" ]; then
    grep -a -q "borag: dtb idx = 0" "build-$PROJECT/lk-bin.img" \
        && echo "OK: borag DTB index patch present"
fi
