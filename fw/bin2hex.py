# ファームウェアのバイナリを、RAM のバイト列ごとの $readmemh 用ファイルに分ける。
#   python3 bin2hex.py fw.bin 16384 fw_ram  → fw_ram_b0.hex 〜 fw_ram_b3.hex
# b0 が各ワードの下位バイト（リトルエンディアン）。
import sys

src, size, base = sys.argv[1], int(sys.argv[2]), sys.argv[3]
data = open(src, 'rb').read()
if len(data) > size:
    sys.exit(f'{src}: {len(data)} バイトは RAM（{size}）に入らない')
data += bytes(size - len(data))
words = size // 4
for lane in range(4):
    with open(f'{base}_b{lane}.hex', 'w', newline='\n') as f:
        for i in range(words):
            f.write(f'{data[i * 4 + lane]:02x}\n')
print(f'{len(data.rstrip(bytes(1)))} / {size} バイト使用')
