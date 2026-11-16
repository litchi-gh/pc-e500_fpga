# ドキュメント

PC-E500 on Tang Nano 20K の仕様。使い方の概要はリポジトリ直下の [README](../README.md)。

| ファイル | 内容 |
|---|---|
| [ARCHITECTURE.md](ARCHITECTURE.md) | ブロック構成、モジュール、クロック、メモリマップ、SDRAM の配置 |
| [BOARD.md](BOARD.md) | 部品、ピン割り当て、OLED の配線、ヘッダのピンと基板上のつながり |
| [DISPLAY.md](DISPLAY.md) | LCD コントローラ、OLED への表示、インジケータ |
| [FIRMWARE.md](FIRMWARE.md) | 周辺用 RISC-V、起動、microSD の中身、RAM の保存、`CONFIG.TXT`、メンテナンスメニュー |
| [CE140F.md](CE140F.md) | CE-140F（microSD を `X:` ドライブにする） |
| [SERIAL.md](SERIAL.md) | COM:（SC62015 の UART）と RP2040-Zero、リンクのプロトコル、RP2040 のファームウェア |
| [USB_KEYMAP.md](USB_KEYMAP.md) | USB キーボードのキー割り当てと US / JP109 の切り替え |
| [serial_keys.html](serial_keys.html) | シリアル端末から押すキーの早見表（検索付き） |
| [KEYBOARD.md](KEYBOARD.md) | 本物のキーボード（74HC595 / 74HC165 によるキー行列） |
| [BEEP.md](BEEP.md) | 圧電ブザー |
| [TOOLCHAIN.md](TOOLCHAIN.md) | 開発環境の構築、ビルドと書き込み |
| [VERIFICATION.md](VERIFICATION.md) | 検証の方針、ゴールデンモデル、テストベンチの一覧 |
