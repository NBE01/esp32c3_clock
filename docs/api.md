# REST API

USB給電で本体をWeb設定モードにしたとき、SoftAPの `http://192.168.4.1/` で利用できます。SoftAPのパスワードで接続を認証します。APIのHostは `192.168.4.1`。変更要求には `GET /api/config` から得た `X-CSRF-Token` ヘッダーを付けます。Originが送られる場合は `http://192.168.4.1` と一致する必要があります。クロスサイトからの変更は拒否します。PUTは `Content-Type: application/json` のフラットなJSONオブジェクトが必須です。未知・重複フィールド、不正な型や範囲を拒否します。引数のないPOSTは空ボディまたは `{}` を受け付けます。

| メソッドとパス | 内容・入力 |
| --- | --- |
| GET `/api/status` | `version`, `epoch`, `timeValid`, `alarmState`, `alarmEnabled`, `nextAlarm`, `snoozeSeconds`, `snoozeCount`, `audioOn`, `usbPowered`, `wifiState`, `ntpResult`, `lastNtpSync`, `configSeconds`, `storageError` |
| GET `/api/config` | `csrfToken`, `maxIntensity`, `alarm`, `led`, `audio`, `display`, `behavior`, `wifi`。Wi-Fiパスワードは `hasPassword` のみ |
| PUT `/api/led` | `enabled`, `brightness`（0〜`maxIntensity`）, `preEnabled`, `preMinutes` |
| PUT `/api/audio` | `enabled`, `volume`（0〜100%）, `pattern`（0 単音、1 2連、2 低音・高音）, `preEnabled`, `preMinutes` |
| PUT `/api/display` | `enabled`, `brightness`（0〜`maxIntensity`） |
| PUT `/api/behavior` | `snoozeEnabled`, `snoozeMinutes`（0/5/10/15）, `ringMinutes`（1/3/5/10） |
| PUT `/api/wifi` | `ssid`（32バイト以内）, `ntp`（ホスト名またはIPv4アドレス）, 任意の `password`（省略時は維持。空で消去） |
| PUT `/api/time` | `epoch`（秒。JST 2024〜2037年の範囲） |
| POST `/api/test/led` | 保存済み輝度で全ドット点灯、5秒 |
| POST `/api/test/audio` | 保存済みパターン・音量で試聴、3秒 |
| POST `/api/test/stop` | 出力テストを停止 |
| POST `/api/ntp/sync` | 設定モード終了後に同期 |
| POST `/api/config/reset` | 光・音・表示・通信・動作の設定を初期化。アラーム登録・発動履歴・現在時刻を保持 |
| POST `/api/config/exit` | 設定モードを終了 |

`preMinutes` は0/5/10/15/30。0または `preEnabled: false` では事前動作を行いません。テストは待機中のみ受け付け、光・音のアラーム有効フラグとは独立します。アラームが開始するとテストを中断します。バッテリー駆動中はHTTPサービスが停止します。

登録の `alarm` は `enabled`, `hour`, `minute`, `weekly`, `days`（日曜がビット0）, `onceAt`（単発の時刻、未予約なら0）の読み取り専用オブジェクトです。旧 `PUT /api/alarm` とアラーム停止・スヌーズAPIは404になります。登録・停止・スヌーズは本体ボタンで操作します。

成功した変更は `200 {"ok":true}`。代表的なエラーは400（形式・範囲）、403（Host・Origin・トークン）、404（未定義）、409（動作中の出力テスト）、413/431（サイズ超過）、500（保存失敗・時刻補正失敗）です。
