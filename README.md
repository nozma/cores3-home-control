# CoreS3 Home Control

M5Stack CoreS3 SE から Nature Remo を通じて照明を操作するファームウェアです。キッチンとリビングのタッチ操作、[時刻による自動制御](docs/automatic-lighting.md)、温湿度・明るさ・人感検知の24時間グラフを本体で利用できます。照明の状態は赤外線の送信結果から推定します。

起動時は[Museタブ](docs/habit-dashboard.md)で今日の習慣とアバターを表示します。未設定時は架空データのデモを利用できます。

## 利用の準備

本体のほかに、2.4 GHz の Wi-Fi、Nature Remo とそのアカウント、利用する機能に対応した機器が必要です。照明の電源操作と環境情報の取得にはインターネット接続と Remo の共通トークンを使います。

| 機能 | 用意するもの | `include/` 内のローカル設定 |
| --- | --- | --- |
| Wi-Fi 接続 | SSID とパスワード | `secrets.h` |
| Remo クラウド連携 | アクセストークン。キッチン照明には電源巡回・明・暗の信号送信 URL も必要 | `remo_secrets.h` |
| 環境グラフ | センサー搭載の Remo と、一意な機器登録名 | `environment_secrets.h` |
| リビング照明 | 家電 ID、「全灯」「普段」の信号送信 URL、[調光・調色用の赤外線信号](docs/remo-local-validation.md) | `living_secrets.h`、生成した `remo_local.h` |
| Alexa 音声操作 | 同じ LAN 上の Echo と Alexa アプリでの機器検出 | 照明と共通 |
| Museタブの同期 | [NAS配信サービス](nas/README.md)、Muse側の更新処理、読み取り用トークンとCA証明書 | `habits_secrets.h` |
| [Muse API](docs/muse-api.md)（初期状態は無効） | LAN 内のクライアントと専用キー。中継を使う場合は別途用意 | `muse_secrets.h` |

生成ファイルを除き、必要な `*.example.h` を表のファイル名にコピーして記入します。設定が空でもビルドできます。照明の信号と段階数は機種に合わせて確認してください。

環境グラフを使う場合は、既存環境でも `environment_secrets.h` の `REMO_ENVIRONMENT_NAME` に Remo の機器登録名を設定してください。完全一致する機器が1台のときだけ取得します。機器を変更しても本体の保存済み履歴は残ります。

ローカル設定、採取データ、ログ、認証情報を含むビルド成果物は共有しないでください。

[MIT License](LICENSE) · [フォントとアイコンのライセンス](licenses/)
