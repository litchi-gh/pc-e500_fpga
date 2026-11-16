# 共通パス設定。WSL/Ubuntu で `source scripts/env.sh` して使う。

# 既存リポジトリ pc-e500_tools の場所。
# ゴールデンモデル（Emulator/src/native/sc62015.cpp）と解析資料の参照元。
export PCE500_TOOLS="${PCE500_TOOLS:-/mnt/c/Users/m-nak/OneDrive/ドキュメント/Projects/PockeCom_PC-E500}"

# ROM イメージ。リポジトリには置かない。
export PCE500_ROM="${PCE500_ROM:-$PCE500_TOOLS/Emulator/app/rom/PC-E500.rom}"

# Verilator 中間生成物の出力先（/mnt/c は遅いので WSL ローカルへ）
export VL_DIR_BASE="${VL_DIR_BASE:-/tmp/pce500-verilator}"

if [ ! -d "$PCE500_TOOLS" ]; then
    echo "警告: PCE500_TOOLS が見つかりません: $PCE500_TOOLS" >&2
fi
