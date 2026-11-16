# 基板・配線・部品

Tang Nano 20K に OLED・RP2040-Zero・ブザー・キーボードを外付けする構成の配線。
ピンの正本は `constr/pce500_hw.cst`。

![配線図](images/wiring.svg)

## ボード

Sipeed Tang Nano 20K（Gowin GW2AR-18 / GW2AR-LV18QN88C8/I7）

| 資源 | 容量 | 用途 |
|---|---|---|
| LUT4 / FF | 20,736 / 15,552 | CPU コア、LCD、周辺用 RISC-V、SIO・RP2040 リンクなど |
| BSRAM | 828Kbit（46 ブロック） | CPU 内部 RAM、LCD VRAM、周辺用 RISC-V のメモリ、各種バッファ |
| SDRAM（SIP 内蔵） | 64Mbit（8MB） | ROM、内蔵 RAM、RAM カード |
| QSPI Flash | 64Mbit（8MB） | ビットストリーム |
| 発振器 | 27MHz（ピン 4） | PLL 入力 |
| microSD | — | ROM ファイル、RAM の保存、CE-140F のドライブ |
| LED | 6 個（ピン 15–20、負論理） | 状態表示（[README](../README.md) の「LED」） |
| USB-C（BL616） | — | 書き込み（JTAG）と USB シリアル（キー入力・ログ） |

出典: Sipeed Tang Nano 20K Datasheet v1.3、回路図 Rev 1.3（`Tang_Nano_20K_3923_Schematics.pdf`、Sipeed 配布物。リポジトリには含めない）。

## 部品

| 部品 | 必須 | 備考 |
|---|---|---|
| Tang Nano 20K | ○ | |
| microSD カード | ○ | FAT16 / FAT32 |
| 3.12" OLED SSD1322 256x64（16 ピン） | | 3.3V ロジックで 4 線 SPI に設定できる品（パラレル専用品や、ジャンパで切り替えが必要な品がある） |
| RP2040-Zero + ショットキーダイオード | | PC との COM:（USB シリアル）と USB キーボード（[SERIAL.md](SERIAL.md)） |
| 圧電サウンダ（発振回路なし）+ 100Ω x2 | | BEEP（[BEEP.md](BEEP.md)） |
| 74HC595 x2、74HC165、ダイオード 12 本、47kΩ x8、タクトスイッチ | | 本物のキーボード（[KEYBOARD.md](KEYBOARD.md)） |

## ピン割り当て

### 基板上で決まっているもの

| 信号 | 方向 | ピン | 備考 |
|---|---|---|---|
| `clk` | in | 4 | 27MHz |
| `led_n[0..5]` | out | 15–20 | 負論理 |
| `sd_clk` | out | 83 | microSD CLK |
| `sd_cmd` | out | 82 | MOSI |
| `sd_dat0` | in | 84 | MISO |
| `sd_dat1` / `sd_dat2` | out | 85 / 80 | 使わない。H を出す |
| `sd_dat3` | out | 81 | CS# |
| `uart_rx` | in | 70 | BL616 の USB シリアル（PC の端末から打つキー） |
| `O_sdram_*` / `IO_sdram_dq` | — | SIP 内蔵 | 制約に書かない（下記） |

ボタン S1（ピン 9）は再コンフィグと兼用のため使わない。リセットは FPGA 内部のパワーオンリセット。

### 外付け

| 信号 | 方向 | ピン | ヘッダ | 行き先 |
|---|---|---|---|---|
| `oled_sclk` | out | 25 | J6-10 | SSD1322 D0/CLK |
| `oled_sdin` | out | 26 | J6-11 | SSD1322 D1/DIN |
| `oled_dc` | out | 27 | J6-8 | SSD1322 D/C# |
| `oled_cs_n` | out | 28 | J6-9 | SSD1322 CS# |
| `oled_res_n` | out | 29 | J6-12 | SSD1322 RES# |
| `link_rx` | in | 31 | J6-14 | RP2040-Zero GP0（UART TX）。内部プルアップ |
| `link_tx` | out | 42 | J5-5 | RP2040-Zero GP1（UART RX） |
| `beep_p` | out | 75 | J6-3 | 圧電ブザー（100Ω を直列） |
| `beep_n` | out | 76 | J5-3 | 同、逆相（100Ω を直列） |
| `kbd_ser` | out | 73 | J6-1 | 74HC595 SER |
| `kbd_clk` | out | 74 | J6-2 | 74HC595 SRCLK、74HC165 CLK |
| `kbd_lat` | out | 77 | J6-5 | 74HC595 RCLK、74HC165 SH/LD |
| `kbd_qh` | in | 30 | J6-13 | 74HC165 QH。内部プルダウン |

外付けの部品が無くても動く（`link_rx` はプルアップ、`kbd_qh` はプルダウンで無入力になる）。

### SDRAM のピン

SIP 内蔵の SDRAM は、ポート名を `O_sdram_clk` / `O_sdram_cke` / `O_sdram_cs_n` / `O_sdram_ras_n` /
`O_sdram_cas_n` / `O_sdram_wen_n` / `O_sdram_addr` / `O_sdram_ba` / `O_sdram_dqm` / `IO_sdram_dq`
にしておけば Gowin EDA が自動で配置する。`.cst` には書かない。名前を変えると普通の IO として扱われて失敗する。

