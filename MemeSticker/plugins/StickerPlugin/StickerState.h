// ============================================================
//  StickerState — ステッカーのデータ（作った物・貼った1枚・レイアウト・プリセット）と、
//  プラグイン全体の状態。画面の部品（UiWidgets）もここに持つ。
//  状態だけから決まる小さな問い合わせ（編集中か・選んでいる1枚・行と添字の変換・構え）も置く。
// ============================================================
#pragma once
#include "StickerDefs.h"
#include "InputState.h"
#include "UiWidgets.h"
#include <windows.h>
#include <string>
#include <vector>

// 作ったステッカー。貼る前の「型」。
struct Sticker {
	std::string name;        // ユニークID（持ち主の中で）。フォルダ名と一致させる
	std::string image;       // フォルダ内のファイル名
	std::string owner;       // 空＝自分の stickers/。それ以外は同梱しているレイアウトの名前
	std::string action;      // クリックで開く物（URL・ファイル・アプリ。空＝何もしない）
	bool  imported = false;  // 単体で取り込んだ（他の人が作った）。同梱の物も他の人の物として扱う
	float scale = 1.0f;      // 元解像度に対する既定の倍率
	int   srcW = 0, srcH = 0;// 元の解像度
	int   tex = 0;           // 読み込み済みテクスチャ（貼る時・一覧に出す時に初めて読む）
	bool  texLoading = false;// 基盤が別の作業で読んでいる途中（読み終わるまで描かない）
	int   frameCount = 1;    // 1なら静止画
	std::vector<int> delays; // 各コマの表示時間(ms)
	int   legacyInteract = kDraggable;   // 古い配置データを読む時だけ使う（以前は種類単位で持っていた）
	long long created = 0;   // 作った時刻（フォルダの作成時刻。一覧の「新しい順」に使う）
	bool  removed = false;   // 削除済み（添字をずらさないため、配列からは消さない）
};

// 貼った1枚。属性は1枚ごとに持つ。
struct Item {
	int       sticker = -1;
	Placement pl{};                      // 位置と大きさ（基準つき）
	float     scale = 1.0f;              // ステッカーの倍率にさらに掛ける
	int       interact = kClickOnly;
	int       layer = MS_LAYER_OVERLAY;
	// 表示中だけ
	int       localId = 0;
	int       hostId = 0;
	double    elapsedMs = 0.0;           // 再生位置は貼った1枚ごと
};

struct Layout {
	std::string name;        // フォルダ名（layouts/<名前>/）。下書きは空
	bool imported = false;   // 他の人から受け取った（同梱のステッカーを持つ）
	int  edit = kEditFree;   // 受け取った物をどこまで変えてよいか
	bool legacy = false;     // 古い形（layouts/<名前>.json）から読んだ。保存すると新しい形になる
	bool draft = false;      // まだ一度も保存していない（名前未定）
	bool dirty = false;      // 保存していない変更がある
	// 表示の設定（state.json）
	bool shown = false;      // 出すか（編集中は、これに関係なく出る）
	int  layerMode = kLayerDefault;
	bool parsed = false;     // 中身を読んだか（起動時は名前と決まりだけ）
	std::vector<Item> items; // 並び＝重なり順（後ろほど手前）
	std::vector<Item> saved; // 保存してある状態（出し直す時・保存せずに閉じた時に戻す）
};

// プリセット：どのレイアウトを、どの層の扱いで出すか。名前で持ち、並びは自分で決める。
// hk はホットキーの番号（id は "preset.<hk>"）。名前を変えても、並べ替えても変わらないので、
// ユーザーが付けたキーはそのプリセットに付いたまま
struct PresetEntry { std::string name; int layerMode = kLayerDefault; };
struct Preset { std::string name; std::vector<PresetEntry> layouts; int hk = 0; };

struct StickerState {
	const HostApi* host = nullptr;
	InputState input;
	UiStyle style;

	std::string dir;                 // 保存データの置き場所（user\data\StickerPlugin。末尾に \ なし）
	int  nextLocalId = kFirstItemId;

