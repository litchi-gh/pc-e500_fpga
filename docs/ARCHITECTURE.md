# アーキテクチャ

## ブロック構成

```text
27MHz → PLL → clk_sys 24MHz / clk_sdram 24MHz（180度ずれ）
                 └→ state_tick（標準 768kHz、x1 / x2 / x4）

SC62015 CPU（内部 RAM / I/O 256B）
  ├─ membus ─ ext_port ─ SDRAM（ROM・内蔵 RAM・RAM カード）
  ├─ LCD コントローラ ×2 ─ 表示 RAM ─ SSD1322 / OLED
  ├─ キー行列 ← シリアル端末 / USB HID 報告 / 595・165
  ├─ irq_timer（2Hz / 64Hz）、beep（圧電ブザー）
  ├─ E-PORT ↔ fw_soc（PicoRV32 + fw/ce140f.c）↔ microSD（FAT）
  └─ sio ↔ rp_link ↔ UART 1Mbps ↔ RP2040-Zero ↔ PC の COM: / USB キーボード
                                   └─ HID 報告 → hid_to_matrix → キー行列
```

fw_soc は microSD から ROM を SDRAM に読み込み、SC62015 を起動する。
RAM の保存・復元、`CONFIG.TXT`、メンテナンスメニューも受け持つ（[FIRMWARE.md](FIRMWARE.md)）。

## モジュール

CPU は 1 ファイルの多サイクル FSM（デコード・ALU・内部 RAM・割込み受付を含む）。

| パス | モジュール | 内容 |
|---|---|---|
| `rtl/pce500_hw.v` | `pce500_hw` | **実機の最上位**。PLL、IO バッファ、OLED、LED |
| `rtl/soc/pce500_core.v` | `pce500_core` | 実機の中身（PLL と IO バッファを除く）。fw_soc・SDRAM・キー入力・SIO・RP2040 リンクを SoC に繋ぐ。`sim/hw` はここから下をそのまま動かす |
| `rtl/soc/pce500_soc.v` | `pce500_soc` | CPU・メモリバス・LCD・内蔵 RAM・タイマをまとめた本体 |
| `rtl/cpu/sc62015_cpu.v` | `sc62015_cpu` | CPU コア |
| `rtl/bus/membus.v` | `membus` | 20bit アドレスの振り分け（LCD / RAM カード / 内蔵 RAM / ROM） |
| `rtl/bus/irq_timer.v` | `irq_timer` | 2Hz / 64Hz タイマと割込み要因レジスタ（ISR） |
| `rtl/mem/sdram_ctrl.v` | `sdram_ctrl` | 内蔵 SDRAM（64Mbit SIP）コントローラ。リフレッシュ込み |
| `rtl/mem/ext_port.v` | `ext_port` | CPU の ROM・内蔵 RAM・RAM カードへのアクセスを SDRAM に接続 |
| `rtl/mem/iram.v` | `iram` | BSRAM の内蔵 RAM（`RAM_EXT=0` の構成用。実機は `RAM_EXT=1` で SDRAM を使う） |
| `rtl/fw/fw_soc.v` / `fw/` | `fw_soc` / PicoRV32 | FAT 起動、CE-140F、RAM 保存復元、設定・メニュー |
| `rtl/lcd/lcd_top.v` | `lcd_top` | LCD まわりの最上位 |
| `rtl/lcd/lcd_ctrl.v` | `lcd_ctrl` | HD61102 互換コントローラ 2 個ぶん（ページ、列、開始ライン、ON/OFF） |
| `rtl/lcd/lcd_vram.v` | `lcd_vram` | 表示 RAM 512B（コントローラ 1 個ぶん）。デュアルポート（CPU 側で書き、表示側で読む） |
| `rtl/lcd/lcd_pixel.v` | `lcd_pixel` | 画面座標 → 表示 RAM の位置（右半分の反転を含む） |
| `rtl/lcd/ssd1322_drv.v` | `ssd1322_drv` | 表示 RAM → OLED 転送（4 線 SPI） |
| `rtl/lcd/lcd_indicators.v` | `lcd_indicators` | OLED 左端 16x64 のインジケータ描画 |
| `rtl/sys/gowin_pll_sys.v` | `gowin_pll_sys` | PLL（24MHz と 180 度ずれ） |
| `rtl/io/uart_rx.v` | `uart_rx` | UART 受信（8N1） |
| `rtl/io/sio.v` / `rp_link.v` | `sio` / `rp_link` | SC62015 の COM: と、RP2040 への UART 1Mbps リンク（[SERIAL.md](SERIAL.md)） |
| `rtl/kbd/serial_keys.v` | `serial_keys` | 端末から来た文字 → キーの押し離し（256 バイト FIFO） |
| `rtl/kbd/hid_to_matrix.v` | `hid_to_matrix` | HID の報告 → キー行列（[USB_KEYMAP.md](USB_KEYMAP.md)） |
| `rtl/kbd/key_matrix.v` | `key_matrix` | シリアル・USB のキー入力を行列へ変換 |
| `rtl/kbd/kbd_scan.v` | `kbd_scan` | 74HC595 / 74HC165 で実キーボードを走査（[KEYBOARD.md](KEYBOARD.md)） |
| `rtl/snd/beep.v` | `beep` | ブザー（[BEEP.md](BEEP.md)） |
| `rp2040/` | RP2040 ファームウェア | TinyUSB の CDC / USB ホスト。USB キーボードの報告と COM: データを中継 |

