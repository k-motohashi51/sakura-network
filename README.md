# sakura-network

GR-SAKURA-FULL（RX63N）で動く有線LANの疎通モニターです。外部サイトへのHTTPS接続を確認し、結果をLEDとILI9341液晶に表示します。青ボタンを長押しすると、USB経由で基板に登録した認証ポータルにログインできます。

## Setup

[docs/setup.md](docs/setup.md) を参照してください。

## Controls

| 操作 | 動作 |
| --- | --- |
| 消灯中に青ボタンを押す | 画面を復帰し、直前の結果を表示 |
| 点灯中に青ボタンを短く押す、またはUSBで `CHECK` | 外部への疎通を再確認 |
| 点灯中に青ボタンを2秒長押し | 疎通を確認し、オンラインなら終了。それ以外は登録済みの認証情報でポータルへのログインを試行 |
| USBシリアルで `RUN` | 認証ポータルのログインページをHTTPSで取得 |

追加で以下の機能があります。

- 毎日、指定時刻に外部への疎通を確認します。[実行時刻の設定と判定条件](docs/diagnostics.md#指定時刻の疎通確認)
- 液晶は測定時に自動点灯し、結果を一定時間表示してから消灯します。

## Documentation

- [セットアップ](docs/setup.md) — ビルド、LCD配線、初回の乱数登録、RTC・NTP
- [ネットワーク診断](docs/diagnostics.md) — `CHECK` と `RUN` のログ、エラーの意味、定時確認
- [認証ポータルへのログイン](docs/portal-login.md) — USBからのログイン、認証情報の登録・削除、長押し操作
- [テストと実機結果](docs/testing.md) — テストの実行方法と認証前後の挙動

## 開発元

e2 studio設定とLCDのフォントは既存の [GR-SAKURAプロジェクト](https://github.com/k-motohashi51/sakura-minecraft) をもとにしています。起動コード、Arduinoコア、Ethernet・T4・フラッシュドライバ、リンカスクリプトはRenesasの公式ZIPから取り込みます。USB受信バッファ、EthernetのDMA、フラッシュ操作、RTCの起動条件などの調整は取り込み時に適用します。[基板用の変更](tools/adapt_board.sh)

TLSにはMbed TLS 3.6.8を使い、ルート証明書をファームウェアに組み込んでいます。[Mbed TLS 3.6.8](https://github.com/Mbed-TLS/mbedtls/releases/tag/mbedtls-3.6.8)・[ISRG Root X1](https://letsencrypt.org/certificates/)

## 第三者コードのライセンス

| 対象 | 配布元の表記 |
| --- | --- |
| ArduinoコアとRX63N用コードのうちLGPL表記のあるファイル | LGPL 2.1以降。[同梱のライセンス本文](licenses/LGPL-2.1.txt) |
| SPIライブラリ | GPL 2またはLGPL 2.1を選択可能。取り込み後の `arduino/lib/SPI/SPI.h` に記載 |
| Arduinoコアの `Udp.h` | MIT。取り込み後の `arduino/core/Udp.h` に著作権表示と許諾条件を記載 |
| Mbed TLS | Apache 2.0またはGPL 2.0以降。ビルド時に取得する配布物に両方の本文が含まれます。[上流のLICENSE](https://github.com/Mbed-TLS/mbedtls/blob/mbedtls-3.6.8/LICENSE) |

Renesas製のT4、Ethernet、USB、フラッシュドライバの利用条件は、公式配布物の各ソースに記載されています。[Renesasの配布ページ](https://www.renesas.com/ja/products/gadget-renesas/boards/gr-sakura/sakura-sketch)・[ソースが参照する追加条件](https://www.renesas.com/disclaimer)
