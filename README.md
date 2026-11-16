# PC-E500 on Tang Nano 20K

SHARP のポケットコンピュータ PC-E500 シリーズ（CPU: SC62015 / ESR-L）を
Sipeed Tang Nano 20K（Gowin GW2AR-18）上に FPGA で実装するプロジェクト。
実機の ROM をそのまま走らせ、BASIC を対話操作できる。

**開発は終了している。** 本リポジトリは最終状態のスナップショットとして残す。

<p>
  <img src="docs/images/oled_main_menu.jpg" alt="OLED に PC-E500 の MAIN MENU が表示されている様子（圧電ブザーと Tang Nano 20K を配線）" height="360">
  <img src="docs/images/tang_nano_20k.jpg" alt="Tang Nano 20K に OLED・RP2040-Zero・ブザーの線をつないだところ" height="360">
</p>

- CPU: SC62015 を Verilog で一から実装。全 256 命令がゴールデンモデル（C++ エミュレータ）と一致
- 表示: 3.12" OLED SSD1322（256x64、4 線 SPI）
- 入力: PC のシリアル端末から打てる。USB キーボード（低速・フルスピード）は RP2040-Zero 経由
- シリアル: PC-E500 の COM:（15 ピンのシリアルポート）を、RP2040-Zero 経由で PC の USB シリアルにする（`SAVE "COM:"` など）
- 音: 実機と同じ圧電ブザーを 2 本のピンで逆相に駆動
- ROM: microSD（FAT32）の `PC-E500.ROM` を内蔵 SDRAM（64Mbit）へ読み込んで実行。PC-E500 / PC-E650 対応
- ディスク: CE-140F を演じ、microSD の `CE140F` フォルダを `X:` ドライブにする（SAVE / LOAD / FILES / OPEN など）
- 周辺用に小さな RISC-V（PicoRV32）を内蔵し、FAT と CE-140F はそのファームウェアが受け持つ
- メモリの保存: OFF にするたびに内蔵 RAM を microSD（`PC-E500.RAM`）に保存し、次の起動で戻す
- メモリの増設と RAM カード: microSD の `CONFIG.TXT` で内蔵 RAM（8〜256KB）と RAM カード（8〜256KB）を選べる

**ROM イメージは本リポジトリに含めません。** 実機から吸い出したものを
各自で用意してください（[rom/README.md](rom/README.md)）。

## 最終状態

実機で確認した構成は **Tang Nano 20K + OLED + RP2040-Zero**。

| 項目 | 状態 |
|---|---|
| SC62015 CPU コア | 完了。全 256 命令で差分テスト 15 万件一致、実 ROM 100 万命令で不一致 0 |
| microSD（FAT32）→ SDRAM → CPU の起動 | 実機で動作（PC-E500）。PC-E650 はシミュレーションで動作（[docs/FIRMWARE.md](docs/FIRMWARE.md)） |
| OLED（SSD1322）出力 | 実機で動作。左端 16 ドットに液晶のインジケータ（RUN / PRO / 2ndF など）を描く |
| シリアル経由のキー入力 | 実機で動作 |
| USB キーボード・COM:（RP2040-Zero 経由） | USB キーボードは実機で動作。`SAVE "COM:"` / `LOAD "COM:"` はシミュレーション確認済み、実機転送は未確認（[docs/SERIAL.md](docs/SERIAL.md)） |
| 割込み・タイマ（2Hz / 64Hz） | 動作 |
| BEEP（圧電ブザー） | 実機で動作（[docs/BEEP.md](docs/BEEP.md)） |
| 本物のキーボード（595 / 165 の行列） | RTL 実装済み。未接続での回帰試験まで確認。実機試験は未実施（[docs/KEYBOARD.md](docs/KEYBOARD.md)） |
| CE-140F 互換（microSD への SAVE / LOAD） | 実機で SAVE → LOAD、ASCII の LOAD（0x1A 付きのテキスト）、12KB の機械語の LOAD M を確認（Heavy Metal Mini が動いた）（[docs/CE140F.md](docs/CE140F.md)） |
| 内蔵 RAM の保存・復元 | 実機で動作。OFF で保存 → 電源断 → 起動で復元（[docs/FIRMWARE.md](docs/FIRMWARE.md)） |
| メンテナンスメニュー（F11。OLED と Tera Term に表示） | 実機で動作 |
| 内蔵 RAM の増設（8〜256KB）・RAM カード（8〜256KB） | 実機で動作（[docs/FIRMWARE.md](docs/FIRMWARE.md)） |
| CPU の速度倍率（x1 / x2 / x4） | 実機で動作 |

