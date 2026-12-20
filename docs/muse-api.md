# Muse 照明API v1

## 接続と認証

このリポジトリに含まれるのは CoreS3 上で動く HTTP API。LAN 内のクライアントから直接利用できる。外部アプリから中継サービスを経由する構成も可能で、その場合は中継サービスを別途用意する。

- 接続先は CoreS3 の LAN 内アドレス、ポートは Alexa と共用の TCP 80。Wi-Fi 接続時と再接続時に、`src/main.cpp` の `MDNS.begin` で指定した名前を mDNS に登録する。名前に `.local` を付けて解決できない場合は、同名の機器やマルチキャストの制限を確認する。
- `include/muse_secrets.example.h` を Git 管理外の `include/muse_secrets.h` にコピーし、`MUSE_API_KEY` に専用のランダムなキーを設定してビルド・書き込みする。クライアントは安全な保管先からキーを読み出し、各要求の `X-API-Key` ヘッダーに設定する。コマンド引数やログには残さない。
- キーが空なら既定で無効。空キーかつ `MUSE_ALLOW_UNAUTHENTICATED = true` のときだけ認証なしで有効になる。
- HTTP ではキーや照明状態、予定が平文で流れる。信頼できる LAN 内で使い、外部公開やポート転送は行わない。中継を使う場合も、ヘッダーや状態応答をログに記録しない。

以下の時刻と状態はすべて架空の例。

## 状態取得

`GET /muse/v1/state` の200応答例

```json
{
  "nowJst":"15:15",
  "kitchen":{"power":"on","brightness":100,"confirmed":true,"busy":false},
  "living":{"power":"on","brightness":null,"color":null,"confirmed":false,"busy":false},
  "automation":{"enabled":true,"wake":"07:15","work":"16:30","bed":"22:15",
    "next":{"time":"16:30","daysAhead":0,"action":"evening"}}
}
```

時刻は日本時間。未同期なら nowJst と next は null。無効時も next は null。daysAhead は今日からの日数。次の予定は wake_ramp（起床・段階増光）、full（最大）、evening（終業）、dim（就寝前減光）、kitchen_night_living_min（キッチン常夜灯・リビング最小）、night（常夜灯）、off（消灯）。詳細は[自動制御](automatic-lighting.md)を参照。

power は on / night / off / unknown。未確認の数値は null。confirmed は全項目に推定値があり送信中でない場合のみ true。実際の受光や外部操作は検出できない。

## 操作・補正・校正

部屋名は kitchen または living。本文には `Content-Type: application/json` を付け、512バイト以内とする。手動操作と同様、対象の保留中の予定を取り消し、次の自動変更まで維持する。

| POST の例 | 本文例 | 動作 |
|---|---|---|
| `/muse/v1/lights/living` | `{"preset":"full","brightness":60,"color":40}` | 全灯後に明るさ・色を指定 |
| `/muse/v1/lights/kitchen` | `{"power":"off"}` | 消灯 |
| `/muse/v1/lights/living/sync-state` | `{"brightness":60}` | 赤外線を送らず指定項目だけ補正して保存 |
| `/muse/v1/lights/kitchen/calibrate` | `{}` | **実際に点灯中に実行**。明るくする信号4回で100%に合わせる |
| `/muse/v1/lights/living/calibrate` | `{}` | 全灯1回で両軸100%に合わせる |

操作は power（on / off）、brightness、color（リビングのみ）、preset（full / usual / night）のいずれかを指定。off と night は各々単独で使う。usual はリビングの「普段」で両軸が未確認になる。キッチンの full は最大調光。明るさを併記すると指定値を優先。調光・調色だけでも点灯する。補正は preset 以外が対象。指定項目を既知として扱い、未指定の未確認値は残す。

数値は整数0〜100を20刻みに丸める（中間は上）。キッチンの下限は20%、リビングの0%は最小点灯。色は0%が最暖色、100%が最も白い。消灯には off を使う。

操作成功時の200応答例

```json
{"sent":true,"saved":true,"state":{"power":"on","brightness":60,"color":40,"confirmed":true,"busy":false}}
```

補正または送信不要時の200応答例

```json
{"sent":false,"state":{"power":"on","brightness":60,"color":40,"confirmed":true,"busy":false}}
```

送信時は共通キューの処理完了まで応答を待つ。sent は全信号の送信成功、saved は結果の保存成功を表す。ローカル調光・調色の400と応答タイムアウトでは既存の1分間隔・最大5回の再送があり、待ち時間は数分以上になる場合がある。切断後も処理は続くため、再要求前に状態を確認する。

## エラーと実機確認

例は HTTP 409 `{"error":"busy"}`。400 invalid_request、401 unauthorized、403 disabled、404 path、405 method、409 busy / unconfirmed、500 storage、502 transmission、503 unavailable（設定・時刻・保存・キュー等で受付不可）。送信後の失敗には state、sent、saved も付く。途中失敗では一部の信号が既に出ている場合がある。

実機で以下を確認する。

- 無効時・キーなし・誤キー・正しいキーの応答と、時刻同期前後の予定表示。
- 送信中のHTTP接続維持、同室の409、別室の操作、タッチとAlexaの検出・操作、再送中の切断後の状態取得。
- 両室の点灯・消灯・調光・プリセットとリビングの調色、校正の実信号、補正時の無送信と再起動後の復元。
- 次回予定への復帰、送信失敗時の応答と未確認表示。
