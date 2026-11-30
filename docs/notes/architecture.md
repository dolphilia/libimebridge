# アーキテクチャとビルド

[設計ノート一覧](README.md)

## レイヤーと責務

1. **アプリケーション接続層**。自作 GUI、エディタ、ゲームが、文書・表示位置のコールバックとネイティブのウィンドウ・イベントを接続する。
2. **公開 C API**。`ime.h` を中心に、ランタイム、ウィンドウ、入力欄、文書編集、状態通知を扱う。プラットフォーム固有の接続は専用ヘッダーから行う。
3. **共通コア**。入力コンテキスト、フォーカス、Unicode 変換、変換状態、テキスト編集要求、イベントとトランザクション、座標変換、機能とエラーを管理する。
4. **OS 別バックエンド**。内部インターフェースを通じて、Win32 の TSF・IMM32、macOS の AppKit、X11 の XIM、Wayland の `text-input`、IBus・Fcitx などへ接続する。

バックエンドごとの変換や状態管理の差は共通コアとの境界で吸収する。アプリケーション固有の文書と描画は [公開 C API](c-api.md) のコールバックを通じて参照する。

## オブジェクト構成

| オブジェクト | 責務 |
| --- | --- |
| `ime_runtime` | OS 固有の初期化、バックエンド、スレッドや接続の管理 |
| `ime_surface` | ネイティブウィンドウやビューとの接続 |
| `ime_context` | 個々の入力欄の状態とフォーカスの管理 |

一つのランタイムに複数のサーフェスを接続でき、各サーフェスに複数の入力コンテキストを設けられる。たとえば、メインウィンドウには検索欄と本文欄を、ダイアログにはファイル名入力欄を割り当てる。

## バックエンドの内部インターフェース

各バックエンドは、C の関数ポインタを通じて共通コアに接続する。初期段階はコンパイル時にバックエンドを組み込み、動的ロードは必要が生じた段階で検討する。

```c
typedef struct ime_backend_ops {
    const char *name;
    ime_result (*initialize)(ime_runtime *);
    void (*shutdown)(ime_runtime *);
    ime_result (*attach)(ime_surface *);
    void (*detach)(ime_surface *);
    ime_result (*focus)(ime_context *);
    ime_result (*blur)(ime_context *);
    ime_result (*reset)(ime_context *);
    ime_result (*text_changed)(ime_context *);
    ime_result (*layout_changed)(ime_context *);
    ime_capabilities (*get_capabilities)(const ime_context *);
} ime_backend_ops;
```

## ソース構成案

```text
libimebridge/
├── include/ime/
│   ├── ime.h
│   ├── ime_types.h
│   ├── ime_simple.h
│   ├── ime_win32.h
│   ├── ime_macos.h
│   ├── ime_x11.h
│   └── ime_wayland.h
├── src/
│   ├── core/
│   │   ├── runtime.c
│   │   ├── surface.c
│   │   ├── context.c
│   │   ├── document.c
│   │   ├── composition.c
│   │   ├── transaction.c
│   │   ├── event.c
│   │   ├── unicode.c
│   │   └── backend.h
│   ├── backends/
│   │   ├── win32/       # win32.c, imm32.c, tsf.cpp, text_store.cpp
│   │   ├── macos/       # macos.m, text_input_client.m
│   │   ├── x11/         # xim.c
│   │   ├── wayland/     # text_input.c, protocols/
│   │   ├── ibus/        # ibus.c
│   │   ├── fcitx/       # fcitx.c
│   │   └── mock/        # mock.c
│   └── simple/          # simple.c
├── adapters/            # glfw/, sdl/, raylib/
├── examples/            # win32/, macos/, x11/, wayland/, editor/
├── tests/               # unit/, integration/, conformance/, fuzz/
├── docs/
│   └── notes/
├── CMakeLists.txt
├── README.md
└── LICENSE
```

`adapters/` は既存のウィンドウライブラリとの接続コードをオプションとして提供する場所とする。ライブラリ本体の依存先はバックエンドで使用する API と通信ライブラリに絞る。

## ビルドと配布

| 項目 | 方針案 |
| --- | --- |
| 公開 API | C99 互換のヘッダーと C ABI |
| 共通コア | C11 |
| Windows TSF | C++ |
| macOS | Objective-C |
| ビルドとリンク | CMake、静的・動的リンク |
| パッケージ配布 | CMake Config、`pkg-config` など |

バックエンド単位で有効化し、対象プラットフォームで利用できるものをビルドする。以下は CMake オプションと既定値の案。

```cmake
option(IME_ENABLE_IMM32    "Enable IMM32" ON)
option(IME_ENABLE_TSF      "Enable TSF" ON)
option(IME_ENABLE_MACOS    "Enable AppKit" ON)
option(IME_ENABLE_X11      "Enable XIM" ON)
option(IME_ENABLE_WAYLAND  "Enable Wayland" ON)
option(IME_ENABLE_IBUS     "Enable IBus" OFF)
option(IME_ENABLE_FCITX    "Enable Fcitx" OFF)
option(IME_BUILD_TESTS    "Build tests" OFF)
option(IME_BUILD_EXAMPLES "Build examples" OFF)
```

## 依存関係とライセンス

OS 標準の API を優先し、ライブラリ本体のライセンスには MIT、0BSD、zlib などの寛容なライセンスを候補とする。既存コードを取り込む場合は、ファイルや配布形態に適用される条件を確認する。原案では SDL の zlib、Chromium の BSD 系、IngameIME_Win32 の LGPL-2.1 を確認対象の例として挙げている。

コードを参考にするときは、SDL や GLFW のような寛容なライセンスのプロジェクトを優先する。その他のプロジェクトからは主に仕様や設計上の知見を得る。
