# 参考プロジェクト

[設計ノート一覧](README.md)

SDL や GLFW からはバックエンドを小さく保つ方法を、GTK からは C の入力コンテキストを、Qt や Chromium からは文書編集との双方向通信を学ぶ。以下の優先度は原案での調査上の位置づけを示す。

| プロジェクト | 参考にする部分 | 優先度 |
| --- | --- | --- |
| SDL3 | OS 別バックエンド、軽量な C API、ネイティブの候補 UI と自前描画の切り替え | 高 |
| GLFW の IME 拡張 | 小規模な IME 実装、ウィンドウとの接続 | 高 |
| Chromium | 高度な IME 処理、Windows TSF のテキストストアとアプリケーションの接続 | 高 |
| Qt Base | テキスト編集モデルとの連携、未確定と確定の区別、Linux のバックエンド切り替え | 高 |
| GTK `GtkIMContext` | C API でのキー入力、フォーカス、変換状態、周辺文字列の抽象化 | 高 |
| IngameIME_Win32 | TSF・IMM32、変換候補の取得 | 高 |
| Cim | GUI 非依存の設計、バックエンドの分離 | 中 |
| `libibus` | IBus との通信 | 中 |
| Fcitx5-gtk | Fcitx との通信 | 中 |
| `xcb-imdkit` | XIM プロトコルの実装 | 中 |

## 仕様とコードの参照箇所

| 対象 | 原案に挙がっている参照箇所 |
| --- | --- |
| Windows | Microsoft Learn の IMM32・TSF ドキュメント、SDL の `SDL_windowskeyboard.c`、Chromium の `ui/base/ime/win`、IngameIME_Win32 |
| macOS | Apple Developer Documentation の `NSTextInputClient`、SDL の `SDL_cocoakeyboard.m` |
| Linux | Wayland の `text-input-v3` 仕様、SDL の `SDL_waylandevents.c`、`libibus`、Fcitx5-gtk |
| 文書・入力コンテキスト | GTK の `GtkIMContext`、Qt の入力メソッドイベント、Chromium の TSF 実装 |
| 候補 UI | SDL Wiki の IME 関連設定 |
