# 検証

## 方針

実機で動かないときに原因を目で探すのは難しいので、**C++ のゴールデンモデルとの差分テスト**を中心に置く。
CPU コアは実機に載せる前にシミュレーションだけで完成させ、周辺回路も同じモデルと画素・バイト単位で比べる。

## ゴールデンモデル

別リポジトリ `pc-e500_tools` の `Emulator/src/native/sc62015.cpp` ほか（実機 ROM で BASIC が動作する C++ エミュレータ）。
Verilator のテストベンチに直接リンクして使う。ソースはコピーせず参照する（場所は Makefile の `TOOLS`）。

```text
  同一の初期状態（レジスタ・内部RAM・メモリ像）
            |
   +--------+--------+
   |                 |
 RTL（Verilated）  C++ ゴールデン
   |                 |
   +--------+--------+
            |
   1命令ごとに全状態を比較 → 不一致で即停止し、
   命令バイト列・PC・差分レジスタを出力
```

比較する状態: レジスタ `A, B, BA, I, X, Y, U, S, PC, F`、内部 RAM 00h–FFh 全域、外部メモリ（テスト用 32KB の窓）、
消費サイクル数、fault / halt / off。

RTL は Verilator の `--public-flat-rw` でビルドし、テストベンチから内部レジスタと内部 RAM を直接読み書きする
（RTL にデバッグ用のポートを足さない）。

## CPU のテスト

| 層 | 内容 | テストベンチ |
|---|---|---|
| 1. 命令単位の差分 | ランダムな初期状態と命令列を生成し、1 命令ずつ比較。全 256 オペコード、PRE 修飾を含む | `sim/cpu/diff` |
| 2. 実 ROM ブート | 実 ROM をリセットベクタから走らせ、命令単位で比較。LCD の画素も比較 | `sim/cpu/boot` |
| 3. SoC 全体 | CPU・メモリバス・LCD・タイマで実 ROM を起動し、画面を画素比較 | `sim/soc` |

到達点: 全 256 命令で差分テスト 15 万件一致、実 ROM 100 万命令で不一致 0。

### negative control

「不一致 0 件」が、本当に一致しているのか比較器が何も見ていないのかを区別するため、わざと誤りを入れる試験を持つ。

- `sim/cpu/diff` の `--selftest`: 既知の誤り（レジスタ / 内部 RAM / メモリ / サイクル数 / fault）を注入し、
  すべて検出できることと、誤りが無ければ検出ゼロであることを確かめる
- `--negative`: RTL が fault を返すオペコードだけを流し、全件が不一致になることを確かめる
- 割込みなど「起きなければ何も壊れない」ものは、受け付けた回数を数えて 0 なら失敗にする（「一度も起きずに一致」を防ぐ）

### 比較から外しているもの

内部 RAM のうち周辺回路が書くレジスタは CPU 単体の比較から外し、周辺回路の試験で個別に確かめる。

| アドレス | 名前 | 誰が書くか |
|---|---|---|
| F2 | KI | キー入力 |
| F5 | EIL | E-port 入力下位。bit7 を CE-140F の ACK が上書き |
| F6 | EIH | E-port 入力上位。上位 4bit を CE-140F の信号線が上書き |
| F8 / F9 | USR / RXD | SIO（参照エミュレータに無いので、ただの記憶として扱う） |
| FC | ISR | 割込み要因。タイマが立てる |
| FF | SSR | システム状態。bit3 をキー走査が操作 |

BCD のブロック演算（DADL / DSBL）は I を 1〜16 に制限し、走査が内部 RAM を 1 周しないようにする。
1 周すると周辺回路が書き換える F5 / F6 を読み直し、ゴールデンモデルとの比較が成り立たないため。

## 周辺と実機の最上位

`sim/hw` は実機の中身（`pce500_core` から下）をまるごと動かす。microSD のモデルには ROM から作った
FAT32 イメージを入れ（`sim/hw/mkcard.sh`、`tools/fatimg`）、UART からキーを打ち、同じ操作を参照エミュレータにも与えて比べる。

| 試験 | 内容 | 詳細 |
|---|---|---|
| `sim/hw` `make run` | SD → SDRAM → CPU → 表示の起動。SDRAM の ROM と起動画面 | [FIRMWARE.md](FIRMWARE.md) |
| `sim/hw` `make run-key` | 起動 → メニュー → MATRIX → BASIC → 入力 → RUN / PRO の全画面とインジケータ | [DISPLAY.md](DISPLAY.md) |
| `sim/hw` `make run-beep` | ROM が書くブザーのモードと区間のステート数 | [BEEP.md](BEEP.md) |
| `sim/hw` `make run-ce140f` / `run-load` | X: ドライブへの SAVE / LOAD、保存ファイルの中身 | [CE140F.md](CE140F.md) |
| `sim/hw` `make run-ramsave` / `run-mem` | RAM の保存と復元、内蔵 RAM・RAM カードの容量 | [FIRMWARE.md](FIRMWARE.md) |
| `sim/hw` `make run-com` | COM:（SIO）と RP2040 とのリンク、USB キーボードの報告 | [SERIAL.md](SERIAL.md) |
| `sim/lcd` | LCD コントローラ | [DISPLAY.md](DISPLAY.md) |
| `sim/indicators` `sim/oled` | インジケータ、OLED ドライバ | [DISPLAY.md](DISPLAY.md) |
| `sim/beep` | ブザー単体、ROM の鳴らし方の記録（`make trace`） | [BEEP.md](BEEP.md) |
| `sim/hid` | USB HID → キー行列の対応表 | [USB_KEYMAP.md](USB_KEYMAP.md) |
| `sim/fwmenu` | メンテナンスメニュー、設定の保存と復元 | [FIRMWARE.md](FIRMWARE.md) |
| `sim/sdram` | SDRAM コントローラ | |
| `sim/serial` `sim/uart` | シリアル入力、UART | |

### シリアル入力のキーの押し方

端末から来た 1 文字を、押し 60ms・離し 40ms でキー行列に渡す（約 10 文字/秒）。SHIFT 付きの記号は SHIFT を 40ms 先に押す。
ROM はサブタイマ（64Hz = 15.6ms）ごとにキーを見るので、押しも離しも 2 周期ぶん以上要る。
値はゴールデンモデルで境界を測って決めた。

| 押し | 離し | 結果 |
|---|---|---|
| 10〜30ms | - | 届かない |
| 40ms | 20ms | 次のキーが落ちる |
| 40ms | 40ms | 連続して打てる |
| 60ms | 40ms | 採用 |

F1 や BASIC のように画面を作り直すキーの後は、ROM が落ち着くまで 1 秒ほど入力が落ちる（実機と同じ）。試験側で待つ。

## 実行

WSL の Ubuntu で、各テストベンチのフォルダに入って `make run`。

```bash
cd sim/cpu/diff && make run                             # golden 対 golden + --selftest
make rtl                                                # --negative + golden 対 RTL
cd ../../hw && make run-key TEXT=111                    # 実機と同じ RTL で起動し、UART からキーを打つ
make run-beep BEEP_TEXT="BEEP 1,100,20"                 # BEEP を実行し、ブザーの動きを比べる
```

ゴールデンモデルを使う試験は `TOOLS=/path/to/pc-e500_tools` が要る。

## 合否

各テストベンチは最後に `... PASS` / `... FAIL` を出す。シミュレーションで参照と一致しても、
実機での確認とは区別して記録する（各文書の「実機での確認」）。