## 必要なもの

| 部品 | 備考 |
|---|---|
| Sipeed Tang Nano 20K | 本体 |
| microSD カード | FAT16 / FAT32。ROM をファイルとしてルートへコピーする |
| 3.12" OLED SSD1322 256x64（16 ピン） | 任意。3.3V ロジック・4 線 SPI に設定できる品 |
| RP2040-Zero + ショットキーダイオード | 任意。PC との COM:（USB シリアル）と USB キーボード。USB-C に挿した相手で使い分ける（[docs/SERIAL.md](docs/SERIAL.md)） |
| 圧電サウンダ（発振回路なし）+ 100Ω x2 | 任意。BEEP 用 |
| 74HC595 x2 + 74HC165 + タクトスイッチ 90 個 + ダイオード 12 本 + 47kΩ x8 | 任意。本物のキーボード用（[docs/KEYBOARD.md](docs/KEYBOARD.md)） |

## 接続

![Tang Nano 20K と外付け部品の配線図](docs/images/wiring.svg)

| 相手 | 相手のピン | 向き | FPGA ピン | ヘッダ | 信号名 |
|---|---|---|---|---|---|
| OLED | 4 D0/CLK | ← | 25 | J6-10 | `oled_sclk` |
| OLED | 5 D1/DIN | ← | 26 | J6-11 | `oled_sdin` |
| OLED | 14 D/C# | ← | 27 | J6-8 | `oled_dc` |
| OLED | 16 CS# | ← | 28 | J6-9 | `oled_cs_n` |
| OLED | 15 RES# | ← | 29 | J6-12 | `oled_res_n` |
| OLED | 1 VSS / 2 VCC_IN | | GND / 5V | J5-2 / J5-1 | 電源 |
| OLED | 7〜13 | | GND | | 6 番（D2）は開放、3 番は NC |
| RP2040-Zero | GP0（UART TX） | → | 31 | J6-14 | `link_rx`（1Mbps） |
| RP2040-Zero | GP1（UART RX） | ← | 42 | J5-5 | `link_tx`（1Mbps） |
| RP2040-Zero | 5V（VSYS） | | 5V | J5-1 | ショットキーダイオードを通す（アノードが Tang Nano 側） |
| RP2040-Zero | GND | | GND | J5-2 | |
| ブザー | 端子 1 | ← | 75 | J6-3 | `beep_p`（100Ω を直列） |
| ブザー | 端子 2 | ← | 76 | J5-3 | `beep_n`（100Ω を直列、逆相） |
| キーボード | 595#1 SER(14) | ← | 73 | J6-1 | `kbd_ser` |
| キーボード | 595 SRCLK(11)・165 CLK(2) | ← | 74 | J6-2 | `kbd_clk` |
| キーボード | 595 RCLK(12)・165 SH/LD(1) | ← | 77 | J6-5 | `kbd_lat` |
| キーボード | 165 QH(9) | → | 30 | J6-13 | `kbd_qh` |
| キーボード | VCC / GND | | 3.3V / GND | J6-19 / J6-20 | **3.3V で給電する**（5V だと FPGA に 5V が入る） |
| シリアル端末 | — | | 基板の USB-C | | BL616 の USB シリアル（配線不要） |

向きは FPGA から見て「←」が出力、「→」が入力。外付けの部品は無くても動く
（`link_rx` はプルアップ、`kbd_qh` はプルダウン）。ピンの正本は `constr/pce500_hw.cst`、
ヘッダの他の使い道は [docs/BOARD.md](docs/BOARD.md)。

OLED の CLK と DIN を取り違えると、画面は黒いままで何も出ない。

## 開発環境

| 用途 | ツール |
|---|---|
| 合成・配置配線 | Gowin EDA 1.9.11.03 Education（Windows、`C:\Gowin`） |
| 書き込み | openFPGALoader + WinUSB（Gowin Programmer は SRAM 書き込みで固まる） |
| シミュレーション | Verilator 5.x + g++ + make（WSL2 / Ubuntu） |
| RP2040 のファームウェア | Arm GNU Toolchain + CMake + pico-sdk 2.1.1（WSL。[docs/SERIAL.md](docs/SERIAL.md)） |
| 補助スクリプト | Python 3 |

導入手順とつまずきどころは [docs/TOOLCHAIN.md](docs/TOOLCHAIN.md)。

## 実機で動かす

