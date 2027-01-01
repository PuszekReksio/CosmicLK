#!/usr/bin/env bash
# Prepare an Ubuntu (WSL) build environment for CosmicLK (borag / rmx2180).
# Based on .github/workflows/build.yml.
set -euo pipefail

TOOLCHAIN_DIR="${TOOLCHAIN_DIR:-$HOME/gcc-toolchain}"
TOOLCHAIN_COMMIT="e9b2ab0932573a0ca90cad11ab75d9619f19c458"

echo "[1/4] Installing host packages..."
sudo dpkg --add-architecture i386
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
    build-essential \
    bison \
    flex \
    git \
    libncurses5-dev \
    libc6:i386 \
    make \
    openssl \
    perl \
    python2 \
    zlib1g-dev

# The build invokes `python` (Python 2 syntax in scripts/ and make/).
if ! command -v python >/dev/null 2>&1; then
    sudo ln -sf /usr/bin/python2 /usr/local/bin/python
fi

echo "[2/4] Fetching AOSP arm-linux-androideabi-4.9 toolchain..."
if [ ! -d "$TOOLCHAIN_DIR/.git" ]; then
    git clone https://android.googlesource.com/platform/prebuilts/gcc/linux-x86/arm/arm-linux-androideabi-4.9 "$TOOLCHAIN_DIR"
fi
git -C "$TOOLCHAIN_DIR" checkout "$TOOLCHAIN_COMMIT"

echo "[3/4] Making scripts executable..."
cd "$(dirname "$0")/.."
chmod +x scripts/mkimage scripts/sign/SignTool scripts/sign/SignTool_2048
find scripts/ -type f -name '*.sh' -exec chmod +x {} +

echo "[4/4] Checking toolchain..."
"$TOOLCHAIN_DIR/bin/arm-linux-androideabi-gcc" --version | head -1
python --version 2>&1

cat <<EOF

Environment ready. Build with:
  export PYTHON=python2
  TOOLCHAIN_PREFIX=$TOOLCHAIN_DIR/bin/arm-linux-androideabi- make borag

Or simply run:
  ./scripts/build_borag.sh
EOF
