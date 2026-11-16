# ROM イメージ

ROM イメージは著作物のため、本リポジトリには含めません。実機から吸い出したものを各自で用意してください。
このフォルダは手元に置く場所として使えます（`.gitignore` により、この README 以外はコミットされません）。

| ファイル名 | 内容 |
|---|---|
| `PC-E500.rom` | PC-E500 内蔵 ROM 256KB（Ver.7.2） |
| `PC-E650.rom` | PC-E650 内蔵 ROM 384KB（Ver.8.5、S3A+S3B 結合） |

- 実機で使うときは microSD のルートに `PC-E500.ROM` / `PC-E650.ROM` としてコピーする（[docs/FIRMWARE.md](../docs/FIRMWARE.md)）
- 先頭に 16 バイトの SAVEM ヘッダが付いたもの（+16 バイト）でもそのまま読める
- シミュレーションは各 Makefile の `ROM=`（既定は `pc-e500_tools` 内の ROM）で指定する
