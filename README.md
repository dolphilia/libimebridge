# libimebridge

macOS バックエンドのビルドには `libcocoa::libcocoa` が必要です。単体で構成するときは、インストール済みの libcocoa を `CMAKE_PREFIX_PATH` から指定します。ホストビューで使う `IMEBridgeInputClient` のクラス名と、`textInputContext` および `handleEvent:` の呼び出し方は従来と同じです。

libimebridge は、独自のテキストエディターや入力欄を OS の IME に接続する C ライブラリです。アプリケーションが文書、選択範囲、描画を管理し、libimebridge が IME からの未確定文字列、確定、取消や、候補表示に必要な文字位置の問い合わせを仲介します。公開 API は開発中です。

## 対応バックエンド

| 環境 | バックエンド | ビルド設定 | 対話試験で使用した IME |
| --- | --- | --- | --- |
| macOS | AppKit | 既定で有効 | macOS 標準の日本語入力 |
| Windows | IMM32 | 既定で有効 | Microsoft IME |
| Windows | TSF（実験的） | `-DIME_ENABLE_WIN32_TSF=ON` | Microsoft IME |
| Linux | Wayland `text-input-v3` | `-DIME_ENABLE_WAYLAND=ON` | Fcitx5 / Mozc |
| Linux | X11 XIM | `-DIME_ENABLE_X11_XIM=ON` | Fcitx5 / Mozc、IBus / Mozc |

Windows 11 では IMM32 と TSF の変換・確定・取消を確認し、同じ仮想画面の 100%（96 DPI）と 150%（144 DPI）で候補位置を比較しました。複数モニター間の移動は未確認です。試験環境と各バックエンドの検証範囲は [ローカル検証記録](docs/plans/local-validation.md) を参照してください。

## ビルドとテスト

CMake 3.24 以上と C11 対応コンパイラーが必要です。公開 C API は C99 から利用できます。静的ライブラリが既定です。共有ライブラリを作るには、構成時に `-DBUILD_SHARED_LIBS=ON` を指定します。

### macOS でビルドする

macOS SDK と Objective-C コンパイラーが必要です。

```sh
cmake -S . -B build/macos -DIME_BUILD_TESTS=ON -DIME_BUILD_EXAMPLES=ON
cmake --build build/macos
ctest --test-dir build/macos --output-on-failure
open build/macos/examples/macos/imebridge-macos.app
```

サンプルでは `A😀B` の絵文字が選択された状態から、日本語変換による選択置換、取消、Tab での入力欄移動を試せます。入力ソース、編集回数、座標を標準出力で確認するには `build/macos/examples/macos/imebridge-macos.app/Contents/MacOS/imebridge-macos --trace-input` を実行します。トレースの記録対象は入力元と編集・座標の情報です。

