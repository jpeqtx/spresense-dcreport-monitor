# Changelog

## 2026-12-03 - README にコマンドの使い方を追記

- モード7種の内容、表示項目26項目の個別設定（`set`）、書式項目（`report.format`、`dcx.format`）、絞り込み（`categories`、`priority`、`dcxclass`）の使い方と設定例を、README（日英）に明記した

## 2026-12-03 - SPRESENSE 単体・USB シリアル用に再編

- 統合環境（`DcReportReceiverUart` / `DcReportManagerTx`）を新リポジトリ [spresense-dcreport-Meshtastic](https://github.com/jpeqtx/spresense-dcreport-Meshtastic) へ分離した
- `DcReportLoraTx` と `DcReportMonitorAllUart` を削除した
- 本リポジトリは、SPRESENSE 単体で USB シリアル接続で使うモニタ `DcReportMonitorAll` 専用となった

## 2026-12-03 - 新構成ペア DcReportReceiverUart / DcReportManagerTx を追加

- `DcReportReceiverUart` v1.0 を追加。SPRESENSE 側の受信専用スケッチ。受信した全フレームを `$QZQSM` センテンスとして Serial2 と USB へ出力する
- `DcReportManagerTx` v1.3 を追加。XIAO ESP32S3 側でデコード、重複判定（内容キー＋MT43カウンタマスク）、優先度付き送信キュー（同一イベントのグループ化、送信順序の確定、緊急電文の割り込み送信）、定時再送（0・6・9・12・15・18・21時 JST）、MQTT 直接送信、OTA 書き換え、フラッシュログ（2世代保持）を行う
- ハートビートの送信枠は、タイムゾーン確定後にのみ壁時計スケジュールで決まるよう修正（再起動直後に UTC 解釈で誤った時刻へ送信する不具合の修正を含む）
- Wi-Fi 設定は `wifi_config.h` に分離し、リポジトリには空のテンプレートのみを含む

## 2026-11-29 - 連携スケッチ DcReportMonitorAllUart / DcReportLoraTx を追加

- `DcReportMonitorAllUart` v1.2 を追加。`DcReportMonitorAll` v1.2 の全機能＋全出力の Serial2 ミラー（`serial2 on/off`）。QZQSM 1.4.0 をパッチ付きで同梱
- `DcReportLoraTx` v2.1 を追加。XIAO ESP32S3 ＋ Wio-SX1262 で UART 受信した通報を Meshtastic 互換 LoRa（チャンネル DCR）で送信。優先キュー、警報出力（D1）、MQTT 直接送信、OTA 書き換え、送信文面の空行除去に対応
- `DcReportMonitorAll` にも QZQSM の同梱（パッチ付き）を同期。ライブラリマネージャからの QZQSM 導入が不要になった
- README に連携時の配線と、双方向の電圧レベル変換が必須である旨（SPRESENSE 1.8V 系／XIAO 3.3V 系、直結厳禁）を明記

## v1.2 - 2026-11-29

人命に関わる情報の取りこぼしを無くすための改修。

- 重複抑制を生メッセージの内容キー方式に全面変更（MT43／MT44 とも履歴20件）。再送はビット単位で同一（プリアンブルと CRC を除く）なので、内容が1ビットでも変われば新しい通報として必ず表示する
- MT43：従来の「整形済み文面の比較」では文面に出ない項目（通報区分 Rc、津波の到達日付区分、高さ 5〜507 の大半など）の変化を検出できず、続報・訂正を取りこぼす恐れがあった
- MT44：照合範囲を公式仕様 IS-QZSS-DCX-004 の重複判定方法（MT と CAMF〜EM の一致）に変更。従来キーは EM 末尾が欠け、逆に衛星識別 SD を含んでいたため、約1分に1回差し込まれる SDMT=1 の再送を二重に表示していた
- 重複の有効期間をカテゴリ別に導入（配信終了条件に準拠。緊急地震速報5分、震源・震度2時間、台風3時間、その他24時間）。期間を過ぎた同一ビットは新しい通報として扱う
- 表示項目 `qzqsm` を追加（IS-QZSS-DCR-017 4.3 の標準センテンス $QZQSM をフレームごとに出力。full モードでのみオン）
- 受信沈黙の警告を追加（L1S フレームが15分来なければ、周期ブロック／`status` ブロックに警告行を表示）

## v1.1 - 2026-11-10

- `status` コマンドを追加（衛星・位置ブロックを、要求した時に1回だけ表示）
- `satellites period` コマンドを追加（周期ブロックの間隔を表示・変更。off で周期表示を停止）
- モードごとに表示間隔を持たせた（recommended と disaster は600秒、gnss と full は60秒）。おすすめ設定の衛星表示間隔を60秒から600秒へ変更

## v1.0 - 2026-11-10

初公開版。SPRESENSE メインボード（内蔵アンテナ、窓際）での実機動作を確認。

- MT43（災危通報）の全12カテゴリを平文表示（QZQSM ライブラリ）
- MT44（DCX）のデコードを追加し、Jアラート、Lアラート、自治体送信情報、海外組織情報を表示（QZSSDCX ライブラリ）
- 重複抑制（MT43 はデコード済み履歴20件、MT44 は内容バイト照合）
- DCX 空メッセージの表示抑制と件数表示
- 衛星状態と位置情報の60秒周期表示
- 表示項目の全面的なスイッチ化（27項目＋書式2項目、カテゴリ選択、通報区分選択、DCX 分類選択）
- 用途別モード7種（recommended、disaster、gnss、jalert、eew、full、min）
- コマンド体系を引数方式に統一（set、categories、priority、dcxclass、mode、show、help）
