# USB キーボードのキー割り当てと US / JP 切り替え

RP2040-Zero に挿した USB キーボード用（[SERIAL.md](SERIAL.md)）。
数字列と記号は選択した配列の刻印に合わせて変換する。
英字・関数キーの Shift / Ctrl は PC-E500 の SHIFT / CTRL として働く。
たとえば Shift + W は本体の SHIFT + W（`"`）になり、PC の大文字化とは異なる。
文字の大小は本体の CAPS や動作モードに従う。

## 配列を選ぶ

1. **F11**（F10 も可）でサービスメニューを開く。
2. ↓を 2 回押し、3 項目目の **USB keyboard** を選ぶ。
3. ←で **US**、→で **JP109**。変更はその場で反映される。
4. ↓で **Save and exit** へ移動し、Enter で保存して戻る。
   Esc または **Exit without saving** で戻ると、配列も変更前に戻る。

設定がなければ **JP109**。保存した配列は SD カードの `CONFIG.TXT` から次回起動時にも復元する。
直接編集する場合は `KEYBOARD=JP` または `KEYBOARD=US`（大文字小文字は問わない）。
配列だけの変更で本体の再起動や RP2040 の書き換えは不要。

## 基本操作

| USB キーボード | PC-E500 のキー |
|---|---|
| A〜Z、0〜9、Space | 対応する英字・数字・SPACE |
| Enter、Backspace、Delete | ENTER、BS、DEL |
| ↑ ↓ ← → | 上下左右 |
| Esc | ON/BRK（起動・中断） |
| F1〜F5 | F1〜F5 |
| F6 | MENU |
| F7 | BASIC |
| F8 | 2ndF |
| F9 | カナ |
| F11（F10 も可） | サービスメニュー |
| CapsLock | CAPS |
| Insert | INS |
| Home | ↕（MENU 上のキー。メニュー下段のページ切り替え） |
| 左右の Shift / Ctrl | SHIFT / CTRL |
| Alt + 0 または Alt + O | OFF |

起動画面ではまず F1。BASIC は F7、入力途中の解除・実行の中断は Esc。
Shift / Ctrl を使うときは、修飾キーを先に押し、そのまま文字などを押す。

## 本体だけにあるキー

左右どちらの Alt も使える。Alt を押しながら、次のキーを押す。

| Alt + | 本体のキー | Alt + | 本体のキー |
|---|---|---|---|
| S | SIN | C | COS |
| T | TAN | N | LN |
| G | LOG | Q | √ |
| 2 | x² | I | 1/x |
| E | EXP | H | HYP |
| D | DEG | X | HEX |
| F | FSE | P | +/- |
| R | RCL | M | STO |
| Z | C・CE | A | STAT |
| 6 | ^（べき乗） | B | ON/BRK |
| 0 または O | OFF | | |

SHIFT + 関数キーも同時に押せる。例: Shift を先に押してから Alt + S で、本体の SHIFT + SIN。

## 数字列・記号（刻印に合わせる）

JP109 では数字列の Shift + 1〜9 が `! " # $ % & ' ( )` に対応する。
代表的な記号は次のとおり。US は一般的な US 配列を使う。

| 記号 | JP109 | US |
|---|---|---|
| `"` | Shift + 2 | Shift + ' |
| `@` | @ | Shift + 2 |
| `:` | : | Shift + ; |
| `(` | Shift + 8 | Shift + 9 |
| `)` | Shift + 9 | Shift + 0 |
| `+` | Shift + ; | Shift + = |
| `*` | Shift + : | Shift + 8 |
| `=` | Shift + - | = |
| `^` | ^（Alt + 6 も可） | Shift + 6（Alt + 6 も可） |
| `_` | Shift + ろ | Shift + - |
| `\` | ￥ または ろ | \ |
| `[` `]` | 各刻印のキー | 各刻印のキー |
| `{` `}` | Shift + [ / ] | Shift + [ / ] |

四則演算の `+` `-` `*` `/` はテンキーの各キーが直接対応する。
テンキーの数字・小数点・Enter も対応する。
JP の ￥ は文字コード 5Ch（バックスラッシュ相当）。表示の字形は本体のフォントに従う。
JP の半角/全角・かなキーは本体のカナ切り替えに対応する。F9 は配列によらず使える。

## 未対応・シリアル入力との違い

- JP109 の変換・無変換には割り当てがない。PC の IME やローマ字変換は行わない。
- Tab、F12、PageUp / PageDown は USB 変換表では未割り当て。
  USB の F12 はシリアル端末用の ALL RESET ではない。明るさ調整はサービスメニューを使う。
- シリアル端末用の Ctrl-B / Ctrl-N / Ctrl-F や Alt-J / Alt-K は USB 用のショートカットではない。
  USB では F7 / F6 / F8 と、実際の Shift / Ctrl キーを使う。
- キーを押したときの結果は PC-E500 の動作モードにも依存する（BASIC、TEXT、カナなど）。

実装: [hid_to_matrix.v](../rtl/kbd/hid_to_matrix.v)。SHIFT 記号の対応は、
本体の文字変換に合わせた [serial_keys.v](../rtl/kbd/serial_keys.v) の表も参照した。
JP の物理キーの用途コードは [QMK の日本語配列表](https://github.com/qmk/qmk_firmware/blob/master/quantum/keymap_extras/keymap_japanese.h) と照合した。

## 検証

- `sim/hid`: US / JP の数字・記号 132 通り、左右 Shift、Alt 関数、F11、配列変更時の全解放、短い連続押下
- `sim/hid` の `make run-rom`: 実 ROM で JP / US の代表的な記号 14 通りを参照のキー操作と比較
- `sim/fwmenu`: RP2040 の UART 報告から F11 でメニューを開き、変更のキャンセル、US / JP の SD 保存と再起動後の復元、最終項目のスクロール
- 実機: F11 のメニューでの US / JP 切り替えを確認済み。保存後の再起動での復元と各記号キーの入力は未確認