1. microSD を **FAT32** でフォーマットする（FAT16 でもよい）
2. 自分で吸い出した ROM をルートに置く
   - PC-E500 なら `PC-E500.ROM`（256KB）、PC-E650 なら `PC-E650.ROM`（384KB）
   - 先頭に 16 バイトのヘッダが付いたもの（+16 バイト）でもよい
3. CE-140F（`X:` ドライブ）で使うファイルは `CE140F` フォルダに置く（無ければ起動時に作られる）
   - 内蔵 RAM は OFF（Ctrl-O など）のたびにルートの `PC-E500.RAM`（PC-E650 は `PC-E650.RAM`）へ
     保存され、次の起動で戻る。RAM カードは `RAMCARD.RAM`。
     USB を抜く前に Ctrl-O で切っておくと最後の状態が残る。消したいときはそのファイルを消す
4. メモリを増やす・RAM カードを挿すときは、ルートに `CONFIG.TXT` を置く（無ければ実機と同じ標準の容量）。
   Tera Term の **F11** で開くメンテナンスメニュー（下の「メンテナンスメニュー」）からも変えられる

   ```
   RAM=128     # 内蔵 RAM（KB）。PC-E500: 8/16/32/64/128/256（標準 32）
               #               PC-E650: 64/128/256（標準 64）
   CARD=64     # RAM カード（KB）。0（無し、標準）/8/16/32/64/128/256
   BRIGHT=7    # OLED の明るさ 0〜15（標準 7）
   SPEED=1     # CPU の速さ 1 / 2 / 4 倍（標準 1）
   KEYBOARD=JP # USB キーボード配列 JP / US（標準 JP）
   ```

   文字コードは問わない（UTF-8・BOM 付き UTF-8・Shift_JIS のどれでもよい。改行も CRLF / LF どちらでも）。
   読むのは英数字だけで、`#` から行末はコメント。大文字小文字・空白は問わない。

   容量を変えると保存ファイルと大きさが合わなくなるので、内蔵 RAM・カードとも空で始まる
   （前のファイルは次に保存するとき上書きされる）。空のときは ROM が `NEW CARD`
   （日本語 ROM では `アタラシイ カードデス`）と出すので **F1**（PF1）を押して初期化する。
   内蔵 RAM とカードの両方が空なら 2 回出る。128KB 以上では初期化に数秒かかる
5. ビットストリームを合成して書き込む

```
scripts\build.cmd pce500_hw
scripts\prog_ofl.cmd build\impl\pnr\pce500_hw.fs
```

書き込みには 2 通りある。

| 方法 | 持続 | 速さ | 用途 |
|---|---|---|---|
| `scripts\prog_ofl.cmd <fs>` | 電源を切ると消える | 数秒 | 試すとき |
| `scripts\prog_flash.cmd <fs>` | 電源を切っても残る | 1 分ほど | 単体で動かすとき |

Flash に書いておけば、PC を繋がなくても電源だけで起動する。

カードを入れて電源を入れると、周辺用 RISC-V が SD の初期化 → FAT のマウント →
ROM ファイルの読み込みを行い、SC62015 を走らせる（約 2 秒）。機種は ROM ファイルの名前で決まる。
経過と失敗の理由は UART（キー入力と同じ COM ポート、115200bps）に出る。

### LED（負論理、左から）

2〜4 は短い出来事でも 200ms 点灯させる。

| LED | 意味 |
|---|---|
| 1 | 動作中の点滅（heartbeat） |
| 2 | シリアルで 1 文字受信した、または RP2040 から USB キーボードの報告が届いた |
| 3 | 31 番（RP2040 からの入力）が L になった、または受信した文字をキーとして押している |
| 4 | 31 番から UART を 1 バイト受信した、またはそのキーが CPU の走査中の列で検出された |
| 5 | 異常（CPU の未実装命令 / カードのヘッダ不正 / SD エラー / 入力 FIFO あふれ） |
| 6 | ROM の読み込み完了（ここで CPU が走り出す） |

## メンテナンスメニュー

Tera Term の **F11**（本物のキーボードならメニューボタン）で開く。F10 でも開くが、Tera Term は F10 を Windows のメニュー操作に取られることがある。OLED と Tera Term の両方に同じ内容が出る。

