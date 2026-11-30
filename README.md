# libimebridge

OS の IME とアプリケーション独自のテキスト編集機能を接続する C ライブラリ。開発中の API で macOS AppKit、Windows IMM32、Linux Wayland と X11 XIM のバックエンドを提供する。対応範囲と今後の実装順は [実装計画](docs/plans/README.md) を参照。

## macOS でビルドする

CMake 3.24 以上と macOS SDK が必要。

```sh
cmake -S . -B build/macos -DIME_BUILD_TESTS=ON -DIME_BUILD_EXAMPLES=ON
cmake --build build/macos
ctest --test-dir build/macos --output-on-failure
open build/macos/examples/macos/imebridge-macos.app
```

サンプルにはスクロールできる入力欄が二つある。初期選択は `A😀B` の絵文字。日本語入力での変換・取消、選択範囲の置換、Tab での入力欄移動に使える。`--trace-input` を指定すると、入力欄、入力ソース、編集回数、要求された文字範囲の座標を標準出力へ書く。入力本文は出力しない。

AppKit の自己試験はウィンドウにフォーカスを与えられる対話セッションで実行する。AppKit の公開コールバックを呼び出し、UTF-16 の選択・置換、画面座標、取消、確定、入力欄とウィンドウの切り替えを検証する。日本語 IME の候補 UI と実キー入力の試験は [標準日本語入力の試験](docs/plans/acceptance-tests.md#macos-標準日本語入力の試験) を参照。

```sh
cmake -S . -B build/macos -DIME_BUILD_TESTS=ON -DIME_BUILD_EXAMPLES=ON -DIME_TEST_MACOS_GUI=ON
cmake --build build/macos
ctest --test-dir build/macos -L gui --output-on-failure
```

## アプリケーションへの組み込み

公開ヘッダーは `<ime/ime.h>`。AppKit 接続は Objective-C 用の `<ime/ime_macos.h>` にあり、アプリケーションのテキスト編集部分は C で実装できる。

1. `ime_runtime_create` でランタイムを作り、`ime_macos_attach` でウィンドウ内のルート `NSView` を登録する。
2. 入力欄ごとに `ime_client` の文書コールバックを登録して `ime_context_create` を呼び、`ime_macos_bind` で既存の `NSView` と接続する。ビューの `inputContext` からブリッジの `textInputContext` を返す。
3. ビューの `keyDown:` や `mouseDown:` から `handleEvent:` を呼び、消費されなかったイベントをホストの通常処理に渡す。ビューとウィンドウのフォーカス変更は `ime_context_focus` / `ime_context_blur`、スクロールや再レイアウトは `ime_context_notify_layout_changed` に通知する。
4. 入力欄、サーフェス、ランタイムの順に破棄する。AppKit への接続とコールバックはメインスレッドで扱う。

位置と範囲には UTF-8 バイトオフセットを使う。ホストが確定済み文書を所有し、`apply_transaction` では配列順に操作を適用する。各範囲は直前までの編集を反映した事後状態を参照する。成功時は新しい文書リビジョンを返し、拒否時は呼び出し前の状態を保つ。ホスト自身が文書や選択を編集したら `ime_context_notify_text_changed` を呼ぶ。コールバックに渡されたテキストは呼び出し中に参照またはコピーする。

AppKit バックエンドで機密入力を扱う場合は、ホスト側で `NSSecureTextField` などの専用入力欄を使う。`IME_INPUT_SENSITIVE` のコンテキストは AppKit のカスタムテキスト入力クライアントへの接続を拒否する。

## Windows でビルドする

Windows SDK と CMake 3.24 以上が必要。Windows では IMM32 バックエンドが既定で有効になる。

```powershell
cmake -S . -B build/win32 -DIME_BUILD_TESTS=ON -DIME_BUILD_EXAMPLES=ON
cmake --build build/win32 --config Debug
ctest --test-dir build/win32 -C Debug --output-on-failure
```

サンプルの `imebridge-win32.exe` は `build/win32/examples/win32/` の下に生成される。初期選択は二つの入力欄とも `A😀B` の絵文字。Tab またはクリックで欄を切り替え、Esc で変換を取り消せる。サンプルは Windows 10 バージョン 1703 以降の Per-Monitor V2 DPI モードを使う。

既存の Unicode ウィンドウは `<ime/ime_win32.h>` の `ime_win32_attach` で接続する。ホストが論理的な入力欄を選んで `ime_context_focus` を呼び、ウィンドウプロシージャの先頭で `ime_win32_handle_message` にメッセージを渡す。戻り値が `TRUE` ならハンドラーが返した `result` を使う。`FALSE` なら更新後の `lparam` でホストの通常処理を続ける。候補位置のコールバックはクライアント領域の左上を原点とした論理座標を返す。

```c
LRESULT result;
if (ime_win32_handle_message(surface, message, wparam, &lparam, &result)) {
    return result;
}
/* ホストのメッセージ処理を続ける。未処理分は DefWindowProcW へ渡す。 */
```

Windows 上の Microsoft IME に対する実キー試験の状況は [ローカル検証記録](docs/plans/local-validation.md) を参照。

TSF を試す場合は `-DIME_ENABLE_WIN32_TSF=ON` を追加し、サンプルを `imebridge-win32.exe --tsf` で起動する。既存のウィンドウに組み込む場合は `<ime/ime_win32_tsf.h>` を使い、`IME_BACKEND_WIN32_TSF` を選択して `ime_win32_tsf_attach` を呼ぶ。メッセージループでは `TranslateMessage` の前に `ime_win32_tsf_handle_key` を呼び、消費されなかったキーや `WM_CHAR` はホストで処理する。TSF の接続はウィンドウを所有する STA スレッド上で管理する。この経路は実験段階で、Windows の既定は IMM32。

## Linux でビルドする

Wayland と X11 はビルド時に個別に有効にできる。Wayland では `pkg-config`、`wayland-client`、`wayland-scanner`、`wayland-protocols`、テストをビルドする場合は `wayland-server` が必要。X11 では libX11 の開発パッケージが必要で、`xvfb-run` と `xauth` がある環境では X11 のイベント試験も実行される。

```sh
cmake -S . -B build/linux -DIME_ENABLE_WAYLAND=ON -DIME_ENABLE_X11_XIM=ON -DIME_BUILD_TESTS=ON
cmake --build build/linux
ctest --test-dir build/linux --output-on-failure
```

- **Wayland** は `<ime/ime_wayland.h>` を使う。ホストは `wl_registry` で得た `zwp_text_input_manager_v3` の名前とバージョン、既存の `wl_seat` と `wl_surface` を `ime_wayland_attach` に渡す。接続がない場合はバージョンを 0 とすると `IME_UNSUPPORTED` が返る。イベントのディスパッチとアプリ側のキー処理はホストが行い、入力欄のフォーカスをブリッジに通知する。機密入力欄から周辺文字列は送らない。
- **X11** は `<ime/ime_x11.h>` を使う。ホストで UTF-8 ロケールと `XSetLocaleModifiers` を設定してから、既存の `Display` と `Window` を `ime_x11_attach` に渡す。ホストのイベントマスクに `ime_x11_filter_events` を加え、イベントを `ime_x11_handle_event` に一度渡す。戻り値が `False` のイベントはホストで処理する。ウィンドウのフォーカスが外れたら、入力欄に `ime_context_blur` を呼ぶ。未確定表示用と候補位置指定用の機能フラグは、XIM が提示した入力スタイルに応じて返る。
- **バックエンド選択**はホストが使用するネイティブ接続に合わせて `IME_BACKEND_WAYLAND` か `IME_BACKEND_X11_XIM` を指定できる。Linux で `IME_BACKEND_AUTO` を指定すると、有効な構成の中から、環境変数を基に Wayland、X11 の順に選ぶ。接続に失敗した場合は、ホストの通常入力を続けられる。

確認済みのコンポジター、IME、入力スタイルは [ローカル検証記録](docs/plans/local-validation.md) を参照。

## インストール

共有ライブラリは構成時に `-DBUILD_SHARED_LIBS=ON` を指定する。ビルドとテスト後、CMake パッケージを使用する場所へインストールする。

```sh
cmake --install build/macos --prefix "$PWD/build/install"
```

利用側は `find_package(imebridge CONFIG REQUIRED)` で読み込み、`imebridge::imebridge` とリンクする。探索にはインストール先を `CMAKE_PREFIX_PATH` へ渡せる。