	std::vector<Sticker> stickers;
	std::vector<Layout>  layouts;    // 並び＝重なり順（後ろほど手前）。state.json の並びで戻す
	std::vector<Preset>  presets;
	std::vector<std::string> recent;   // 最近出したレイアウトの名前（新しい順。state.json に残す）
	std::vector<int>     warmQueue;    // 先に読んでおく画像（ステッカーの添字。1フレームに1枚）

	// 画面
	int  managerHostId = 0, editorHostId = 0;
	bool managerVisible = false, editorVisible = false;
	int  topPanel = kManager;        // 最後に前へ出したパネル（重なり順を戻す時に上にする）
	int  panelDrag[2] = { -1, -1 };  // パネルを基盤のマウスで動かせるか（題の行の上だけ。-1=まだ伝えていない）
	int  lineH = 20;                 // 直近に描いた時の文字の高さ（帯や行の位置合わせに使う）
	int  tab = 0;                    // 0=作る / 1=貼る
	bool folded = false;             // 作る・貼るの画面を題の行だけに畳んでいる
	int  editLayout = -1;            // 編集中のレイアウト（-1=無し）
	int  selItem = -1;               // 編集中に選んでいる1枚（items の添字）
	bool hideOthers = false;         // 編集中、他のレイアウトを隠す
	bool autoAnchor = true;
	Placement shownPl{};             // 位置の欄に出している値（動いたら書き直す）
	bool shownValid = false;
	std::string message;             // 直前の操作の結果
	std::string managerHint, editorHint;   // カーソルを乗せている物の説明
	UiButton btnPresetKey;           // 選んだプリセットに「キーを付ける」（詳細欄の中。位置は描く時に決まる）

	// 画面上の貼った物を押した時（離した時に、クリック・移動・基準の付け替えを判断する）
	int       pressHostId = 0;
	Placement pressPl{};
	bool      canvasDragging = false;   // 貼った物を掴んで動かしている（パネルを薄くして素通しにする）

	// 「もう一度押すと実行」（消す・保存せずに閉じる）
	const UiButton* armed = nullptr;
	int             armedPanel = 0;

	// ステッカー（管理）。1段目・タブ・検索・表示・並びは2つのタブで共通
	int      mgrTab = 0;             // 0=プリセット / 1=レイアウト
	UiButton btnMgrClose, btnOpenEditor, btnTabPreset, btnTabLayout;
	UiTextField mgrSearch;
	UiButton btnFilterAll, btnFilterShown, btnSort;
	int      mgrFilter[2] = { 0, 0 };   // タブごと 0=全部 / 1=表示中
	int      mgrSort[2] = { 0, 0 };     // タブごと 0=自分の順（レイアウトは重なり順）/ 1=名前順
	UiList   mgrList;
	UiListReorder mgrReorder;
	std::vector<int> mgrView;        // 一覧の行 → presets か layouts の添字
	int      mgrCursorY = 0;         // 掴んだ行をカーソルに付けて描くため

	// プリセットのタブ
	int      selPreset = -1;
	std::string activePreset;      // 今出しているプリセットの名前（1つだけ。空＝どれでもない）
	UiTextField presetNameField;     // 選んだプリセットの名前（打って確定すると変わる）
	UiButton btnPresetAdd, btnPresetSave, btnPresetDelete;

	// レイアウトのタブ
	int      selLayout = -1;
	UiDropdown layerDrop;
	UiButton btnEdit, btnDelLayout, btnImportLayout, btnExport;
	bool     exportPicking = false;  // 書き出し方を選んでいる
	UiButton btnExportFree, btnExportPosition, btnExportCancel;

	// ステッカーを作る・貼る（共通）
	UiButton btnTabCreate, btnTabPlace, btnCloseEditor, btnFold;