| 項目 | 内容 |
|---|---|
| OLED brightness | OLED の明るさ 0〜15（その場で変わる） |
| CPU speed | CPU の速さ x1 / x2 / x4（その場で変わる。x4 は BASIC で約 3.8 倍。時計・自動電源断は変わらない。BEEP は高く短くなる。CE-140F の転送中は自動で x1） |
| USB keyboard | USB キーボード配列 US / JP109（標準 JP109）。その場で反映し、保存すると次回起動で復元 |
| Internal RAM | 内蔵 RAM の容量（PC-E500: 8〜256KB、PC-E650: 64〜256KB） |
| RAM card | RAM カードの容量（none / 8〜256KB） |
| Save and exit / Save and restart | `CONFIG.TXT` に保存して戻る。容量を変えたときは、いまの RAM を保存してから新しい容量で起動し直す（容量が変わった方は空から始まり、ROM の NEW CARD に PF1） |
| Exit without saving | 保存せずに戻る（明るさも元に戻る） |

操作は ↑↓ で項目、←→ で値、ENTER で決定。保存せずに戻るのは Esc・F11・q（Tera Term）、ON/BRK・C·CE・メニューボタン（本体）。
メニューを開いている間、キーはポケコンに届かない（ポケコンは動いたまま。CE-140F の応答は止まる）。
`CONFIG.TXT` はメニューが書き直すので、手で書いたコメントは残らない。

## キーを打つ

入口は 2 つあり、同時に使える。

**PC のターミナルから**（配線不要）: 基板の USB シリアル（COM ポート）を
**115200bps / 8N1 / フロー制御なし** で開いて打つ。

| 打つもの | 機械のキー |
|---|---|
| 英数字・記号 | 刻印どおり（SHIFT が要る記号は SHIFT を先に押してから押す） |
| `^` | ^（べき乗） |
| Enter / BS / DEL | ENTER / BS / DEL |
| 矢印キー | 上下左右 |
| F1〜F5 | F1〜F5 |
| F6 / F7 / F8 / F9 | MENU / BASIC / 2ndF / カナ |
| Insert / Home / Delete | INS / **↕（メニューの切り替え。MENU の上のキー）** / DEL |
| Esc（単独）・Ctrl-C | **ON/BRK**（電源 ON・中断） |
| Ctrl-B / Ctrl-N / Ctrl-F | BASIC / MENU / 2ndF |
| Ctrl-L / Ctrl-K | CAPS / カナ |
| **Ctrl-O** | **OFF**（電源を切る） |
| **Ctrl-R** | **RESET** ボタン（SC62015 だけリセット。内蔵 RAM・カードは残る） |
| **F12**・Alt+Ctrl-R | **ALL RESET**（ON を押したまま RESET。ROM が全部消すか Y/N で聞く） |
| PageUp / PageDown | OLED を明るく / 暗く（16 段階。Ctrl+↑↓ を送る端末ならそれでも可。Tera Term は Ctrl+↑↓ をスクロールに使う） |
| **F11**（F10 も可） | **メンテナンスメニュー**を開く・閉じる |

本体だけにあるキーは **Alt + 文字**（端末は `ESC` + 文字を送る。大文字小文字は問わない）。

| Alt + | キー | Alt + | キー | Alt + | キー | Alt + | キー |
|---|---|---|---|---|---|---|---|
| S | SIN | C | COS | T | TAN | N | LN |
| G | LOG | Q | √ | 2 | x² | I | 1/x |
| E | EXP | H | HYP | D | DEG | X | HEX |
| F | FSE | P | +/- | R | RCL | M | STO |
| Z | C·CE | A | STAT | **o / 0** | **OFF**（電源を切る） | **B** | **ON/BRK** |
| J | 次のキーを SHIFT 付きで | K | 次のキーを CTRL 付きで | | | | |

- OFF は Alt-o（小文字）・Alt-0・Ctrl-O のどれでもよい。大文字の `ESC O` は F1〜F5 の送り方なので、
  CapsLock が点いていると Alt-o は効かない。Tera Term で Alt が送れないときは Ctrl-O を使う
- **Tera Term で Alt + 文字を使うには、設定 → キーボード → Meta キーを on にする**（既定の off では ESC が付かない）
- Tera Term は F1〜F4 を `ESC O P`〜`S`、F5 を `ESC [15~` で送る。どちらも受け付ける
- 一覧の HTML 版（検索付き）: [docs/serial_keys.html](docs/serial_keys.html)
- Alt-J / Alt-K は次の 1 キーにだけ効く（例: Alt-J → Alt-S で SHIFT + SIN）
- Esc だけを押すと 30ms 待ってから ON/BRK になる。速く打って溜まっているときは、
  Esc の直後の文字が Alt + 文字として読まれる

