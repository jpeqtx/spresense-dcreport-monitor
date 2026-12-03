# SPRESENSE 災危通報モニタ

SPRESENSE メインボード単体で、準天頂衛星みちびき（QZSS）の L1S 信号による災害・危機管理通報（災危通報）を受信し、日本語の平文で表示するファームウェアです。USB シリアル接続で、PC のシリアルモニタや、スマホのシリアルモニタアプリに表示します。

**対象ハードウェア：SONY SPRESENSE メインボード CXD5602PWBMAIN1**

- MT43（災危通報）：気象庁防災情報の全12カテゴリ
- MT44（災危通報（拡張）／DCX）：Jアラート、Lアラート、自治体送信情報、海外組織情報

> XIAO ESP32S3 と組み合わせて LoRa（Meshtastic 互換）で送信する統合環境版は、別リポジトリで公開しています。
> [spresense-dcreport-Meshtastic](https://github.com/jpeqtx/spresense-dcreport-Meshtastic)

English version: [README.en.md](README.en.md)

## 特徴

- SPRESENSE メインボードだけで動作する。内蔵チップアンテナで L1S を受信できる（窓際で実証済み）
- 受信した通報をその場でデコードし、日本語の平文で表示する
- 表示項目は用途に合わせてオンオフできる（表示項目26項目＋書式2項目）。よく使う組み合わせはモードとして用意してある（recommended、disaster、gnss、jalert、eew、full、min の7種）
- カテゴリ別・通報区分（Rc）別・DCX分類別の絞り込み表示ができる
- 衛星の状態と自機位置の表示、GNSS による RTC 補正（UTC→JST）に対応

## 必要なもの

- SPRESENSE メインボード（CXD5602PWBMAIN1）
- 表示用の PC、または USB OTG 接続できるスマホ／タブレットとシリアルモニタアプリ（例：Serial USB Terminal）

## ソフトウェア

- Arduino SPRESENSE ボードパッケージ（3.4.7 で確認）
- 追加ライブラリ：QZSSDCX 1.0.0（MT44（DCX）のデコード用。ライブラリマネージャから導入。API の利用のみ）
- QZQSM ライブラリは、ローカルパッチを加えた形で `DcReportMonitorAll` フォルダに同梱しています（詳細は同フォルダの `PATCH-NOTES.md`）。ライブラリマネージャからの導入は不要です

## 使い方

1. `DcReportMonitorAll` を SPRESENSE に書き込む
2. USB で PC またはスマホと接続し、シリアルモニタを 115200 bps で開く
3. 受信した通報が日本語の平文で表示される

受信と重複判定は常時すべてを対象に行われます。コマンドで切り替えるのは「何を表示するか」だけです。モードを適用したあとに項目や絞り込みを変更すると、モード表示は custom になります。

### 基本コマンド

- `help`：コマンド一覧
- `show`：現在のモードと全項目の値を一覧する
- `status`：衛星・位置ブロックを1回だけ表示する
- `satellites period`：周期ブロックの間隔を表示する。`satellites period 300` で300秒に変更、`satellites period off` で周期表示を止める
- `<項目名>`：その項目の現在の値を表示する（例：`dcx.target`）

### モード

`mode <名前>` で、よく使う組み合わせをまとめて適用します。短い別名でも指定できます。

| モード | 別名 | 内容 |
|---|---|---|
| recommended | rec | おすすめの標準構成。起動時のデフォルト。通報は全文、DCXは要約で表示し、衛星ブロックは600秒周期 |
| disaster | dis | 通報優先の構成。DCXの対象地域も表示し、衛星表示は数だけにして静かにする。周期600秒 |
| gnss | gnss | 衛星・位置の診断用。衛星リストと位置の全項目を表示し、周期60秒 |
| jalert | jal | DCXのみ（J-ALERTとL-ALERT）。MT43は表示しない |
| eew | eew | 緊急地震速報（カテゴリ1）のみ |
| full | full | 全項目オンの完全出力 |
| min | min | 最小構成。通報は先頭行のみ、DCXは要約のみ |

### 表示項目の個別設定

`set <項目> on` / `set <項目> off` で、表示項目を1つずつ切り替えます。

| 項目 | 意味 |
|---|---|
| header | 通報のヘッダ行 |
| raw | 生の16進ダンプ（MT44、その他のMT） |
| qzqsm | $QZQSM センテンス |
| dcx.empty | DCX空メッセージの表示 |
| dcx.emptycount | DCX空メッセージの件数（周期表示） |
| dcx.library | DCXの案内情報（A9-A11） |
| dcx.area | DCXの対象地域（A12-A16、Ex3-Ex7） |
| dcx.target | DCXの対象（Ex1、Ex8/Ex9） |
| dcx.settings | DCXの設定情報（A17/A18、Ex2） |
| dcx.meta | DCXの分類・SD・Vn・生のA1-A8 |
| satellites.count | 衛星数（可視／使用） |
| satellites.systems | システム別の衛星数 |
| satellites.list | 衛星ごとの行 |
| satellites.elevation | 仰角（衛星リスト内） |
| satellites.azimuth | 方位角（衛星リスト内） |
| satellites.signal | C/N（衛星リスト内） |
| position.time | 時刻（JST、周期ブロック） |
| position.fix | 測位モードと種別 |
| position.used | 使用衛星数 |
| position.latitude | 緯度 |
| position.longitude | 経度 |
| position.altitude | 高度 |
| position.velocity | 速度 |
| position.direction | 進行方向 |
| position.dop | DOP値 |
| position.data | 位置データの有無 |

書式の項目は値で切り替えます。

- `set report.format full` / `first` / `off`：MT43の表示形式（全文／先頭行のみ／表示しない）
- `set dcx.format summary` / `full` / `off`：MT44（DCX）の表示形式（要約／全項目／表示しない）

### 絞り込み（カテゴリ・通報区分・DCX分類）

いずれも `all`（全部）、`only`（指定したものだけ）、`add`（追加）、`remove`（除外）の形で指定します。

- `categories`：MT43のカテゴリ。番号は 1＝緊急地震速報、2＝震源、3＝震度、4＝南海トラフ地震、5＝津波、6＝北西太平洋津波、8＝火山、9＝降灰、10＝気象、11＝洪水、12＝台風、14＝海上（7と13は未使用）
  - 例：`categories only 1,5`、`categories add 5`、`categories remove 12`
- `priority`：MT43の通報区分。`maximum`（最優先）、`priority`（優先）、`regular`（通常）、`training`（訓練・試験）。番号 1、2、3、7 でも指定できる
  - 例：`priority only regular`、`priority remove training`
- `dcxclass`：DCXの分類。`lalert`（L-ALERT）、`jalert`（J-ALERT）、`local`（自治体送信情報）、`outside`（海外組織情報）
  - 例：`dcxclass only jalert`、`dcxclass add lalert`

### 設定の例

- 緊急地震速報だけを見たい：`mode eew`
- J-ALERTとL-ALERTだけを見たい：`mode jalert`
- 全部を完全な形で出したい：`mode full`
- おすすめ構成で、津波だけに絞りたい：`mode recommended` のあと `categories only 5,6`
- 訓練・試験の通報を出したくない：`priority remove training`

## 注意

SPRESENSE の UART（Serial2、JP1 の2番・3番）は **1.8V 系**です。本ファームウェアは USB シリアルで使うため変換は不要ですが、Serial2 に外部機器を接続する場合は、相手が 3.3V 系なら必ずレベル変換を入れてください。電圧超過でチップセットを破損するおそれがあります。変換回路の実例は統合環境版のリポジトリ（spresense-dcreport-Meshtastic）にあります。

## 仕様と参考資料

- IS-QZSS-DCR-017（災危通報の仕様、MT43）
- IS-QZSS-DCX-004（災危通報（拡張）の仕様、MT44 と CAMF）
- IS-QZSS-L1S-009（L1S 信号の仕様）

いずれも内閣府みちびき公式サイトの「パフォーマンススタンダード及びユーザインタフェース仕様書」ページで公開されています。

災危通報は L1S 信号（250 bps）で、4秒間隔で MT43 か MT44 のどちらか一方が配信されます。配信情報が無い時はヌルメッセージ（MT63）や DCX の空メッセージが流れます。

## ライセンス

このファームウェア自体は MIT License です（[LICENSE](LICENSE)）。

QZQSM ライブラリは BSD 3-Clause License（Copyright (c) 2019, baggio63446333）で、`DcReportMonitorAll` フォルダに同梱しています。QZSSDCX ライブラリは MIT License（Copyright (c) 2024 Switch Science）で、API の利用のみです。詳細は [NOTICE.md](NOTICE.md) を参照してください。
