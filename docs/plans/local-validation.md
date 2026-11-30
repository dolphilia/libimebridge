# macOS ローカル検証記録

[実装計画](README.md) · [受け入れ試験](acceptance-tests.md)

2026年11月30日。Apple Silicon、macOS 15.8.3、macOS SDK 15.5、AppleClang 17、CMake 4.5.1 で確認した。

| 項目 | 結果 |
| --- | --- |
| フェーズ0の共通コア | CTest で UTF-8 と UTF-16 の境界、不正な文字列、選択置換、取消、範囲編集の一括適用、古いリビジョンとフォーカス、コールバックの再入、機密入力時の読み出し抑止を確認した。 |
| Wayland | Debian 13 ARM64 の仮想マシンで、試験用 Wayland サーバーとの通信を確認した。`done` 時の周辺文字列削除・確定・未確定表示、シリアル不一致時の送信保留、遅延通知の拒否、候補位置の送信、機密入力欄からの周辺文字列送信の抑止を検証した。Sway 1.10.1 と Fcitx5 5.1.12／Mozc 2.29 でも、仮想キーで未確定文字列を更新し、`日本` を一度だけ確定できた。 |
| X11 XIM | 同じ Debian ゲストの Xvfb で、通常入力による選択置換、Tab と制御キーの引き継ぎ、入力欄の切り替え、ロケール非対応時の戻り値を確認した。Fcitx5／Mozc と IBus 1.5.32／Mozc で仮想キーから `日本` を一度ずつ確定した。 |
| Windows TSF | 明示選択で使える実験的バックエンドを追加した。CrossOver の Wine 11.0 で `tsf_text_store` と `tsf_backend` が通過した。COM の文書コンテキスト、同期ロック拒否と非同期昇格、UTF-16 部分読み出し、範囲置換、未確定表示・取消・確定、論理入力欄の切り替えを確認した。Windows 11 上の Microsoft IME でも変換・確定・取消と候補位置を確認した。 |
| Windows IMM32 | Zig 0.15.2 で Windows x64 の静的・共有構成と ARM64 の静的構成をクロスビルドした。macOS 上の CrossOver の Wine 11.0 で x64 の `core`、`c99_smoke`、`win32_messages` が両構成で通過した。後者は Unicode 文字メッセージ、サロゲートペア、候補位置の問い合わせ、入力欄切り替え後の遅延入力の拒否を確認する。Windows 11 上の Microsoft IME でも変換・確定・取消と候補位置を確認した。 |
| AppKit コールバック | 静的・共有構成の CTest `appkit` で、絵文字の UTF-16 選択範囲、文字位置とヒットテスト、スクロールとウィンドウ移動後の座標、浮動ウィンドウのレベル、変換途中の範囲置換、取消と確定を確認した。別ウィンドウへのキーの誤配送、フォーカス移動後の遅延確定、ウィンドウ破棄後の通知も検証した。 |
| macOS の標準日本語入力 | ユーザーがサンプルの対話試験で正常動作を確認した。入力ログでは標準の日本語ローマ字入力ソースから未確定文字列の更新、文字位置の問い合わせ、確定時に確定編集が一度ずつ増えることを確認した。候補 UI と取消の確認は対話試験の報告による。 |
| メモリ検査 | AppKit 有効・無効構成の `core` と `c99_smoke` は AddressSanitizer、UndefinedBehaviorSanitizer 付きで通過した。二つ目のウィンドウを含むサニタイザー付き `appkit` も再実行で通過した。GUI テストには、ウィンドウを前面に出せる対話セッションが必要。 |
| macOS パッケージ | 静的・共有ライブラリを個別にインストールした。リポジトリの外に置いた C99 と C++ の利用側で `find_package(imebridge CONFIG REQUIRED)` からリンクし、起動・終了を確認した。共有ライブラリの公開シンボルも確認した。 |
| Windows・Linux パッケージ | 静的・共有構成をそれぞれインストールし、別 CMake プロジェクトから公開ヘッダーとリンク設定を検証した。Windows x64 ではインストール済みライブラリから TSF 接続試験を CrossOver 上で実行した。 |

## AppKit で確認した実装上の契約

