# 内蔵 REST API

ベースURLは `http://192.168.4.1` です。物理ボタンで開始した設定モード中に、SoftAPへ接続した1台から利用できます。設定画面は `GET /` で取得できます。OSの接続検出や未知の通常ページへのGETには、固定URLへの302を返します。

## リクエスト

- 更新はPUTまたはPOSTを使用します。変更前に `GET /api/config` でセッションの `csrfToken` を取得し、`X-CSRF-Token` ヘッダーに付けます。再接続して設定モードを開始し直すたびにトークンが変わります。
- `Host` は `192.168.4.1` または `192.168.4.1:80` です。`Origin` を送る場合は `http://192.168.4.1` を指定します。`Sec-Fetch-Site` を送る場合は `same-origin` のみ有効です。
- JSONを送る場合は `Content-Type: application/json` と `Content-Length` を付けます。PUTには下表のフィールドをまとめて送ります。POSTのボディは空か `{}` です。真偽値、整数、文字列を型どおりに指定します。未知のフィールドと重複フィールドは拒否されます。
- HTTP/1.0と1.1のリクエストを1接続につき1件扱います。ヘッダーは2,048バイト、ボディは1,024バイトまでです。受信期限は2.5秒、レスポンスの送信期限は1.5秒です。チャンク転送には対応していません。

## エンドポイント

| メソッド | パス | ボディ・動作 |
| --- | --- | --- |
| GET | `/api/status` | 動作状態 |
| GET | `/api/config` | `alarm`、`buzzer`、`led`、`rgb`、`wifi` の設定と `csrfToken` |
| PUT | `/api/alarm` | `enabled`、`hour` 0–23、`minute` 0–59、`weekly`、`days` 0–127、`snoozeEnabled`、`snoozeMinutes` 0/5/10/15 |
| PUT | `/api/buzzer` | `pattern` 0 NORMAL / 1 INTERMITTENT / 2 ESCALATING、`ringMinutes` 1/3/5/10 |
| PUT | `/api/led` | `enabled`、`brightness` 0–100、`pattern` 0 STEADY / 1 BLINK / 2 FADE、`preEnabled`、`preMinutes` 0/5/10/15/30 |
| PUT | `/api/rgb` | 全8フィールド必須: `enabled`、`red`/`green`/`blue` 0–255、`brightness` 0–100、`pattern` 0 STEADY / 1 BLINK / 2 FADE、`preEnabled`、`preMinutes` 0/5/10/15/30 |
| PUT | `/api/wifi` | `ssid`、`ntp`、任意の `password` |
| PUT | `/api/time` | `epoch` にUTCのUNIX秒。JSTで2024年1月1日以上、2038年1月1日未満 |
| POST | `/api/test/buzzer` | 保存済みのパターンで最大3秒鳴動 |
| POST | `/api/test/led` | 保存済みのパターン・輝度で最大5秒点灯 |
| POST | `/api/test/rgb` | 保存済みのRGB色・パターン・輝度で最大5秒点灯。待機中のみ |
| POST | `/api/test/stop` | テスト出力（ブザー、単色LED、RGB）のみ停止 |
| POST | `/api/alarm/stop` | 鳴動・スヌーズを解除。事前点灯中はその回をキャンセル |
| POST | `/api/alarm/snooze` | 鳴動中のみ操作可能。スヌーズ無効または5回実施済みなら停止 |
| POST | `/api/ntp/sync` | NTP同期を予約。設定モード終了後に試行 |
| POST | `/api/config/reset` | 設定とアラーム履歴を初期化し、出力を停止（RGBは無効の初期値） |
| POST | `/api/config/exit` | HTTP応答を送信してから設定モードを終了 |

`days` の bit 0 は日曜、bit 6 は土曜です。月曜から金曜は62です。曜日指定では1日以上を選択します。スヌーズ時間0分は無効です。LED無効、事前点灯無効、または事前点灯0分の場合は事前点灯を行いません。時刻が未確定の間は単発の新規予約や予定変更に409を返します。

RGBテープLEDは単色LEDと独立した出力で、初期状態は無効（`enabled=false`、R/G/B=255、輝度100%、STEADY、事前点灯無効）です。RGB輝度0–100%はR/G/B各色の比率を保って8ビットPWMデューティへ換算します。パターンは単色LEDと同じSTEADY/BLINK/FADEです。事前点灯は単色LEDまたはRGBのいずれかが有効で、その事前点灯が有効かつ0分以外の場合に開始します。RGB側の事前点灯はRGBの事前点灯設定に従って輝度を上げます。鳴動中のRGBは発動時スナップショットではなく現在のRGB設定を使用します。`PUT /api/rgb` はアラーム予定の状態を変更しません。`POST /api/test/rgb` はRGBが無効でも保存済みのRGB設定でテスト点灯できます。RGB追加前に保存された旧形式のNVS設定は読み込み時に移行され、既存のアラーム・Wi-Fi・NTPを保持したままRGBは無効の初期値になります。

SSIDはUTF-8で最大32バイトです。空にするとSSIDと保存済みパスワードを削除します。パスワードを省くと現在の値を保持し、空文字列を送るとオープンネットワーク向けに削除します。パスワードは印字可能なASCII 8〜63文字、または16進数64桁です。`ntp` はDNSホスト名またはIPv4アドレスです。`GET /api/config` はパスワードの有無を `wifi.hasPassword` で返します。`rgb` は `enabled`、`red`、`green`、`blue`、`brightness`、`pattern`、`preEnabled`、`preMinutes` を返します。

## ステータスと応答

| フィールド | 意味 |
| --- | --- |
| `version` | ファームウェアバージョン |
| `epoch`、`timeValid` | 現在のUNIX秒と時刻の確定状態 |
| `alarmState` | `IDLE`、`PRE_ALARM`、`RINGING`、`SNOOZE` |
| `alarmEnabled`、`nextAlarm` | 今後の予約の有効状態と次回UNIX秒。予定がなければ `nextAlarm` は0 |
| `snoozeSeconds`、`snoozeCount` | スヌーズ残り秒数とその回の使用回数 |
| `buzzerOn`、`ledOn`、`rgbOn` | 現在のPWM出力の有無。点滅・断続音の休止中やRGBデューティが全色0のときはfalse |
| `wifiState` | 現在の通信状態。このAPIにアクセスできる間は `CONFIG_MODE` |
| `ntpResult`、`lastNtpSync` | 起動後の最終NTP結果と最終成功のUNIX秒。成功前は0 |
| `configSeconds` | 操作をしない場合の設定モード残り秒数 |
| `storageError` | アラーム履歴を永続化できなかった場合はtrue |

変更成功時は200と `{"ok":true}` を返します。エラーは `{"error":"<識別子>"}` です。400は入力不正、403はホスト・オリジン・トークン不正、404は未知のAPIまたはメソッド、408は受信期限超過、409は状態との競合、413はボディサイズ超過、431はヘッダーサイズ超過、500は内部処理または保存エラーです。

設定モードの5分タイマーは有効な更新・操作と、設定モード内での物理ボタン短押しで延長します。自動ポーリング、DNS、接続検出、拒否された操作では延長しません。
