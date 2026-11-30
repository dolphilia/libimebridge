# 共通テキスト入力モデル

[設計ノート一覧](README.md)

IME は文字列の入力に加え、アプリケーション内の文書を参照し、変換に伴う一時的な編集や選択範囲の置換を要求する。共通コアはこれらの要求を、未確定文字列、文書の参照、編集トランザクションとして扱う。

## 未確定文字列と確定済み文書

| 状態 | 画面表示の例 | 確定済み文書 |
| --- | --- | --- |
| 入力前 | 今日は│です。 | 今日はです。 |
| 読みの入力 | 今日は**いいてんき**です。 | 今日はです。 |
| 変換中 | 今日は**良い天気**です。候補には「良い天気」「いい天気」「よい天気」などが並ぶ。 | 今日はです。 |
| 確定後 | 今日は良い天気│です。 | 今日は良い天気です。 |

表の太字は未確定文字列を、`│` はカーソルを示す。アプリケーションが確定済み文書を持ち、ライブラリが未確定文字列とその置換位置を保持する。未確定文字列の更新を一時的な表示状態として扱うことで、確定時の編集を Undo 履歴に記録できる。

OS が未確定文字列を含めた文書を求める場合は、共通コアが確定済み文書の対象範囲に未確定文字列を重ねた仮想文書を組み立てる。上の変換中の例では、IME からは「今日は良い天気です。」が見える。文書全体の複製を避け、必要な範囲をアプリケーションから取得してキャッシュや一時バッファを管理する。

```c
typedef struct {
    const char *text;
    size_t length;
} ime_string;

typedef struct {
    uint64_t start;
    uint64_t end;
} ime_range;

typedef struct {
    ime_string text;
    ime_range replacement;
    ime_range selection;
} ime_preedit;
```

`replacement` は未確定文字列が置き換える文書範囲、`selection` は変換中の選択範囲を表す。各範囲の基準、端点の扱い、仮想文書と確定済み文書の位置の対応は API 仕様で明文化する。

## Unicode と位置表現

共通 API では文字列を UTF-8 とし、範囲の位置は UTF-8 のバイトオフセットで表す。バックエンドとの境界で、各 API が使う単位との相互変換を行う。

| バックエンド | 主な位置単位 |
| --- | --- |
| Windows | UTF-16 コード単位 |
| macOS | UTF-16 コード単位 |
| Wayland | UTF-8 バイト位置 |
| IBus | API ごとに定義される文字位置 |
| XIM | API や入力スタイルに依存 |

`あ😀A` の場合、文字境界は次の位置に対応する。

| 境界 | 先頭 | `あ` の直後 | `😀` の直後 | `A` の直後 |
| --- | ---: | ---: | ---: | ---: |
| UTF-8 バイト位置 | 0 | 3 | 7 | 8 |
| UTF-16 コード単位の位置 | 0 | 1 | 3 | 4 |

共通モジュールでは `ime_utf8_to_utf16_offset`、`ime_utf16_to_utf8_offset`、`ime_codepoint_to_utf8_offset` に相当する位置変換を行う。`ime_utf8_validate` と `ime_utf8_is_boundary` に相当する処理を用意し、文字列の妥当性とオフセットの境界を検証する。IME 通信用に必要な処理は小規模なモジュールにまとめられる。書記素クラスタ単位のカーソル移動や文字の描画はアプリケーション側で扱う。

## 編集トランザクション

関連する編集操作は一つのトランザクションとしてアプリケーションに渡す。たとえば Wayland `text-input-v3` では、未確定文字列の更新、確定文字列、周辺文字列の削除要求を蓄積し、`done` を受信した時点でまとめて扱う。

```c
typedef enum {
    IME_EDIT_REPLACE,
    IME_EDIT_SET_SELECTION,
    IME_EDIT_SET_PREEDIT,
    IME_EDIT_CLEAR_PREEDIT
} ime_edit_type;

typedef struct {
    ime_edit_type type;
    ime_range range;
    ime_string text;
} ime_edit;

typedef struct {
    uint64_t base_revision;
    const ime_edit *edits;
    size_t edit_count;
} ime_transaction;
```

トランザクションは再変換、選択範囲の置換、Undo・Redo との連携に使う。`base_revision` は編集要求の前提となる文書状態を示し、非同期で届いた要求が古い状態を参照していないかの判定に使う。入力欄が切り替わった後の遅延イベントは、文書リビジョンとフォーカス世代を使って扱う。
