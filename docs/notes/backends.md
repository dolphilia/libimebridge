# プラットフォーム別バックエンド

[設計ノート一覧](README.md)

## 実装候補

| バックエンド | 実装言語 | 主な依存先 | 難易度 | 優先度 |
| --- | --- | --- | --- | --- |
| Windows IMM32 | C | Win32、IMM32 | 中 | 高 |
| Windows TSF | C++ | Win32、COM | 非常に高い | 高 |
| macOS AppKit | Objective-C | AppKit | 中〜高 | 高 |
| Linux X11 | C | Xlib または XCB | 中 | 高 |
| Linux Wayland | C | `libwayland-client` | 中〜高 | 高 |
| Linux IBus | C | `libibus` または D-Bus | 中 | 中 |
| Linux Fcitx | C | FcitxGClient または D-Bus | 中 | 中 |
| Mock | C | なし | 低 | 高 |

難易度は、周辺文字列や再変換を含む編集機能まで想定した原案の相対評価。実装順序は [開発ロードマップとテスト](roadmap.md) を参照。

## Windows

まず IMM32 で基本の入力を実装し、最終的には TSF を主要バックエンドとする。IMM32 は互換バックエンドとして位置づける。

### IMM32

| API・メッセージ | 用途 |
| --- | --- |
| `ImmGetContext` | 入力コンテキストの取得 |
| `ImmGetCompositionStringW` | 変換中・確定文字列の取得 |
| `ImmGetCandidateListW` | 変換候補の取得 |
| `ImmSetCandidateWindow` | 候補ウィンドウの位置指定 |
| `WM_IME_STARTCOMPOSITION` | 変換開始 |
| `WM_IME_COMPOSITION` | 変換内容の更新 |
| `WM_IME_ENDCOMPOSITION` | 変換終了 |
| `WM_IME_NOTIFY` | 状態変更の通知 |

### TSF

| COM インターフェース | 用途 |
| --- | --- |
| `ITfThreadMgr` | スレッド単位の TSF 管理 |
| `ITfDocumentMgr` | 文書と入力コンテキストの管理 |
| `ITextStoreACP` | テキストの読み書き |
| `ITextStoreACPSink` | テキスト変更などの通知 |
| `ITfContextOwnerCompositionSink` | 変換状態の監視 |
| `ITfUIElementSink` | 候補一覧などの UI の監視 |
| `ITfKeystrokeMgr` | キー入力の処理 |

TSF では、テキストストアのロックと、ロックに関係するコールバックの再入を扱う。キー処理は、メッセージがウィンドウプロシージャに届く前のメッセージループにも接続する。

### Win32 の組み込み例

既存の `HWND` をサーフェスに接続し、ウィンドウプロシージャでメッセージを渡す。以下は呼び出し方の案。

```c
/* サーフェスの初期化時 */
ime_win32_attach(runtime, hwnd, &surface);

/* アプリケーションのウィンドウプロシージャ内 */
LRESULT result;
if (ime_win32_handle_message(surface, msg, wparam, lparam, &result)) {
    return result;
}
/* アプリケーション側の通常処理を続ける */
```

## macOS

AppKit の `NSTextInputClient` を実装する Objective-C クラスを用意し、`NSView` とファーストレスポンダーを介して共通コアに接続する。

```objective-c
@interface IMEBridgeView : NSView <NSTextInputClient>
{
    ime_context *context;
}
@end
```

`setMarkedText`、`insertText`、`selectedRange`、`firstRectForCharacterRange` などの要求を共通コアに伝える。組み込み方法として、ライブラリが入力用ビューを提供する方法と、既存の `NSView` が関連メソッドを転送する方法を想定する。SDL の専用入力ビューは前者の参考になる。

## Linux

ウィンドウシステムと入力メソッドフレームワークの組み合わせに応じて接続方法を選ぶ。入力メソッドエンジンの例には Mozc、Anthy、Rime がある。