	// 作るタブ
	std::string pickedPath;
	int   pickedW = 0, pickedH = 0;
	UiTextField nameField, scaleField, actionField, libSearch;
	UiDropdown clickDrop;            // 機能：クリックした時にすること
	UiButton btnPick, btnBrowseAction, btnCreate, btnDeleteSticker, btnImportSticker, btnOpenFolder, btnRescan, btnLibSort;
	UiButton btnEditSticker, btnCancelEdit;
	int   libSort = 0;               // 0=新しい順 / 1=名前順
	int   selSticker = -1;           // 選んでいる自分のステッカー（stickers の添字）
	int   editSticker = -1;          // 上の欄で直している自分のステッカー（-1=新しく作る）
	unsigned long long lastLibClickMs = 0;   // 一覧のダブルクリック（同じ行を続けて押したら編集）
	int   lastLibClickRow = -1;
	// プレビュー：選んだ画像（まだステッカーになっていない物）は、基盤に別の作業で読んでもらう
	std::string previewPath;
	int   previewTex = 0;
	bool  previewLoading = false;
	// プレビューの右（画面の中での大きさ）：見る画面の大きさと、掴んで動かした位置（画面の幅・高さに対する真ん中の割合）
	UiDropdown monitorDrop;
	// 動かした後の真ん中の位置（画面の幅・高さに対する割合）。画面の外に出ると負や1超えになる
	float previewCX = 0.0f, previewCY = 0.0f;
	bool  previewMoved = false;   // false＝まだ動かしていない（決まった所に置く）
	bool  previewDragging = false;
	int   previewGrabX = 0, previewGrabY = 0;
	std::vector<int> libView;        // 一覧の行 → stickers の添字
	UiList   libList;

	// 貼るタブ
	UiTextField layoutNameField, searchField;
	UiButton btnOthers, btnSave;
	UiList   placeLibList;           // 貼れるステッカー（検索で絞った物）
	UiList   itemList;               // 貼った物（上ほど手前）
	UiListReorder itemReorder;       // ≡ を掴むか、長押しで並べ替え。左の一覧へ落とすと外す
	int      itemCursorX = 0, itemCursorY = 0;
	// 左の一覧から右の一覧へのドラッグ（落とした位置に貼る）
	int      libPressRow = -1;       // 押した行（動かしたら掴む）
	int      libPressX = 0, libPressY = 0;
	bool     libDragging = false;
	int      libDragSticker = -1;    // 掴んでいるステッカー（stickers の添字）
	UiButton btnAdd, btnRemoveItem, btnFront, btnBack;
	UiDropdown anchorDrop;
	UiTextField xField, yField, itemScaleField;
	UiButton btnAutoAnchor;
	UiButton btnInteract[3];         // 通常・無視・動かせる
	UiButton btnLayer[2];            // Overlay・Desktop

	UiTextInput textInput;           // 作る・貼るの欄とホストの文字入力をつなぐ
	UiTextInput mgrTextInput;        // 管理の欄（検索・プリセットの名前）
};

// --- 状態から決まる小さな問い合わせ ----------------------------------------

inline Layout* Editing(StickerState* st) {
	return (st->editLayout >= 0 && st->editLayout < (int)st->layouts.size()) ? &st->layouts[st->editLayout] : nullptr;
}

inline bool IsEditing(StickerState* st, const Layout& L) {
	const Layout* e = Editing(st);
	return e == &L;
}

inline Item* Selected(StickerState* st) {
	Layout* L = Editing(st);
	return (L && st->selItem >= 0 && st->selItem < (int)L->items.size()) ? &L->items[st->selItem] : nullptr;
}

// 受け取った「位置の調整だけ」のレイアウトか（倍率・触り方・層を変えられない）
inline bool PositionOnly(const Layout& L) { return L.imported && L.edit == kEditPosition; }

inline void Disarm(StickerState* st) { st->armed = nullptr; }

// 1回目は構えるだけ（false）。同じボタンをもう一度押したら true
inline bool ArmOrFire(StickerState* st, const UiButton& b, int panelHostId) {
	if (st->armed == &b) { Disarm(st); return true; }
	st->armed = &b;
	st->armedPanel = panelHostId;
	return false;
}

// 配置レイヤーの行 ↔ items の添字（上の行ほど手前＝items の後ろ）
inline int RowToItem(const Layout& L, int row) { return (int)L.items.size() - 1 - row; }

inline int ItemToRow(const Layout& L, int item) { return item < 0 ? -1 : (int)L.items.size() - 1 - item; }

inline std::string LayoutName(const Layout& L) { return L.draft ? std::string("（名前未定）") : L.name; }

// 選び直したら、詳細欄の古い結果は消す（今選んだ物の話と混ざらないように）
inline void ClearMessage(StickerState* st) { st->message.clear(); }