1 文字につき押し 60ms・離し 40ms で機械に渡すので、連続入力はおよそ 10 文字/秒。
256 バイトまでは溜めておけるが、それを超える貼り付けはあふれる（LED5 が点く）。

**USB キーボードから**（RP2040-Zero の USB-C に挿す。USB-A のキーボードは OTG アダプタで）: Esc が ON/BRK、F6 が MENU、F7 が BASIC、F8 が 2ndF、F9 がカナ、
Insert / Home が INS / ↕（メニューの切り替え）。本体だけにあるキーは上と同じ Alt + 文字（^ は Alt-6）。
SHIFT・CTRL はキーボードのものがそのまま効くので Alt-J / Alt-K は無い。
F11（F10 も可）でサービスメニューを開き、**USB keyboard** で US / JP109 を選べる（設定がなければ JP109）。
数字・記号は選んだ配列の刻印に合わせる。保存すると次回起動にも反映される。[USB キーボードの早見表](docs/USB_KEYMAP.md) を参照。
低速・フルスピードのどちらの機器も使える（ハブ越しも可）。

## PC とのシリアル通信（COM:）

RP2040-Zero の USB-C を PC につなぐと、USB シリアル（COM ポート）がもう 1 つ増える。これがポケコンの COM:
（15 ピンのシリアルポート）になる。同じ USB-C にキーボードを挿せばキーボードとして働く（挿した相手を見て切り替える。
同時には使えない）。Tera Term などで開いておき、ポケコンで:

```
SAVE "COM:"          ' プログラムを PC へ（行末 CR、最後に 1A）
LOAD "COM:"          ' PC から送ったテキストを読む（Tera Term の「ファイル送信」）
OPEN "COM:9600"      ' 速さを変える（300〜9600）
```

速さ・パリティなどはポケコン側の `OPEN` が決める。PC 側のポートの設定は何でもよい。
PC がポートを開いていないと `SAVE "COM:"` は待ち続ける（BREAK で抜ける。実機で相手がいないときと同じ）。
しくみ・配線・RP2040 のファームウェアは [docs/SERIAL.md](docs/SERIAL.md)。

電源投入直後は起動画面のままキーを待っている。**まず F1 を押す**と動き出す。
F1 や BASIC は画面の作り直しを伴うので、1 秒ほど待ってから次を打つ。

## シミュレーション

WSL の Ubuntu で、各テストベンチのフォルダに入って `make run`。

```bash
cd sim/cpu/diff && make run                       # CPU の差分テスト（乱数）
cd ../../hw && make run-key TEXT=111              # 実機と同じ RTL で起動し、UART からキーを打つ
make run-beep BEEP_TEXT="BEEP 1,100,20"           # 同じく BEEP を実行し、ブザーの動きを比べる
```

| フォルダ | 内容 | ゴールデンモデル |
|---|---|---|
| `sim/cpu/diff` | CPU 1 命令ずつの差分テスト | 要 |
| `sim/cpu/boot` | 実 ROM をブートして命令単位で突き合わせ | 要 |
| `sim/soc` | SoC 全体で実 ROM を起動し、画面を画素比較 | 要 |
| `sim/hw` | 実機の最上位をまるごと（SD → SDRAM → CPU → 表示） | 要 |
| `sim/lcd` | LCD コントローラ | 要 |
| `sim/sdram` | SDRAM コントローラ | 不要 |
| `sim/oled` `sim/indicators` | OLED / インジケータ | 不要 |
| `sim/serial` `sim/uart` | シリアル入力 / UART | 不要 |
| `sim/hid` | HID の用途コード → キー行列の対応 | 要 |
| `sim/fwmenu` | 周辺用 RISC-V のメンテナンスメニュー | 要 |
| `sim/hw` `make run-com` | COM:（SIO）と RP2040 とのつなぎ。SAVE / LOAD "COM:" と USB キーボードの報告 | 要 |
| `sim/beep` | ブザー単体（`make run`）、ROM の鳴らし方の記録（`make trace`、要） | 不要 |
| `sim/hw` `make run-ce140f` | CE-140F。BASIC で SAVE → LOAD し、画面と保存ファイルを参照と比べる | 要 |

「ゴールデンモデル 要」のものは、別リポジトリ `pc-e500_tools`
（ソフトウェアエミュレータと解析資料）の C++ コアと ROM を使う。
場所は Makefile の `TOOLS` で指定する（`make run TOOLS=/path/to/pc-e500_tools`）。
検証の考え方は [docs/VERIFICATION.md](docs/VERIFICATION.md)。