CLK ピンには PLL の 180 度ずらした出力を出す（`rtl/sys/gowin_pll_sys.v` の `PSDA_SEL`）。

## OLED の配線

16 ピンの SSD1322 モジュールを 4 線 SPI で使う。

| ピン | 信号 | 接続先 |
|---|---|---|
| 1 | VSS | GND |
| 2 | VCC_IN | 5V |
| 3 | NC | 未接続 |
| 4 | D0/CLK | FPGA 25 |
| 5 | D1/DIN | FPGA 26 |
| 6 | D2 | **未接続** |
| 7〜11 | D3〜D7 | GND |
| 12 | E/RD# | GND |
| 13 | R/W# | GND |
| 14 | D/C# | FPGA 27 |
| 15 | RES# | FPGA 29 |
| 16 | CS# | FPGA 28 |

- **4 番（CLK）と 5 番（DIN）を取り違えると、画面は黒いまま何も出ない。**
- D2 は SPI モードでは開放する（データシートの指定）。ほかの未使用ピンは GND
- BS0 / BS1 は両方 L で 4 線 SPI。モジュールによっては基板裏のジャンパや 0Ω 抵抗で切り替える
- モジュール付属のピン表で 6 番と 7 番が両方 `D3` になっている例がある。4〜11 番が D0〜D7 なので 6 番は D2

## ヘッダのピンと基板上のつながり

回路図 Rev 1.3 より。「入力に使えるか」は、外付けの線を内部プルで保てるか（基板上で引かれたり駆動されたりしないか）。

**J6（左側）**

| J6 | FPGA | 基板上のつながり | 用途 | 入力に使えるか |
|---|---|---|---|---|
| 1 | 73 | HSPI_D2（ヘッダだけ） | `kbd_ser` | ○ |
| 2 | 74 | HSPI_D3（ヘッダだけ） | `kbd_clk` | ○ |
| 3 | 75 | SPI_MISO（BL616 GPIO_30） | `beep_p` | △ BL616 につながる |
| 4 | 85 | SDIO_D1（microSD、10kΩ プルアップ） | SD | × |
| 5 | 77 | LCD_CK（LCD コネクタだけ） | `kbd_lat` | ○ |
| 6 | 15 | LED0 | LED | × |
| 7 | 16 | LED1 | LED | × |
| 8 | 27 | LCD_B7（LCD コネクタだけ） | `oled_dc` | ○ |
| 9 | 28 | LCD_B6 | `oled_cs_n` | ○ |
| 10 | 25 | LCD_HS（LCD と HDMI の CEC へ 100Ω） | `oled_sclk` | △ |
| 11 | 26 | LCD_VS（LCD と HDMI の HPD 検出） | `oled_sdin` | △ |
| 12 | 29 | LCD_B5 | `oled_res_n` | ○ |
| 13 | 30 | LCD_B4 | `kbd_qh` | ○ |
| 14 | 31 | LCD_B3 | `link_rx` | ○ |
| 15 | 17 | LED2 | LED | × |
| 16 | 20 | LED5 | LED | × |
| 17 | 19 | LED4 | LED | × |
| 18 | 18 | LED3 | LED | × |
| 19 | — | 3.3V | | |
| 20 | — | GND | | |

**J5（右側）**

| J5 | FPGA | 基板上のつながり | 用途 | 入力に使えるか |
|---|---|---|---|---|
| 1 | — | 5V | | |
| 2 | — | GND | | |
| 3 | 76 | SPI_MOSI（BL616 GPIO_27） | `beep_n` | △ BL616 につながる |
| 4 | 80 | SDIO_D2（microSD、10kΩ プルアップ） | SD | × |
| 5 | 42 | LCD_R3 | `link_tx` | ○ |
| 6 | 41 | LCD_R4 | 空き | 実機の低速入力試験で読めなかった |
| 7 | 56 | I2S_BCLK（アンプ MAX98357A） | 空き | × |
| 8 | 54 | I2S_DIN（アンプ） | 空き | × |
| 9 | 51 | PA_SD/EN（アンプの起動） | 空き | × |
| 10 | 48 | LCD_DE（LCD コネクタだけ） | 空き | ○ |
| 11 | 55 | I2S_LRCK（アンプ） | 空き | × |
| 12 | 49 | LCD_BL（バックライトの EN、27kΩ プルアップ） | 空き | × |
| 13 | 86 | SPI_DIR（BL616 GPIO_0） | 空き | × BL616 が駆動しうる |
| 14 | 79 | WS2812（100Ω、5.1kΩ プルダウン） | 空き | × |
| 15 | — | GND | | |
| 16 | — | 3.3V | | |
| 17 | 72 | HSPI_D1（ヘッダだけ） | 空き | ○ |
| 18 | 71 | HSPI_D0（ヘッダだけ） | 空き | ○ |
| 19 | 53 | DCD_CLK（HDMI DDC、2.2kΩ で 3.3V へ。SSPI と兼用） | 空き | × 出力なら可 |
| 20 | 52 | DCD_DAT（同上） | 空き | × 出力なら可 |

空いていて何にも引かれていないのは 48・71・72。52・53 は出力なら使える（`use_sspi_as_gpio` が要る）。
