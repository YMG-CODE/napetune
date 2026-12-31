# Napetune firmware prototype

CoreS3 Lite・Core2（USB CS＝G19）共通の開発用ファームウェアソースです。
TUNING、STORY、DEMO、LOUNGE、HANGARとGLASS2連携を含みます。

- [プロジェクト概要・画面](../README.md)
- [機種別ファームウェアのダウンロード](../docs/firmware.md)
- [導入方法](../docs/getting-started.md)
- [配線・対応機種の確認範囲](../docs/hardware.md)
- [SDカードの使い方](../docs/sd-card.md)

VSCode + PlatformIOでこのフォルダーを開いてください。既定環境は `m5stack-cores3-lite-app` です。
書き込み用バイナリは[GitHub Releases](https://github.com/YMG-CODE/napetune/releases/tag/v0.1.0-prototype.2)で配布しています。

両機種ともこのフォルダーからビルドできます。Core2は `m5stack-core2-usb-cs19` を選択します。
公開済みv0.1.0-prototype.2のCore2バイナリを再現する場合だけ、リリース添付の`core2-demo/`を使用してください。
この開発ソースには、そのリリース以降の入力・コンフィグ・GLASS2修正が含まれます。
今後はCoreS3 Liteを主体に開発します。

## CoreS3 Lite 開発版

ホームに自由飛行モード「FREE FLIGHT」と「CONFIG」を追加しました。ホームを右にフリックしても設定を開けます。項目を選んで EDIT で編集し、APPLY で確定、CANCEL で取り消します。

- NAPE PRO は USB ドングルの入力、BUTTONS は本体の A・B・C を設定します。
- KEYBOARD → KEY SCAN では、対応する UART キーボードのキーを押して割り当てを選べます。対象は32入力です。キーボード側の対応ファームは別途必要です。
- SYSTEM → PC SEND (GAMING) の初期値は OFF です。CONFIG 中も PC への送信停止を要求します。旧ファームや通信断では PC にも入力されることがあるため、スキャン前に PC NOW: MUTED を確認してください。

上記はソースからビルドする開発版の機能です。既存の配布 ZIP は更新されていません。Core2 用の従来の処理は `src/core2_demo/` に分け、PlatformIO の環境ごとに選択しています。

## ライセンスと参加

独自の対象コードは[MIT](LICENSE)。物語・キャラクター等は[作品素材の利用条件](CONTENT_LICENSE.md)で扱い、MIT対象外です。
[適用範囲](LICENSE_SCOPE.md) / [素材一覧](CONTENT_MANIFEST.json) / [第三者ライセンス](THIRD_PARTY_NOTICES.md)

不具合・改善案はIssue、コード変更はPull Requestで受け付けます。
投稿するコードは適用範囲に従いMITで提供してください。作品素材の追加・変更は事前に相談してください。
公式・公認と誤認させる表示は行わないでください。
