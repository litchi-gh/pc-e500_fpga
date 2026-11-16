# 開発環境

## 構成

| 用途 | ツール | 動く場所 |
|---|---|---|
| 論理合成・配置配線・ビットストリーム | Gowin EDA 1.9.11.03 Education | Windows（`C:\Gowin`） |
| 書き込み | openFPGALoader（MSYS2）+ WinUSB | Windows（`C:\msys64\ucrt64\bin`） |
| シミュレーション・差分テスト | Verilator 5.x + g++ + make | WSL2 / Ubuntu |
| 周辺用 RISC-V のファームウェア | riscv64-unknown-elf-gcc | WSL2 / Ubuntu |
| RP2040 のファームウェア | Arm GNU Toolchain + CMake + pico-sdk 2.1.1 | WSL2 / Ubuntu（[SERIAL.md](SERIAL.md)） |
| 補助スクリプト | Python 3 | どちらでも |

リポジトリは Windows 側の `C:\fpga\pc-e500_fpga` に置き、WSL からは `/mnt/c/fpga/pc-e500_fpga` として同じ実体を触る。
`/mnt/c` はファイル I/O が遅いので、Verilator の中間生成物は WSL 側のディスク（`/tmp/pce500-*`）に出す（`sim/*/Makefile` の `OUT`）。

シミュレーションの多くは、別リポジトリ `pc-e500_tools` の C++ エミュレータと ROM をゴールデンモデルとして使う。
場所は `scripts/env.sh` の `PCE500_TOOLS`、または各 Makefile の `TOOLS` で指定する。

## 1. WSL2 + Ubuntu

PowerShell を管理者権限で開いて実行する。

```powershell
wsl --install -d Ubuntu
```

仮想化が無効だと失敗する。その場合は BIOS/UEFI で Intel VT-x / AMD-V と、Windows の機能「仮想マシン プラットフォーム」を有効にする。

Ubuntu のシェルで:

```bash
sudo apt update
sudo apt install -y verilator build-essential git gtkwave python3 python3-pip gcc-riscv64-unknown-elf
verilator --version
```

## 2. Gowin EDA

`C:\Gowin\Gowin_V1.9.11.03_Education_x64\IDE\bin\gw_ide.exe`

- Education 版はライセンスファイル不要。デバイスに **GW2AR-LV18QN88C8/I7**（Tang Nano 20K）を選べること
- 合成はコマンドライン（下記）で行う。デバイス定義は `scripts/pce500_hw.tcl` にあり、ソースと制約は `rtl/` `constr/` を直接参照する。
  Gowin のプロジェクトフォルダへソースをコピーしない

## 3. 書き込み（openFPGALoader + WinUSB）

Tang Nano 20K の JTAG は BL616 による FT2232 のエミュレーションで、Gowin Programmer（`programmer_cli`）では
SRAM への書き込みが固まる。openFPGALoader を使う。

1. MSYS2 を入れ、MSYS2 のシェルで `pacman -S mingw-w64-ucrt-x86_64-openFPGALoader`
2. JTAG 側のドライバを WinUSB にする
   1. [Zadig](https://zadig.akeo.ie/)（2.9 で確認）を管理者として実行
   2. **Options → List All Devices** にチェック
   3. **`USB Serial Converter A`**（Interface 0）を選ぶ。**B（Interface 1）は触らない**（UART の COM ポートが消える）
   4. ドライバを **WinUSB** にして **Replace Driver**
3. 確認: `scripts\detect_ofl.cmd` で `GW2A(R)-18(C)` が見えること

`scripts\*.cmd` は `C:\msys64\ucrt64\bin\openFPGALoader.exe` を呼ぶ。

## 4. ビルドと書き込み

```powershell
scripts\build.cmd pce500_hw                           # 合成〜配置配線〜ビットストリーム → build\impl\pnr\pce500_hw.fs
scripts\prog_ofl.cmd build\impl\pnr\pce500_hw.fs      # SRAM へ書き込み（電源を切ると消える。数秒）
scripts\prog_flash.cmd build\impl\pnr\pce500_hw.fs    # Flash へ書き込み（電源を切っても残る。1 分ほど）
```

`build.cmd` は `scripts/pce500_hw.tcl`（実機の最上位 `rtl/pce500_hw.v`）を `gw_sh` で実行する。
周辺用 RISC-V のファームウェア（`fw/fw_ram_b*.hex`）はビットストリームに焼き込まれるので、
`fw/` を変えたときは先に WSL で `make -C fw` を実行する。

## 5. 導通確認

WSL で、ゴールデンモデルを使わない単体試験を動かす:

```bash
cd sim/uart && make run
```

`PASS` が出れば Verilator・g++・make の導通確認完了。

## つまずきどころ

- **`.cmd` は ASCII のみで書く。** cmd.exe はバッチファイルを CP932 として読むため、UTF-8 の日本語が化けて
  「内部コマンドまたは外部コマンドとして認識されていません」になる
- **`/mnt/c` 上のファイルは make が更新を取りこぼすことがある。** 結果がおかしいときは
  `make clean && make` か、対象ファイルを `touch` してから作り直す
- JTAG ケーブルは 1 つのプロセスが排他的に掴む。書き込みは 1 つのコンソールから順に実行する。
  固まったときは USB を挿し直す
- Gowin Programmer を使う場合、チャネル A に FTDI の VCP ドライバが割り当たっていると固まる。
  また環境変数 `PYTHONHOME` / `PYTHONPATH` があると内蔵 Python の初期化に失敗する