macOSサンプルを構成するソースはCです。窓、スクロール、描画、入力イベント、Undoの接続は `libcocoa` を使います。AppKitの自己試験は、サンプルとテストを有効にして `-DIME_TEST_MACOS_GUI=ON` を追加し、対話セッションで `ctest --test-dir build/macos -L gui --output-on-failure` を実行します。起動後にキーウィンドウにならない場合は試験窓を前面にします。IMEを使った手動試験の手順は [macOS 標準日本語入力の試験](docs/plans/acceptance-tests.md#macos-標準日本語入力の試験) にあります。

### Windows でビルドする

Windows SDK が必要です。以下の構成では一つのサンプルで IMM32 と TSF を切り替えられます。

```powershell
cmake -S . -B build/win32 -DIME_BUILD_TESTS=ON -DIME_BUILD_EXAMPLES=ON -DIME_ENABLE_WIN32_TSF=ON
cmake --build build/win32 --config Debug
ctest --test-dir build/win32 -C Debug --output-on-failure
```

Visual Studio などの複数構成ジェネレーターでは `build/win32/examples/win32/Debug/imebridge-win32.exe`、単一構成ジェネレーターでは `build/win32/examples/win32/imebridge-win32.exe` を実行します。引数なしで IMM32、`--tsf` 付きで TSF を使います。Tab またはクリックで入力欄を切り替え、Esc で変換を取り消せます。サンプルは Windows 10 バージョン 1703 以降の Per-Monitor V2 モードを使います。

### Linux でビルドする

Wayland と X11 は個別に有効化できます。Wayland には `pkg-config`、`wayland-client`、`wayland-scanner`、`wayland-protocols` が必要です。Wayland のテストを有効にする場合は `wayland-server` も必要です。X11 には libX11 の開発パッケージが必要です。`xvfb-run` と `xauth` があれば、X11 のイベント試験も実行されます。

```sh
cmake -S . -B build/linux -DIME_ENABLE_WAYLAND=ON -DIME_ENABLE_X11_XIM=ON -DIME_BUILD_TESTS=ON
cmake --build build/linux
ctest --test-dir build/linux --output-on-failure
```

Wayland の実行時には `zwp_text_input_manager_v3` を公開するコンポジターが必要です。X11 の機能は XIM が提供する入力スタイルで決まります。アプリケーションが接続方式を把握している場合は `IME_BACKEND_WAYLAND` または `IME_BACKEND_X11_XIM` を指定できます。`IME_BACKEND_AUTO` はビルド済みのバックエンドから環境変数に応じて Wayland、X11 の順に選びます。

## インストールと組み込み

ビルド済みの構成をインストールします。次は macOS の例です。Windows で複数構成ジェネレーターを使う場合は、インストール時にもビルドと同じ `--config` を指定します。

```sh
cmake --install build/macos --prefix "$PWD/build/install"
```

利用側の CMake プロジェクトでは、既存のターゲット（この例では `my_app`）を `imebridge::imebridge` にリンクします。CMake の構成時に `CMAKE_PREFIX_PATH` にインストール先を指定するとパッケージを検出できます。

```cmake
find_package(imebridge CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE imebridge::imebridge)
```

1. `<ime/ime.h>` をインクルードし、`ime_runtime_create` でランタイムを作ります。プラットフォーム別の接続関数で、既存のウィンドウやサーフェスを登録します。
2. 入力欄ごとに `ime_client` のコールバックを用意して `ime_context_create` を呼びます。文字位置には UTF-8 のバイトオフセットを使い、`apply_transaction` では操作を順番にまとめて適用します。各操作の範囲は、それまでの編集を反映した文書に対するものです。成功時は適用後の文書リビジョンを返します。未確定表示だけが変わる場合は既存のリビジョンを返し、失敗時は呼び出し前の状態を保ちます。
3. フォーカスは `ime_context_focus` と `ime_context_blur` で通知します。ホスト側で文書や選択を変更したら `ime_context_notify_text_changed`、スクロールや再レイアウトで座標が変わったら `ime_context_notify_layout_changed` を呼びます。
4. 終了時は入力欄のコンテキスト、サーフェス、ランタイムの順に破棄します。

ネイティブイベントの接続方法はバックエンドごとに異なります。

- **AppKit** は `<ime/ime_macos.h>` の `ime_macos_attach` と `ime_macos_bind` をメインスレッドで使います。ホストビューの `inputContext` からブリッジの `textInputContext` を返し、キーやマウスイベントを `handleEvent:` に渡します。パスワード入力には `NSSecureTextField` などの専用入力欄を使います。 [macOS サンプル](examples/macos/main.m)
- **IMM32** は `<ime/ime_win32.h>` の `ime_win32_attach` を使います。Unicode ウィンドウのプロシージャの先頭で `ime_win32_handle_message` を呼び、消費された場合は受け取った `LRESULT` を返します。処理を続ける場合は更新された `lparam` を使います。 [Win32 サンプル](examples/win32/main.c)
- **TSF** は `<ime/ime_win32_tsf.h>` で `IME_BACKEND_WIN32_TSF` を選択し、ウィンドウを所有する STA スレッドで `ime_win32_tsf_attach` を呼びます。メッセージループでは `TranslateMessage` の前に `ime_win32_tsf_handle_key` を呼びます。消費されなかったキーと `WM_CHAR` はホストが処理します。 [Win32 サンプル](examples/win32/main.c)
- **Wayland** は `ime_wayland_attach` に、レジストリの `zwp_text_input_manager_v3` の名前とバージョン、既存の `wl_seat` と `wl_surface` を渡します。イベントのディスパッチはホストが行います。 [Wayland ヘッダー](include/ime/ime_wayland.h)
- **X11** は UTF-8 ロケールと `XSetLocaleModifiers` を設定してから `ime_x11_attach` を呼びます。`ime_x11_filter_events` のマスクをイベント選択に加え、通常処理の前に各イベントを `ime_x11_handle_event` に渡します。 [X11 ヘッダー](include/ime/ime_x11.h)

文書の所有権、文字範囲、編集コールバックの詳細は [共通コアの契約](docs/plans/core-contract.md) を参照してください。

## ドキュメント

- [設計ノート](docs/notes/README.md)
- [実装計画](docs/plans/README.md)
- [受け入れ試験](docs/plans/acceptance-tests.md)

## ライセンス

libimebridge は BSD Zero Clause License（SPDX 識別子 `0BSD`）で提供します。 [ライセンス本文](LICENSE)
