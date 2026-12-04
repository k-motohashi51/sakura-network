# ネットワーク診断

## CHECKで外部接続を確認する

基板をルーターのLANにつなぎ、液晶の点灯中に青ボタンを短く押します。USBで確認する場合は、115200 baudのシリアルモニターで次の1行を入力し、Enterを押します。

```text
CHECK
```

| 液晶 | USBの結果 | 意味と次の操作 |
| --- | --- | --- |
| `ONLINE` | `ACCESS ONLINE https-204` | 証明書を検証した外部サーバーからHTTP 204を受信しました。 |
| `CAPTIVE` | `ACCESS CAPTIVE …` | 指定ポータルへの転送、またはHTTP 511の認証要求を受信しました。511の場合は要求元を特定できないため、利用中の回線のポータルを確認します。 |
| `UNKNOWN` | `ACCESS UNKNOWN` | 外部への疎通を確認できませんでした。液晶のLINK行から順に、測定が止まった箇所を確認します。 |

### UNKNOWNのときに見る箇所

| 液晶の行 | 確認すること |
| --- | --- |
| LINK | `DOWN` や `LINK TIMEOUT` なら、ケーブルとルーターのLANポートを確認します。挿し直すと、リンク確立後に自動で再測定します。 |
| DHCP | LAN側のIPアドレスが出れば取得済みです。タイムアウトならルーターのDHCP設定を確認します。 |
| NTP | `SYNCED` は時刻取得成功、`FAILED` は取得失敗、`-` は未実行です。HTTPS行が `TLS FAIL TIME-UNSET` ならRTCの時刻を確認します。[RTCとNTP](setup.md#rtcとntp) |
| DNS | アドレスが出れば名前解決は成功です。タイムアウトなら、DHCPで通知されたDNSサーバーへの疎通を確認します。 |
| HTTPS / HTTP | HTTPSで疎通を確認できない場合、接続先とリンクが利用できればHTTPでもポータルの案内を調べます。両方の `TCP TIMEOUT CONNECT` は、回線が未認証のときにも通信障害のときにも出ることがあります。 |

USBログにエラーが出ている場合は、[表示ごとの確認箇所](#usbログで原因を調べる)を参照してください。

液晶が消灯中なら、青ボタンを1回押して離すと直前の結果を読めます。LED0の点滅は測定中、LED1は `ONLINE`、LED2は `CAPTIVE` または `WOULD LOGIN`、LED3は `UNKNOWN` です。

## RUNで認証ポータルのログインページを取得する

[接続先を登録](portal-login.md#接続先を登録する)した後、USBシリアルで次を送ります。

```text
RUN
```

`TLS OK`、`HTTP STATUS 200`、`HTTP OK` が順に出れば、証明書を検証して想定するログインページを取得できています。このページは認証前にも開けるため、外部への疎通は上の `CHECK` で確認します。

## 指定時刻の疎通確認

基板は毎日、指定時刻に外部への疎通を調べます。ログインの要否だけを先に確認するには、USBシリアルで次を送ります。当日の予定と実行記録は保持されます。

```text
PREVIEW
```

| 液晶 | 判定 | 実際の定時実行での動作 |
| --- | --- | --- |
| `ONLINE` | 外部HTTPSから204を受信 | 接続済みとして終了 |
| `WOULD LOGIN` | 2回とも外部疎通を確認できず、指定ポータルの証明書とログインフォームを検証できた | 登録済みの認証情報で1回だけ送信し、外部への疎通を再確認。未登録なら `SCHEDULE SKIP no-saved-login` で終了 |
| `UNKNOWN` | リンク、時刻、証明書、フォームなどを確認できなかった | 送信を見送り、USBの `SCHEDULE UNKNOWN` に理由を表示 |

`PREVIEW` では認証情報を送信しません。外部の確認先だけが停止した場合も `WOULD LOGIN` になることがあります。[認証情報の登録](portal-login.md#認証情報を登録して青ボタンでログインする)

### 毎日の実行時刻を設定する

1. `DailyCheck::defaultMinute` に、希望する現地時刻を午前0時からの経過分で指定します。タイムゾーンは `Europe/Berlin` で、夏時間に対応しています。[時刻設定の定義](../src/check_schedule.hpp)
2. ファームウェアを再ビルドし、基板に書き込みます。[ビルドと書き込み](setup.md#3-ファームウェアのビルド)

基板は指定時刻より前から有効なRTC時刻を読めている必要があります。指定時刻に別の通信が進行中なら、終了後にその日のうちに1回実行します。

### 当日だけ実行時刻を変更する

`HH:MM` を当日のこれからの現地時刻（24時間表記）に置き換えて、USBシリアルで送ります。

```text
SCHEDULE TODAY HH:MM
```

設定した時刻と `Europe/Berlin` が返れば完了です。`SCHEDULE FAIL clock` はRTC未設定、`SCHEDULE FAIL not-upcoming` は指定した分がすでに始まっているか、当日分を実行済みであることを示します。一時指定も当日分に数え、翌日または再起動後は既定時刻に戻ります。

## USBログで原因を調べる

| 表示 | 確認する箇所 |
| --- | --- |
| `DNS FAIL no-server` / `DNS TIMEOUT arp` | 前者はDHCPでDNSサーバーを取得できず、後者はLAN上の次の送信先が応答していません。ルーターの設定とLAN接続を確認します。 |
| `TCP FAIL no-gateway` / `TCP FAIL no-subnet-mask` | DHCPで取得したゲートウェイとサブネットマスクを確認します。 |
| `TCP TIMEOUT connect` / `TCP FAIL refused` | 宛先へのTCP接続がタイムアウトしたか、接続を拒否されました。ポータルと外部のどちらへの接続で発生したか確認します。 |
| `TLS FAIL time-unset` / `TLS FAIL certificate-time` | RTCのUTC時刻を確認します。時刻が正しければ証明書の有効期間も確認します。[時計の確認方法](setup.md#rtcとntp) |
| `TLS FAIL unprovisioned` | TLS用乱数の初回登録が必要です。[乱数の登録](setup.md#tls用の乱数を初回登録する) |
| `TLS FAIL hostname` / `TLS FAIL untrusted` | 接続先のホスト名と証明書の名前、または信頼するルートCAまでの証明書チェーンを確認します。 |
| `HTTP FAIL status` / `HTTP FAIL page-title` | 直前の `HTTP STATUS` と、ポータルが想定するログインページを返しているかを確認します。 |
| `TLS CLOSE` に `peer-alert-unconfirmed` / `reply-unconfirmed` | TLS終了通知の受信または返信を確認できなかった表示です。疎通の成否は `ACCESS` 行で確認します。 |
