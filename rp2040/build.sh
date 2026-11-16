#!/bin/sh
# RP2040 のファームウェアを作る（WSL）。出力: rp2040/pce500_rp2040.uf2（リポジトリに入れておく）
#   必要なもの（sudo なしで ~/rp2040 に置ける。docs/SERIAL.md）
#     Arm GNU Toolchain（arm-none-eabi）、CMake 3.13 以上、pico-sdk 2.1.1（lib/tinyusb 込み）
#   置き場所は環境変数で変えられる
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
RP=${RP2040_TOOLS:-$HOME/rp2040}
export PICO_SDK_PATH=${PICO_SDK_PATH:-$RP/pico-sdk}
export PICO_TOOLCHAIN_PATH=${PICO_TOOLCHAIN_PATH:-$RP/arm-gnu-toolchain-14.2.rel1-x86_64-arm-none-eabi}
CMAKE=${CMAKE:-$(command -v cmake || echo "$RP/cmake-3.31.6-linux-x86_64/bin/cmake")}
OUT=${OUT:-/tmp/pce500-rp2040}
# pico-sdk 2.1.1 の pioasm（ホストで作る道具）は GCC 15 だと <cstdint> が足りずに通らない
export CXXFLAGS="${CXXFLAGS:-} -include cstdint"

"$CMAKE" -S "$HERE" -B "$OUT" -DPICO_SDK_PATH="$PICO_SDK_PATH" \
    -DCMAKE_BUILD_TYPE=Release
"$CMAKE" --build "$OUT" -j"$(nproc)"
cp "$OUT/pce500_rp2040.uf2" "$HERE/"
ls -l "$HERE/pce500_rp2040.uf2"
