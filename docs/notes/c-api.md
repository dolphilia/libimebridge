# 公開 C API

[設計ノート一覧](README.md)

以下の型名と関数名は API の形を示す草案。文書の位置表現と編集要求は [共通テキスト入力モデル](text-model.md) にまとめる。

## API の構成

| 分類 | 内容 |
| --- | --- |
| Runtime | 初期化と終了、バックエンドの管理 |
| Surface | ネイティブウィンドウやビューとの接続 |
| Context | 入力状態、フォーカス、変換のリセット |
| Document | 文書の参照と編集、位置の問い合わせ |
| Event | 変換状態、入力結果、候補情報の通知 |
| Extension | OS 固有の追加機能とイベント処理への接続 |

## 基本 API

```c
typedef struct ime_runtime ime_runtime;
typedef struct ime_surface ime_surface;
typedef struct ime_context ime_context;

ime_result ime_runtime_create(
    const ime_config *config,
    ime_runtime **out_runtime
);
void ime_runtime_destroy(ime_runtime *runtime);

ime_result ime_surface_create(
    ime_runtime *runtime,
    const ime_native_surface *native,
    ime_surface **out_surface
);
void ime_surface_destroy(ime_surface *surface);

ime_result ime_context_create(
    ime_surface *surface,
    const ime_client *client,
    ime_context **out_context
);
void ime_context_destroy(ime_context *context);

ime_result ime_context_focus(ime_context *context);
ime_result ime_context_blur(ime_context *context);
ime_result ime_context_reset(ime_context *context);

ime_result ime_context_notify_text_changed(
    ime_context *context,
    const ime_text_change *change
);
ime_result ime_context_notify_layout_changed(ime_context *context);

ime_capabilities ime_context_get_capabilities(const ime_context *context);
```

## 文書とレイアウトのコールバック

入力コンテキストの作成時に `ime_client` を登録する。バックエンドは OS からの問い合わせに応じて文書情報や表示位置を同期的に取得し、編集要求をトランザクションとして渡す。変換状態などの通知には `on_event` を使う。

```c
typedef struct {
    uint32_t struct_size;
    void *userdata;

    ime_result (*get_document_info)(
        void *userdata,
        ime_document_info *out_info
    );
    ime_result (*get_text)(
        void *userdata,
        ime_range range,
        ime_text_buffer *out
    );
    ime_result (*apply_transaction)(
        void *userdata,
        const ime_transaction *transaction,
        uint64_t *out_revision
    );
    ime_result (*get_text_rect)(
        void *userdata,
        ime_range range,
        ime_range *out_actual_range,
        ime_rect *out_rect
    );
    ime_result (*hit_test)(
        void *userdata,
        ime_point point,
        uint64_t *out_offset
    );
    void (*on_event)(
        void *userdata,
        const ime_event *event
    );
} ime_client;
```

| コールバック | 用途 |
| --- | --- |
| `get_document_info` | 現在の文書情報を取得する |
| `get_text` | 指定された範囲のテキストを取得する |
| `apply_transaction` | IME の編集要求を文書と入力状態に反映し、適用後の文書リビジョンを返す |
| `get_text_rect` | サーフェスの左上を基準とする論理座標で、指定した文字範囲の位置を取得する |
| `hit_test` | 座標から文字位置を取得する |
| `on_event` | 入力・変換の状態変更などを通知する |

## 利用形態とヘッダー

| 利用形態 | 想定する用途 | ヘッダー案 |
| --- | --- | --- |
| Simple API | ゲームや簡単なテキスト入力欄 | `ime_simple.h` |
| Document API | エディタ、独自 GUI、ワープロ | `ime.h`、`ime_types.h` |
| Native API | ネイティブイベントとの接続、OS 固有機能の制御 | `ime_win32.h`、`ime_macos.h`、`ime_x11.h`、`ime_wayland.h` |

Simple API は Document API の上に構築し、文書モデルやバックエンドの実装を共有する。Native API の接続要件と Win32 の組み込み例は [プラットフォーム別バックエンド](backends.md) を参照。

## 仕様化が必要な契約

- 文字列、バッファ、イベント、`userdata` の所有権と有効期間。
- `struct_size` を使う公開構造体のバージョニングと ABI の互換性。
- UI スレッドを原則とする呼び出し制約、同期コールバックの再入可能範囲、エラーの返し方。
- 文書やレイアウトの変更通知のタイミング、座標系と単位、変換の終了・キャンセル時の状態遷移。
- ネイティブ接続の解除と遅延イベントの扱い、パスワード欄などの入力用途に応じた周辺文字列の公開範囲。
