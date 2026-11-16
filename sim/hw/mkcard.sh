#!/bin/sh
# ROM から FAT32 のカードイメージを作る（sim/hw の試験用）。
#   mkcard.sh <fatimg> <ROM> <出力>
# ROM の大きさで名前を決める（384KB なら PC-E650.ROM、それ以外は PC-E500.ROM）。
set -e
FATIMG=$1; ROM=$2; OUT=$3
SIZE=$(stat -c %s "$ROM")
case $SIZE in
    393216|393232) NAME=PC-E650.ROM ;;
    *)             NAME=PC-E500.ROM ;;
esac
"$FATIMG" mk "$OUT" 64 fat32 >/dev/null
"$FATIMG" put "$OUT" "$ROM" "$NAME"
"$FATIMG" mkdir "$OUT" CE140F
echo "$OUT: $NAME ($SIZE bytes)"