- 既存の `NSView` は、アダプターが保持する `NSTextInputContext` を `inputContext` から返す。ウィンドウとビューのフォーカス状態を照合し、ホストの編集は UTF-8 のトランザクションで行う。
- `setMarkedText` の変換内選択と部分更新を UTF-16 から変換する。確定済み文書と未確定文字列を組み合わせた仮想文書は固定サイズのバッファで読み出す。ホストから受け取る文字座標はサーフェスを基準とし、AppKit へ返すときに画面座標へ変換する。
- 入力欄のビューはマウスイベントも `NSTextInputContext` に通し、消費されたイベントでホスト側のカーソルを動かさない。候補表示用の `windowLevel` はアクティブなビューのウィンドウレベルを返す。 [Apple のカスタムテキストビューの説明](https://developer.apple.com/library/archive/documentation/Cocoa/Conceptual/TextEditing/Tasks/TextViewTask.html) · [Apple の windowLevel](https://developer.apple.com/documentation/appkit/nstextinputclient/windowlevel%28%29?changes=_6)
- サンプルの自己試験は AppKit の API 境界までを対象にする。標準日本語入力ではユーザーの対話試験と入力ログを照合した。複数モニターと中国語・韓国語の入力は追加の実機試験で判定する。

## IMM32 で採用したメッセージ経路

- `GCS_RESULTSTR` が取得できるときは全体を一括適用し、そのメッセージの既定処理を止める。`WM_IME_CHAR` が結果の入口になる場合と、通常の `WM_CHAR` が届く場合も処理する。`WM_CHAR` からは UTF-16 のサロゲートペアをまとめる。 [Microsoft Learn の IME メッセージ処理](https://learn.microsoft.com/en-us/windows/win32/intl/status--composition--and-candidates-windows) · [WM_CHAR](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-char)
- 候補位置はホストの論理座標を HWND の DPI に合わせて変換し、`ImmSetCandidateWindow` に渡す。キーの到着と `WM_IME_REQUEST` を Windows API 境界で再現する試験から、実際の IME エンジンでの試験を分ける。 [ImmSetCandidateWindow](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immsetcandidatewindow) · [GetDpiForWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getdpiforwindow)

## UTM 上の Windows 11 と Microsoft IME

2026年11月30日、Apple M1 Pro の UTM 5.0.8（QEMU）に日本語の Windows 11 Pro ARM64 26H2（ビルド 26300.9457）をインストールした。Windows 標準の Microsoft IME をローマ字入力で使い、Zig 0.15.2 で ARM64 向けにビルドした Win32 サンプルを既定の IMM32 と `--tsf` の両方で実行した。 [Windows 11 ARM64 ISO](https://www.microsoft.com/ja-jp/software-download/windows11arm64) · [Microsoft 日本語 IME](https://support.microsoft.com/ja-jp/windows/hardware/input-devices/microsoft-japanese-ime)

| バックエンド | Windows の拡大率と実測 DPI | 変換・確定・取消 | 候補位置 |
| --- | --- | --- | --- |
| IMM32 | 100% / 96 DPI | 通過 | 上段と下段の入力位置付近に表示 |
| IMM32 | 150% / 144 DPI | 通過 | 上段と下段の入力位置付近に表示 |
| TSF | 100% / 96 DPI | 通過 | 上段と下段の入力位置付近に表示 |
| TSF | 150% / 144 DPI | 通過 | 上段と下段の入力位置付近に表示 |
| IMM32・TSF | 異なる DPI の2画面を同時に使用 | 未実施 | 2画面を有効にした状態での候補位置とモニター間移動は未判定 |

- 各試行で上段の `A😀B` の絵文字を選択し、`nihon` を入力した。Space で候補を表示して `日本` を選び、Enter で確定した。確定後は `A日本B` になり、文書のリビジョンが `0` から `1` に一度進んだ。下段で同じ変換を開始し、Esc で候補と未確定文字列を取り消すと `A😀B` に戻り、文書のリビジョンは `0` のままだった。
- 両経路で、解像度 1680 × 1050 の同じ画面にサンプルを最大化し、候補一覧の画面キャプチャを文字座標ログと照合した。候補の基準位置は、96 DPI で上段 `(36, 105)`、下段 `(36, 171)`、144 DPI で上段 `(53, 157)`、下段 `(53, 256)` だった。座標はゲスト画面のピクセル、DPI は `GetDpiForWindow` の値。150% では初期ウィンドウの下段が見切れることも確認した。 [Windows の DPI とデバイスに依存しないピクセル](https://learn.microsoft.com/en-us/windows/win32/learnwin32/dpi-and-device-independent-pixels)
- 100% と 150% の比較には Windows の拡大率を切り替えた1台の仮想ディスプレイを使った。`virtio-ramfb` に `virtio-gpu-pci` を追加した構成では、Windows の画面を表示できなかった。`ramfb` と `virtio-gpu-pci` の組み合わせでは Windows の画面を表示できたが、拡張表示を指定した後も `EnumDisplayMonitors` で有効な画面は1台だった。 [UTM の複数ディスプレイ設定](https://docs.getutm.app/advanced/multiple-displays/) · [Windows のディスプレイ設定](https://support.microsoft.com/en-au/windows/hardware/display-graphics/change-your-screen-resolution-and-layout-in-windows)
- 同じ Windows ゲストで `win32_messages`、`tsf_text_store`、`tsf_backend` の ARM64 テストもすべて通過した。

## Linux のゲスト検証

- ホストのファイルをマウントしない Lima の Apple Virtualization ゲストで、GCC 14.2、libwayland 1.23.1、wayland-protocols 1.44、libX11 1.8.12 を使用した。静的・共有構成の CTest は各4件が通過した。AddressSanitizer と UndefinedBehaviorSanitizer を有効にした構成でも4件が通過した。 [Lima の VZ ドライバー](https://lima-vm.io/docs/config/vmtype/vz/)
- Wayland はコンポジターの `enter` と入力欄のフォーカスが揃ってから有効にする。前の入力欄のシリアルで届いた編集は破棄し、現在の入力欄でシリアルがずれた場合は編集を評価して状態送信を保留する。Sway のヘッドレス出力を使った試験では、未確定文字列とともに候補位置用の矩形が更新され、画面キャプチャで Fcitx5 の候補一覧を確認した。Esc で未確定入力を取り消し、再入力した内容が一度だけ確定した。別のコンポジターや画面倍率を変更する試験は残っている。 [text-input-v3 仕様](https://raw.githubusercontent.com/wayland-mirror/wayland-protocols/1.44/unstable/text-input/text-input-unstable-v3.xml) · [Fcitx5 の Wayland 構成](https://fcitx-im.org/wiki/Using_Fcitx_5_on_Wayland)
- XIM では利用可能な入力スタイルを問い合わせ、対応する機能フラグを返す。Fcitx5 では `XIMPreeditPosition` を選び、`XNFontSet` と `XNSpotLocation` を入力コンテキストに渡せた。IBus では `XIMPreeditCallbacks` を選び、差分を受け取ってローマ字入力中の未確定文字列と変換後の `日本` を表示用バッファに反映した。候補 UI の目視と XIM サーバー再起動後の動作は追加検証の対象。 [Xlib の入力メソッド仕様](https://xorg.freedesktop.org/archive/current/doc/libX11/libX11/libX11.html)

## TSF の試験範囲

- `ITextStoreACP` の単体試験では、読み取りロックに入ったコールバックから同期の書き込み要求を拒否し、非同期要求をその後に許可した。UTF-16 の読み取りはバッファ境界でサロゲートペアを分割でき、編集範囲にペアの途中が指定された場合は拒否する。 [Microsoft Learn の文書ロック](https://learn.microsoft.com/en-us/windows/win32/tsf/document-locks) · [ITextStoreACP::GetText](https://learn.microsoft.com/en-us/windows/win32/api/textstor/nf-textstor-itextstoreacp-gettext)
- ネイティブ境界の試験では、実際に COM のスレッドマネージャーを起動して文書コンテキストを登録した。入力サービスに相当するテストコールバックから未確定文字列を読み戻し、確定前に文書の内容が変化しないことを確認した。 [Microsoft Learn のテキストストア](https://learn.microsoft.com/en-us/windows/win32/tsf/text-stores)
- Microsoft IME の基本変換と候補位置は上記の Windows 11 ゲストで確認した。再変換と変換中のフォーカス移動は追加検証の対象とする。

コマンドと実行条件は [README](../../README.md#macos-でビルドする) にまとめている。公開 ABI の互換性と最低対応 OS の確定はフェーズ5の作業に含める。
