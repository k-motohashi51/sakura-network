# セットアップ

## Build

### 1. ツールのインストール

以下の環境を用意し、RXツールチェーン（4）をe2 studioに登録しておきます。

| 番号 | 環境 | 動作確認済 |
|-----|-----|----------|
| 1 | macOS | 27.2.1（Apple Silicon / arm64） |
| 2 | Python | 3.14.5 |
| 3 | e2 studio | 26.7.0 |
| 4 | GCC for Renesas RX | 14.2.0.202607-GNURX |

### 2. SDKの取り込み（初回のみ）

初回はRenesasの [GR-SAKURA Sketch v223a Project File](https://www.renesas.com/ja/products/gadget-renesas/boards/gr-sakura/sakura-sketch) をダウンロードし、ZIPを展開せずにMacのターミナルで次を実行します。保存先に合わせてパスを変更してください。

```sh
python3 tools/prepare_board.py ~/Downloads/sakura-sketch-v223a-e2v7.zip
```

### 3. ファームウェアのビルド

ターミナルでビルドする場合：

```sh
make
```

ルートの `make` は既存の e² studio ビルドを実行し、同じビルドの `build/sketch.bin`、`build/sketch.elf`、`build/sketch.map` を用意します。station からは `./sakura build sakura-network` または Web IDE の Build を使えます。

e2 studioでビルドする場合：

1. 初回はMacのターミナルにて、`python3 tools/prepare_tls.py` を実行し、TLSライブラリを準備
2. e2 studioの **Existing Projects into Workspace** でプロジェクトのルートをインポート
3. `ReleaseBin` 構成を選んでビルドし、`ReleaseBin/sakura-network.bin` の生成を確認

### 4. ファームウェアへの書き込み

基板をUSBでMacにつなぎ、赤いRESETを押します。\
`GR-SAKURA` ドライブが表示されたら、ファームウェアを書き込みます。

```sh
cp -X ReleaseBin/sakura-network.bin /Volumes/GR-SAKURA/sketch.bin
```

書き込み後、ファームウェアが起動したら、Macのシリアルモニターで基板の `/dev/cu.usbmodem…` を115200 baudで開きます。

`PING` を入力してEnterを押し、基板から `PONG` が返ることを確認します。

station の Web IDE でこの版を更新する場合は、Board に Runtime と表示された状態で Build & Flash を押します。IDE が USB から `REBOOT_FIRMWARE` と改行を送り、基板が書き込みモードに移ります。初回など、基板上のファームウェアがこのコマンドに対応していない場合は、赤い RESET を押し、Refresh で Bootloader を確認してから実行します。更新後は送信可能なシリアル端末で `PING` に対して `PONG` が返ることを確認します。

### 5. 乱数の登録

初回は `PONG` を確認したらシリアルモニターを閉じ、[TLS用の乱数を初回登録する](#tls用の乱数を初回登録する) に進みます。

### 6. 接続先の登録とネットワークへの接続

認証ポータルと時刻サーバーをUSBから登録します。[接続先を登録する](portal-login.md#接続先を登録する)

基板のLANをルーターにつなぎます。外部HTTPSから204が返ればLED1が点灯し、液晶に `ONLINE` と表示されます。

## ILI9341の配線

MSP2807（ILI9341、320×240、横向き）の配線です。
基板と液晶の給電をすべて外し、次の表に従って液晶を基板に接続します。

| 液晶側 | GR-SAKURA |
| --- | --- |
| SCK / CLK | D13 |
| MOSI / SDI | D11 |
| CS | D10 |
| DC / RS | D9 |
| RESET | D8 |
| LED（バックライト制御） | D6 |
| VCC | 3.3 V |
| GND | GND |

[MSP2807](https://www.lcdwiki.com/2.8inch_SPI_Module_ILI9341_SKU:MSP2807) は基板上のトランジスタでバックライトを駆動し、D6のHIGHで点灯、LOWで消灯します。

## TLS用の乱数を初回登録する

基板をUSBでMacにつなぎ、シリアルモニターを閉じた後、Macのターミナルで登録ツールを実行します。

```sh
python3 tools/provision_rng.py
```

`RNG ready` が表示されれば登録完了です。登録済みの基板では、ツールが状態を表示して終了します。

ツールはMacのOS乱数から256ビットの初期値を生成し、画面やファイルに出力せずに基板へ転送します。登録後はUSBシリアルで状態と世代を確認できます。

```text
RNG?
```

基板は乱数の状態をデータフラッシュに保存し、起動ごとに更新します。初回登録時に予約領域が使用済みなら `flash-occupied` で停止します。

書き込み中断後の復旧はMac上でテストできます。[テストの実行方法](testing.md#macでテストを実行する)

## RTCとNTP

給電をすべて外してRTCが未設定になった場合、基板は次のリンク確立時にDHCPでDNSを取得し、時刻サーバーに順に問い合わせます。最初の有効な応答でRTCをUTCに設定すると、USBに `NTP OK`、LCDのNTP行に `SYNCED` が出て、元の操作が続きます。候補はUSBで登録した順に試します。候補を省略した場合はUSBから時刻を設定します。

基板は問い合わせ先のIP・ポート、応答モード、同期状態、stratum、要求ごとの乱数との一致、時刻範囲（2026～2099年）を確認します。

どの候補からも時刻を取得できない場合は `NTP FAIL no-time` が出ます。次の青ボタン短押しや `RUN` で再試行できます。乱数が未登録なら `NTP FAIL rng` と表示されます。RTCに有効な時刻がある間は、以後の確認でNTPを省略します。SNTP応答と2036年の秒カウンターの繰り上がりはMac上でテストできます。[テストの実行方法](testing.md#macでテストを実行する)

### USBから時刻を手動で設定する

Macのターミナルで現在のUnix秒を含む設定コマンドを生成します。

```sh
date -u '+TIME %s'
```

出力された1行をUSBシリアルに貼り付けてEnterを押します。基板が内蔵RTCに設定し、`TIME UTC …Z` を返します。

現在のUTC日時を読み返すには、USBシリアルに `TIME?` コマンドを送ります。

| 応答 | 意味 |
| --- | --- |
| `TIME UTC …Z` | 内蔵RTCから読み出したUTC日時 |
| `TIME UNSET` | RTCが未設定。次のDHCP成功時にNTPを試す。USBからの手動設定も可能 |
| `TIME FAIL input` | Unix秒が10進整数の形式または対応範囲外。設定済みの時計はそのまま動作 |
| `TIME FAIL rtc` | RTCの初期化・設定・読み出しに失敗 |

RTCが扱える年は2000年から2099年までです。給電中の再起動では、動作中のRTCの日付・曜日とカウンターの進みを確認して時計を引き継ぎます。

### 再起動後の時計を確認する

1. 時刻を設定した状態でUSB給電を保ち、赤いRESETを押して同じファームウェアを起動します。
2. USBシリアルの `TIME?` コマンドで、再設定せずにUTC日時が返ることを確認します。

### 電源断後の自動同期を確認する

1. LANケーブルを抜き、基板の給電をすべて外してから電源を入れ直します。
2. USBシリアルの `TIME?` コマンドで、`TIME UNSET` が返ることを確認します。
3. LANケーブルを接続し、USBの `NTP OK` またはLCDの `SYNCED` を確認します。