| 接続方法 | 方針 |
| --- | --- |
| X11 / XIM | Xlib の XIM API を利用する。XCB を採用する場合は `xcb-imdkit` が参考になる。 |
| Wayland / `text-input-v3` | `wayland-scanner` で生成したコードを使い、`zwp_text_input_v3` に接続する。コンポジターがこのプロトコルに対応する場合は、コンポジターを介して入力メソッドを使う。 |
| IBus | `libibus` または D-Bus で IBus と通信する。 |
| Fcitx | FcitxGClient または D-Bus で Fcitx と通信する。 |

自動選択と明示選択を用意する。設定値の案は `IME_BACKEND_AUTO`、`IME_BACKEND_XIM`、`IME_BACKEND_WAYLAND`、`IME_BACKEND_IBUS`、`IME_BACKEND_FCITX`。二重入力を防ぐため、入力コンテキストごとに一つのバックエンドを有効にする。

## ネイティブ接続に必要な情報

| 環境 | 接続に必要なもの |
| --- | --- |
| Win32 | `HWND`、ウィンドウプロシージャ、メッセージループ |
| macOS | `NSView`、レスポンダー、`NSEvent` |
| X11 | `Display`、`Window`、`XEvent` |
| Wayland | `wl_display`、`wl_surface`、`wl_seat` |
| IBus・Fcitx | D-Bus 接続、キーイベント、イベントループ |

OS 固有の処理は初期化時とイベント処理時の接続口に集約する。Wayland ではコンポジターがキー入力を処理するため、アプリケーションは `text-input-v3` の入力状態と通知を扱う。

## 機能差と実行時の判定

次の表は設計時点の目安。○は仕組みがある、△は部分的または環境依存、—は一般的な公開 API で対象機能の提供が想定されていないことを示す。

| 機能 | IMM32 | TSF | macOS | XIM | Wayland v3 |
| --- | :---: | :---: | :---: | :---: | :---: |
| 確定文字列 | ○ | ○ | ○ | ○ | ○ |
| 未確定文字列 | ○ | ○ | ○ | △ | ○ |
| 未確定文字列の属性 | ○ | ○ | ○ | △ | △ |
| 候補表示位置 | ○ | ○ | ○ | △ | ○ |
| 周辺文字列の参照 | △ | ○ | ○ | △ | ○ |
| 文書の範囲置換 | △ | ○ | ○ | △ | △ |
| 変換候補一覧の取得 | △ | △ | — | — | — |
| 候補 UI の自前描画 | △ | △ | — | — | — |

実際に利用できる機能は OS、バックエンド、接続中の IME で変わり得るため、API ではコンテキストごとの機能フラグで表す。

| 領域 | 機能フラグの案 |
| --- | --- |
| 未確定文字列 | `IME_CAP_PREEDIT`、`IME_CAP_PREEDIT_ATTRIBUTES` |
| 文書・座標 | `IME_CAP_SURROUNDING_TEXT`、`IME_CAP_REPLACE_TEXT`、`IME_CAP_TEXT_GEOMETRY` |
| 候補・入力モード | `IME_CAP_CANDIDATE_LIST`、`IME_CAP_CANDIDATE_SELECTION`、`IME_CAP_INPUT_MODE` |
| 候補 UI | `IME_CAP_NATIVE_CANDIDATE_UI`、`IME_CAP_CUSTOM_CANDIDATE_UI` |

```c
ime_capabilities caps = ime_context_get_capabilities(context);
if (caps & IME_CAP_CUSTOM_CANDIDATE_UI) {
    /* 独自の候補表示を使用できる */
}
```

## 候補ウィンドウ

初期版では、アプリケーションが入力位置を伝え、OS 側の候補ウィンドウを標準で使用する。候補一覧の取得や候補 UI の制御に対応する環境では、ゲームや独自 GUI 向けに自前描画を明示的に有効化できるようにする。候補一覧の取得に失敗した場合は、利用できるネイティブの候補 UI に戻す方針とする。

仕様と実装の調査先は [参考プロジェクト](references.md) を参照。