## ディレクトリ

| パス | 内容 |
|---|---|
| `rtl/cpu` | SC62015 CPU コア |
| `rtl/soc` `rtl/bus` `rtl/mem` | SoC のまとめ、メモリバス・タイマ、内蔵 RAM・SDRAM |
| `rtl/lcd` | LCD コントローラ・表示 RAM・SSD1322 ドライバ |
| `rtl/kbd` `rtl/io` | キー行列、シリアル入力、HID の対応表、SIO（COM:）と RP2040 とのつなぎ |
| `rp2040/` | RP2040-Zero のファームウェア（USB シリアルと USB キーボード。`build.sh`、出来上がりの `.uf2` も入れておく） |
| `rtl/snd` | ブザー |
| `rtl/fw` | 周辺用 RISC-V（PicoRV32、`vendor/`）と I/O |
| `fw/` | そのファームウェア（C。起動・FAT・CE-140F。FatFs は `fw/fatfs/`） |
| `rtl/sys` | PLL |
| `rtl/pce500_hw.v` | 実機の最上位 |
| `constr/` | ピン（`.cst`）とタイミング（`.sdc`）の制約 |
| `scripts/` | `build.cmd` が `scripts/pce500_hw.tcl` を合成する。書き込み用の `.cmd` |
| `sim/` | Verilator のテストベンチ |
| `tools/` | FAT32 カードイメージの作成（`fatimg`）、Tera Term のマクロ |
| `docs/` | 仕様（[docs/README.md](docs/README.md)） |

## ドキュメント

仕様は [docs/](docs/README.md) にまとめてある。実機を使うときは [BOARD](docs/BOARD.md) →
[SERIAL](docs/SERIAL.md) → [USB_KEYMAP](docs/USB_KEYMAP.md) の順に読むとよい。

| ファイル | 内容 |
|---|---|
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | ブロック構成、モジュール、クロック、メモリマップ |
| [docs/BOARD.md](docs/BOARD.md) | 部品、ピン割り当て、OLED の配線 |
| [docs/DISPLAY.md](docs/DISPLAY.md) | LCD コントローラ、OLED、インジケータ |
| [docs/FIRMWARE.md](docs/FIRMWARE.md) | 周辺用 RISC-V、起動、RAM の保存、`CONFIG.TXT`、メニュー |
| [docs/CE140F.md](docs/CE140F.md) | CE-140F（`X:` ドライブ） |
| [docs/SERIAL.md](docs/SERIAL.md) | COM: と RP2040-Zero |
| [docs/USB_KEYMAP.md](docs/USB_KEYMAP.md) | USB キーボードのキー割り当て |
| [docs/serial_keys.html](docs/serial_keys.html) | シリアル端末のキーの早見表（検索付き） |
| [docs/KEYBOARD.md](docs/KEYBOARD.md) | 本物のキーボード（74HC595 / 74HC165） |
| [docs/BEEP.md](docs/BEEP.md) | 圧電ブザー |
| [docs/TOOLCHAIN.md](docs/TOOLCHAIN.md) | 開発環境、ビルドと書き込み |
| [docs/VERIFICATION.md](docs/VERIFICATION.md) | 検証の方針とテストベンチ |

## 外部のソース

| パス | 出典 | ライセンス |
|---|---|---|
| `rtl/fw/vendor/picorv32.v` | [YosysHQ/picorv32](https://github.com/YosysHQ/picorv32) | ISC（ファイル先頭） |
| `fw/fatfs/` | [FatFs](http://elm-chan.org/fsw/ff/) R0.15a（ChaN） | 1 条項 BSD 相当（[LICENSE.txt](fw/fatfs/LICENSE.txt)） |
| `fw/ce140f.c` | [ffxx68/Sharp_ce140f_emul](https://github.com/ffxx68/Sharp_ce140f_emul) v1.8 から移植 | GPL-2.0-or-later |

## ライセンス

本リポジトリは **GPL-2.0-or-later**（[LICENSE](LICENSE)）。CE-140F の処理を GPL の
Sharp_ce140f_emul から移植しているため。上の外部のソースはそれぞれのライセンスに従う。

## 関連リポジトリ

ソフトウェアエミュレータ、解析資料、アセンブラは別リポジトリ
`pc-e500_tools` にあり、本プロジェクトはそれを
**ゴールデンモデルおよび仕様の一次資料**として参照する。
WSL 側のパスは `scripts/env.sh` の `PCE500_TOOLS`、
または各 Makefile の `TOOLS` で指定する。
