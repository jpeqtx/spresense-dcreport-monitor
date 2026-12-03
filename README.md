# SPRESENSE 災危通報モニタ

SPRESENSE メインボード単体で、準天頂衛星みちびき（QZSS）の L1S 信号による災害・危機管理通報（災危通報）を受信し、日本語の平文で表示するファームウェアです。USB シリアル接続で、PC のシリアルモニタや、スマホのシリアルモニタアプリに表示します。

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

USB シリアルからのコマンドで表示を切り替えます。

- `help`：コマンド一覧
- `show`：現在の表示設定を一覧する
- `set <項目> on` / `set <項目> off`：表示項目のオンオフ
- `mode <名前>`：モードの切り替え（recommended、disaster、gnss、jalert、eew、full、min）
- `categories` / `priority` / `dcxclass`：カテゴリ、通報区分、DCX分類の絞り込み状態の表示と切り替え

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