## クロック

| 名前 | 周波数 | 用途 |
|---|---|---|
| `clk_in` | 27MHz | 基板の発振器 |
| `clk_sys` | 24MHz | SDRAM、SPI、CPU、内部ロジック |
| `clk_sdram` | 24MHz、180 度ずれ | SDRAM の CLK ピンへ出すだけ。論理は駆動しない |
| `state_tick` | 標準 768kHz、x1 / x2 / x4 | CPU の 1 ステートの刻み。`pce500_core.v` の `TICK_INC` / `TICK_MOD` による分数分周器 |

CPU は `clk_sys` で動き、`state_tick` でステートを進める。
1 ステート（約 1.3µs、`clk_sys` で 31 サイクル）の中に SDRAM の待ち（リフレッシュ待ちを含む）が収まるので、
SDRAM に性能の要求は無い。

`clk_sys` の上限は CPU の一番長い経路（内部 RAM への書き込み）で決まり、実力は 34.7MHz 前後。

### CPU の速さ

1 倍速は 768kHz（システムクロック 2.304MHz、1 ステート = 3 クロック）。
参照エミュレータは 1,024,000 ステート/秒を 1 倍速としており、どちらが実機に一致するかは未確定。
分周器の係数だけで変えられる。

## メモリマップ

参照エミュレータ（`pc-e500_tools`）の実装に合わせる。

| アドレス | 内容 |
|---|---|
| CPU 内部 00h–FFh | 256 バイトの内部 RAM と I/O。主アドレス空間とは別 |
| 00000–0FFFF のうち `(addr & 0x6000) == 0x2000` | LCD コマンド領域。下位 4bit でコントローラ／コマンド種別を選ぶ |
| 20000–3FFFF | PC-E650 の拡張 ROM（128KB） |
| 40000–7FFFF | RAM カード（8〜256KB）を容量単位でミラー。未装着時は FFh 読み・書き込み無効 |
| 80000–BFFFF | 内蔵 RAM。選んだ容量を BFFFF で終わる領域に置き、容量単位でミラー |
| C0000–FFFFF | ROM 256KB。書き込み無効 |
| FFFFA–FFFFC | 割込みベクタ |
| FFFFD–FFFFF | リセットベクタ |

## メモリの置き場所

| 素子 | 容量 | 用途 |
|---|---|---|
| BSRAM | 828Kbit（約 100KB） | CPU 内部 RAM 256B、LCD VRAM 512B x2、周辺用 RISC-V のメモリ 32KB、各種バッファ |
| SDRAM（SIP） | 64Mbit（8MB） | ROM、内蔵 RAM（最大 256KB）、RAM カード（最大 256KB） |
| QSPI Flash | 64Mbit（8MB） | ビットストリーム |
| microSD | — | ROM ファイル、RAM の保存ファイル、CE-140F のドライブ |

SDRAM には CPU の番地のまま置く（`membus` がミラーを折り返した後の番地を `ext_port` に渡す）。

| SDRAM の番地 | 内容 |
|---|---|
| `0x20000-0x3FFFF` | PC-E650 の拡張 ROM（128KB） |
| `0x40000-` | RAM カード（8〜256KB） |
| `0xC0000 - 容量` 〜 `0xBFFFF` | 内蔵 RAM（32KB なら B8000-BFFFF） |
| `0xC0000-0xFFFFF` | ROM（256KB） |

### 機種による違い

| | PC-E500 | PC-E650 |
|---|---|---|
| ROM | 256KB | 384KB |
| ROM の置き場所 | C0000-FFFFF | C0000-FFFFF と 20000-3FFFF |
| 標準の内蔵 RAM | 32KB（B8000-BFFFF） | 64KB（B0000-BFFFF） |
| 選べる内蔵 RAM | 8 / 16 / 32 / 64 / 128 / 256KB | 64 / 128 / 256KB |

PC-E650 の ROM ファイルは、先頭 128KB が CPU の 20000-3FFFF、残り 256KB が C0000-FFFFF。
機種は ROM のファイル名で決まる（[FIRMWARE.md](FIRMWARE.md)）。

## 表示

実機 LCD は 240x32 ドット。コントローラ 2 個で左右を分担し、
120 ドットより右側は接続方向が反転している。液晶上部のインジケータも同じ表示 RAM から読む。
OLED への出し方は [DISPLAY.md](DISPLAY.md)。
