# プラットフォーム調査

[実装計画](README.md) · [共通 API の実装方針](core-contract.md)

ネイティブ API の仕様から、バックエンドごとの実装手順と共通 API への要求を導く。試作と実機確認は今後の作業とする。

## macOS AppKit

AppKit は `NSTextInputClient` に、変換中の文字列、文書内の選択、指定範囲の取得、座標、編集コマンドを問い合わせる。`setMarkedText` の `selectedRange` は挿入する文字列を基準とし、`replacementRange` は既存の marked text を基準とする。`NSString` の範囲は UTF-16 コード単位で表す。メソッドごとに範囲の基準を変換する必要がある。ローカルの SDK ヘッダーでもプロトコルの宣言を確認した。 [NSTextInputClient](https://developer.apple.com/documentation/appkit/nstextinputclient?language=objc) · [setMarkedText](https://developer.apple.com/documentation/appkit/nstextinputclient/setmarkedtext%28_%3Aselectedrange%3Areplacementrange%3A%29) · [NSString の範囲](https://developer.apple.com/library/archive/documentation/Cocoa/Conceptual/Strings/Articles/stringsClusters.html)

`NSTextInputContext.handleEvent` が消費したイベントはホストの通常入力へ回さない。座標問い合わせには `firstRectForCharacterRange` が必要とする画面座標と実際に返せた文字範囲を返す。移動やスクロールで位置が変わったときは `invalidateCharacterCoordinates` を通知する。 [NSTextInputContext.handleEvent](https://developer.apple.com/documentation/appkit/nstextinputcontext/handleevent%28_%3A%29) · [firstRectForCharacterRange](https://developer.apple.com/documentation/appkit/nstextinputclient/firstrect%28forcharacterrange%3Aactualrange%3A%29?changes=_1)

最初の試作では AppKit のメインスレッド上で `NSView` をファーストレスポンダーにし、`NSString` と `NSAttributedString` の両方、選択された絵文字の置換、`NSNotFound`、`unmarkText` と明示的な取消、`doCommandBySelector` の経路を記録する。`unmarkText`、フォーカス喪失、明示的な取消を別のケースとして試し、確定済み文書と未確定表示の変更が一致することを確かめる。最初に既存ビューから転送できる構成を検証し、サンプルのビューはその呼び出し側に置く。

## Windows IMM32

`WM_IME_COMPOSITION` のフラグに応じて、未確定文字列や確定結果を `ImmGetCompositionStringW` で取得する。文字列取得時の戻り値とバッファ容量はバイト数なので、負の戻り値とサイズを確認してから UTF-16 に変換する。取得した `HIMC` は対応する `ImmReleaseContext` で解放する。候補位置は `ImmSetCandidateWindow` に伝える。 [WM_IME_COMPOSITION](https://learn.microsoft.com/en-us/windows/win32/intl/wm-ime-composition) · [ImmGetCompositionStringW](https://learn.microsoft.com/en-us/windows/win32/api/immdev/nf-immdev-immgetcompositionstringw) · [ImmReleaseContext](https://learn.microsoft.com/en-us/windows/win32/api/imm/) · [ImmSetCandidateWindow](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immsetcandidatewindow)

既定のウィンドウ処理では IME の結果が `WM_CHAR` に変換され得る。自前で IME の結果を適用したメッセージと既定処理へ渡すメッセージを分け、通常の `WM_CHAR` は引き続き処理できるようにする。`GCS_RESULTSTR` と `GCS_COMPSTR` が同時に届く可能性を考慮し、確定処理の後で新しい未確定状態を反映する経路を試験する。`WM_IME_ENDCOMPOSITION` は残った未確定状態を終了させる契機として扱い、確定結果を二度挿入しない。 [Win32 の既定の IME 処理](https://learn.microsoft.com/en-us/windows/win32/intl/status--composition--and-candidates-windows) · [変換文字列フラグ](https://learn.microsoft.com/en-us/windows/win32/intl/ime-composition-string-values)

実機では Microsoft IME で `WM_IME_COMPOSITION`、`WM_IME_CHAR`、`WM_CHAR` の経路と、画面の DPI が変わったときの候補位置を記録する。取消時と IME 無効時の入力も同じ埋め込みサンプルで確認する。

## Windows TSF

TSF は `ITextStoreACP` を介して文書へ同期的にアクセスする。ロックは `ITextStoreACPSink::OnLockGranted` の呼び出し中に有効で、文字列取得には読み取り権限が、変更には書き込み権限が要る。読み取り中の書き込み要求を保留する経路と、ロックを同期で取得できない場合の戻り値を用意する。アプリ側の文書変更通知は `RequestLock` の処理と混在させず、TSF 自身の `SetText` に対する `OnTextChange` の送り返しも避ける。 [TSF の文書ロック](https://learn.microsoft.com/en-us/windows/win32/tsf/document-locks) · [RequestLock](https://learn.microsoft.com/en-us/windows/win32/api/textstor/nf-textstor-itextstoreacp-requestlock) · [SetText](https://learn.microsoft.com/en-us/windows/win32/api/textstor/nf-textstor-itextstoreacp-settext)

キー処理は `ITfKeystrokeMgr` を使うメッセージループ側に置く。TSF が消費したキーは通常の文字処理へ流さない。`GetText` では入力バッファの容量や返却後の位置を管理し、`GetTextExt` には画面座標とレイアウトの有無を反映する。 [TestKeyDown](https://learn.microsoft.com/en-us/windows/win32/api/msctf/nf-msctf-itfkeystrokemgr-testkeydown) · [GetText](https://learn.microsoft.com/en-us/windows/win32/api/textstor/nf-textstor-itextstoreacp-gettext) · [GetTextExt](https://learn.microsoft.com/en-us/windows/win32/api/textstor/nf-textstor-itextstoreacp-gettextext)

フェーズ0では、短い UTF-16 文書を持つテキストストアで、読み取りロック中の非同期書き込み要求、同じ書き込みロック中の読み戻し、フォーカス変更、未確定領域の読み書きを試す。UTF-8 に依存する共通コアから OS 用の ACP 範囲をどう作るかを、この結果で決める。試作で全体の仮想文書を生成しても、製品実装のキャッシュ範囲は更新頻度と大きな文書での測定から決める。

## Linux Wayland

調査基準は wayland-protocols 1.44 に含まれる `zwp_text_input_v3` の version 1。実装時は使用する XML の版を記録し、利用できるインターフェースのバージョンを実行時に確認する。レジストリから `zwp_text_input_manager_v3` を得て、対象の `wl_seat` と `wl_surface` を結びつける。ネイティブの `enter` とアプリの入力欄フォーカスが揃ってから有効にし、入力状態は `commit` でまとめて送る。カーソル矩形はサーフェスローカル座標を使う。 [text-input-v3 プロトコル XML](https://raw.githubusercontent.com/wayland-mirror/wayland-protocols/1.44/unstable/text-input/text-input-unstable-v3.xml) · [Wayland のレジストリとオブジェクト](https://wayland.freedesktop.org/docs/book/Protocol.html)

| 仕様上の条件 | 実装と試作への反映 |
| --- | --- |
| `done` まで受信側の変更を保留する | 既存の未確定状態を処理し、周辺削除、確定挿入、送信用の周辺文書の算出、新しい未確定表示、変換内のカーソルの順で処理する。イベントの到着順をそのまま編集順に使わない。 |
| `done.serial` は `commit` の回数と対応する | 同じ入力セッションでシリアルだけが異なる場合は編集を通常どおり評価・適用し、オブジェクトの状態更新を保留して一致する `done` を待つ。フォーカス世代や文書リビジョンの検証はこの判定から独立させる。 |
| 周辺文字列は最大4,000バイトで、カーソルと選択アンカーは送信バッファ内のバイト位置 | UTF-8 境界で切り出し、カーソルと選択全体が収まる範囲だけを送る。文書上のオフセットを保存し、削除範囲をその版に照らして検証する。選択全体を収められない場合の周辺情報省略と再同期を試す。 |
| `leave` で未確定表示をリセットする | 古い保留イベントを破棄し、次に有効化するときは状態を送り直す。`preedit_string` の空・NULL、カーソル非表示の `-1`、入力欄が同じサーフェス内で変わる場合を試験する。 |

上の表は 1.44 の XML に基づく。選択範囲に未確定文字列を入力した時点での編集と、取消時の文書の振る舞いは別途試す。AppKit と同じ処理を共通化する前に、置換が一時表示で済む場合と、プロトコルに従った文書編集が必要な場合を確認する。 [text-input-v3 プロトコル XML](https://raw.githubusercontent.com/wayland-mirror/wayland-protocols/1.44/unstable/text-input/text-input-unstable-v3.xml)

最初の実装はホストの `wl_display` とイベントループを使い、ライブラリが独自に `wl_display_dispatch` や接続の切断を行う経路を持たせない。対応するグローバルがない場合は利用不可を報告し、ホストの通常のキーボード入力を維持する。

## Linux X11 と直接接続

XIM はホストの `Display` とロケール設定を使い、`XNQueryInputStyle` が返す組み合わせから利用できるスタイルを選ぶ。`XIMPreeditCallbacks` は未確定文字列を受け取る経路、`XIMPreeditPosition` は `XNSpotLocation` を渡す経路として検証する。イベントのフィルタリング後、対象の `KeyPress` に `Xutf8LookupString` を使う。`XBufferOverflow` の場合は必要な容量を確保して同じイベントを再試行する。 [Xlib の入力メソッド仕様](https://xorg.freedesktop.org/archive/current/doc/libX11/libX11/libX11.html) · [Xutf8LookupString のマニュアル](https://xorg.freedesktop.org/archive/X11R7.5/doc/man/man3/XmbLookupString.3.html)

XIM では確定文字列、未確定文字列、候補位置が別々に使える可能性がある。最初は Xlib を採用し、IME が使うスタイルと実際に使えた機能を対応表に記録する。アプリケーションのイベントマスクは `XNFilterEvents` を考慮して維持する。ロケールや XIM の接続に失敗した場合も元の入力経路に戻れるようにする。

IBus の周辺文字列 API は文字単位で選択位置を扱う。Fcitx はクライアントの接続方法を複数持ち、D-Bus 経由ではホスト側からキーを渡す形がある。直接接続は対応が必要な構成を特定してから追加する。選んだ経路のイベントループ、キーの消費、切断と再接続を個別に検証する。 [IBusInputContext](https://ibus.github.io/docs/ibus-1.5/IBusInputContext.html) · [Fcitx のクライアント接続](https://fcitx-im.org/wiki/How_does_an_application_talk_to_Fcitx)
