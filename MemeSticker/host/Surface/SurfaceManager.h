//============================================================
// SurfaceManager
//   「サーフェス＝プラグインに貸し出すウィンドウ領域」の台帳。
//   位置・大きさ・Z順・表示・ドラッグはすべてホスト(ここ)が
//   スクリーン座標で一元管理し、プラグインには
//   ローカル座標しか見せない…という設計の土台部分。
//
//   ※継承は使わない。Surfaceはただのデータ(POD寄り)であり、
//     振る舞いの差はプラグインの関数テーブル委譲で表現する。
//
//   台帳の鎖（同じウィンドウの中の重なり順）：
//     システム台帳（層4。基盤専用）  ← 描画は後、当たり判定は先
//     通常の台帳（層3。プラグイン・ランチャー等）
//   通常の台帳に「上の台帳」を教えておくと、上の台帳がその場所でクリックを拾う時、
//   通常の台帳は「何も無い」と答える。既存の「カーソルの下は自分か」の確かめが、
//   そのまま正しく動く。DLLの窓口は通常の台帳しか見ないので、DLLがシステム台帳に
//   触る手段は構造上無い。
//   鎖でつなぐのは同じウィンドウの中だけ。別のウィンドウ（デスクトップ層）との
//   順序はOSの重なり順で決まるので、鎖にはつながない。
//
//   サーフェスIDは、全部の台帳で1つの発行元（SurfaceIdSource）を共有する。
//   IDが台帳をまたいで重ならないので、層を移ってもIDが変わらない
//   （DLLが覚えているIDが、デスクトップ層に移った後もそのまま使える）。
//============================================================
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vector>
#include <functional>
#include "Placement.h"
#include "Plugin.h"
#include "AnimationPlayer.h"

// サーフェスの層（レイヤー）属性。配置の奥行きと役割を表す。
//   Desktop … デスクトップ壁紙相当（奥）。将来実装
//   Front   … 常に前面のツール層（今のメイン。ここだけ実処理あり）
//   Game    … Frontの手前。ゲーム実行画面用（構造はFrontと同じ、今は器のみ）
//   System  … 最前面の通知層。基盤だけが使える（DLL不可）。今は器のみ
enum class Layer { Desktop, Front, Game, System };

// サーフェスIDの発行元。複数の台帳で共有すると、IDが台帳をまたいで重ならない。
// 共有しない台帳は、自分で1から数える（テスト・単体での利用）。
class SurfaceIdSource
{
public:
	int Next() { return m_next++; }
private:
	int m_next = 1;
};

struct Surface
{
	int  id = 0;
	Placement placement = {};  // 位置の元データ（アンカー＋オフセット＋サイズ）。絶対座標は持たない
	bool visible = true;

	// 色版Createで使用。プラグイン版では未使用
	float r = 1, g = 1, b = 1, a = 1;

	// SDK接続点
	const   IPlugin* plugin = nullptr;
	int     pluginSurfaceId = 0;	// プラグインから見たサーフェス番号
	const void* owner = nullptr;	// 所有プラグインの識別（アンロード一括破棄用）

	// 画像版Createで使用。Rendererのテクスチャ番号（1始まり、0=画像なし）
	int     textureIndex = 0;

	// アニメ再生（GIF等）。frameCount>1でアニメとして扱う。
	// 経過時間はホストが配るデルタで進める。速度可変の土台としてspeedを持つ。
	int     frameCount = 1;              // 総コマ数（1=静止画）
	std::vector<int> frameDelaysMs;      // 各コマの遅延(ms)。GIF由来
	double  elapsedMs = 0.0;             // 再生位置（経過時間）
	double  speed = 1.0;                 // 再生速度倍率（今は常に1.0）
	bool    loop = true;                 // ループ再生するか

	// アニメclip（範囲再生）。useClip=trueなら frameCount 全体でなく
	// clip の範囲(start〜end)を再生する。名前管理は後で（今は単体）。
	bool    useClip = false;
	AnimationClip clip;

	// 層属性。default Front（今のメイン層）。描画順・役割の区別に使う。
	Layer   layer = Layer::Front;

	// 基盤のマウスドラッグで動かせるか。default true（掴んで動かせるのが基準）。
	// 全面透過でDLL内座標を持つゲーム等は false にして、基盤に動かされないようにする
	// （OnHitTestのクリック判定とは別軸：クリックは拾うが位置は基盤に触らせない、が可能）。
	bool    draggable = true;

	// 持ち主のプラグインID（フォーカスの識別用）。基盤サーフェスは基盤ID。
	int     pluginId = MEMESTICKER_HOST_PLUGINID;

	// ポーズ時も描画を続けるか。default false ＝非表示ポーズで描画も止まる。
	// タイマー等「隠れても見せ続けたい」稀なサーフェスだけ true にする。
	bool    keepDrawing = false;

	// ホスト自身のサーフェス内描画（DLLのOnDrawと同じ位置づけのホスト版）。
	// あればRenderManagerがDrawContextを渡して呼ぶ。ランチャーUI等で使う。
	std::function<void(const DrawContext*)> onDrawHost;

	// ホスト自身のクリック判定（DLLのOnHitTestと同じ位置づけのホスト版）。
	// 1=不透明（このサーフェスが拾う）/ 0=透明（下へ素通し）。
	// 未設定なら矩形全体が不透明。DLLと同じ二段判定の経路に乗るので、
	// ランチャーのボタン判定もプラグインと同じ仕組みで書ける。
	std::function<int(const HitTestContext*)> onHitTestHost;
};

class SurfaceManager
{
public:
	// 基準モニタ矩形をセット（resolveToAbsolute の reference）。
	// 起動時と WM_DISPLAYCHANGE で main から渡す。今はプライマリ1枚。
	void SetMonitorRect(const RECT& r) { m_monitorRect = r; }

	// この台帳の上に重なる台帳（同じウィンドウの中の、より手前の層）を教える。
	// 上の台帳がクリックを拾う場所では、この台帳は「何も無い」と答える。
	void SetAbove(const SurfaceManager* above) { m_above = above; }

	// IDの発行元を共有する（最初の Create より前に呼ぶ）。差さなければ台帳ごとに1から数える
	void SetIdSource(SurfaceIdSource* source) { m_idSource = source; }

	// この台帳の層。作ったサーフェス・受け入れたサーフェスの layer にこの値を書く
	void  SetLayer(Layer layer) { m_layer = layer; }
	Layer GetLayer() const { return m_layer; }

	// 生成順=描画順(後ろほど手前)。将来はZ変更APIを足す。
	// 位置は Placement で受け取る（絶対RECTでは受けない）。
	 // 色版（デバッグ用）
	int  Create(const Placement& p, float r, float g, float b, float a);

	// 画像サーフェスを作る（所有者は基盤自身＝owner無し）。
	// textureIndex は Renderer が発行した番号（1始まり）。
	// frameCount>1 なら GIF アニメ。delays は各コマ遅延(ms)。
	int  CreateImage(const Placement& p, int textureIndex,
	                 int frameCount = 1, const std::vector<int>& delays = {}, bool loop = true);

	// clip（範囲・速度・ループ）で再生する画像サーフェスを作る（範囲再生の単体テスト用）。
	// frameCount はテクスチャ配列の総コマ数（AdvanceAnimations判定用）。
	int  CreateImageClip(const Placement& p, int textureIndex, int frameCount, const AnimationClip& clip);

	// ホストが中身を自分で描くサーフェスを作る（ランチャーUI等。DLLのOnDraw相当）。
	// onDraw は毎フレーム DrawContext を受け取り、サーフェス内をローカルAnchorで描く。
	// onHitTest を渡すと、DLLのOnHitTestと同じくピクセル単位の判定ができる
	// （省略時は矩形全体が不透明）。
	int  CreateHostDraw(const Placement& p, std::function<void(const DrawContext*)> onDraw,
	                    std::function<int(const HitTestContext*)> onHitTest = nullptr);

	// アニメ再生を進める（ホストがデルタタイムを配る）。
	// アニメサーフェス（frameCount>1）が1つでもあれば true（再描画が必要）。
	bool AdvanceAnimations(double deltaMs);

	// アニメサーフェスがあるかだけ判定（進めない）。メインループの待ち判定用。
	bool HasAnimation() const;

	//--- フォーカス（キー入力の宛先）---------------------------------
	// クリック位置に当たるサーフェスの所有プラグインをフォーカスにする。
	// 普通のウィンドウと同じ「触ったものがアクティブ」。当たらなければ更新しない
	// （デスクトップを触ってもフォーカスは前のまま、という自然な挙動）。
	void UpdateFocus(int x, int y);
	// 今フォーカス中のプラグインID（キー入力の宛先）。0=無し / 1=基盤 / 2〜=DLL。
	int  FocusedPluginId() const { return m_focusedPluginId; }

	// フォーカスを外す（プラグインの停止・アンロード時に呼ぶ）。
	// 消えたDLLへキーイベントを配らないための後始末。
	void ClearFocus() { m_focusedPluginId = MEMESTICKER_NO_FOCUS; }

	// フォーカスを指定して与える（ショートカットで表示に戻した時など、
	// クリック以外の経路でアクティブにしたい場合に使う）。
	void SetFocus(int pluginId) { m_focusedPluginId = pluginId; }

	//--- ポーズ制御 -----------------------------------------------
	// ポーズ理由は複数ありうる（今は非表示ポーズのみ。明示ポーズは将来DLL窓口で）。
	// 「どれか1つでもポーズなら止まる」設計。再表示で非表示ポーズだけ解ける。

	// 非表示ポーズの設定（基盤がオーバーレイを隠す/戻す時に呼ぶ）。
	void SetHiddenPause(bool paused) { m_hiddenPause = paused; }
	bool IsPaused() const { return m_hiddenPause; }   // 将来: m_hiddenPause || m_explicitPause

	// このサーフェスを今描くべきか。ポーズ中でも keepDrawing なら描く。
	bool ShouldDraw(const Surface& s) const {
		return !IsPaused() || s.keepDrawing;
	}

	// オーナー指定でサーフェスを作る（プラグイン版の実体はこれを使う）
	int  CreateOwned(const Placement& p, const IPlugin* plugin, int pluginSurfaceId, const void* owner, int pluginId);
	
	// 指定オーナーのサーフェスを全削除（プラグインのアンロード時に使う）
	void DestroyByOwner(const void* owner);

	// 指定オーナーのサーフェスをまとめて表示／非表示にする。
	// プラグイン単位の表示切替に使う（中身は動いたまま、画面から消すだけ）。
	void SetVisibleByOwner(const void* owner, bool visible);
	
	// 単一サーフェスをIDで削除
	void Destroy(int id);

	// ID指定で位置・大きさを更新する（DLLがプログラムで動かす：AI・キー移動等）。
	// 描画もクリック判定もこの placement を見るので、掴める範囲がキャラに追従する。
	void SetPlacement(int id, Placement placement);

	// ID指定で現在の位置・サイズを取得する。位置の真実は台帳が持つので、
	// DLLが自分で座標を覚えず、動かす前にここへ問い合わせる（二重管理を避ける）。
	// 見つからなければ false（out は変更しない）。
	bool GetPlacement(int id, Placement& out) const;

	// ID指定で「基盤のマウスで動かせるか」を切り替える（全面透過ゲーム等で false に）。
	void SetDraggable(int id, bool draggable);

	// 指定サーフェスを一番手前へ（台帳の並びを動かすだけ）。
	// 持ち主が requiredPluginId と違えば何もしない（他人の物は動かせない）。
	// 生成順＝描画順という規則は変えず、並び自体を変えることで対応する。
	// フォーカスには触らない。「見えること」と「入力の宛先」は別の軸で、
	// ホットキーで出す時に頼んでいるのは前者だけ
	//（キーが効いても画面が奥にあって触れなければ逃げ道にならない）。
	bool BringToFront(int id, int requiredPluginId);

	// あるプラグインのサーフェスを全部、一番手前へ（その中の前後は保つ）。
	// 基盤が決まりに沿って並べ直す時に使う（起動演出を、後から起動した物より手前に置く等）。
	// 動いたら true
	bool BringPluginToFront(int pluginId);

	// 現在のサーフェス枚数（プラグイン0枚時のフォールバック判定などに使う）
	int Count() const { return (int)m_surfaces.size(); }

	// 一次判定(矩形)＋プラグインがあればOnHitTestで二次判定
	bool HitTest(int x, int y) const;

	// その座標でクリックを拾う最前面サーフェスのID（無ければ0）。
	// 重なり順を無視して操作されないよう、UI側が「今カーソルの下は自分か」を
	// 確かめるために使う。
	int  TopmostIdAt(int x, int y) const;

	// その座標でクリックを拾う最前面サーフェスの持ち主（無ければ MEMESTICKER_NO_FOCUS）。
	// 上の台帳（基盤専用）が拾う場所では、基盤（MEMESTICKER_HOST_PLUGINID）を返す。
	// ホットキーの対象を「カーソルの下」で決めるために使う。
	// 判定は TopmostIdAt と同じ経路（矩形＋OnHitTest）なので、
	// クリックが当たる物と対象になる物が一致する。
	int  TopmostPluginIdAt(int x, int y) const;

	// サーフェスの持ち主のプラグインID（無ければ MEMESTICKER_NO_FOCUS）。
	// DLLが他人のサーフェスで文字入力を始めないよう、窓口で確かめるのに使う。
	int  PluginIdOf(int id) const;

	// このIDのサーフェスがこの台帳にあるか
	bool Contains(int id) const;

	//--- 台帳の間の移動（層の切替）---------------------------------------
	// 取り出す：この台帳から外して out に渡す。見つからなければ false（out は変えない）。
	// 掴んでいる物を取り出したら、ドラッグは終える。
	bool Detach(int id, Surface& out);
	// 受け入れる：一番手前に置く。IDはそのまま（同じ発行元を共有する台帳の間で使う）。
	// IDが無効・同じIDが既にある時は何もしない（false）。
	bool Attach(const Surface& s);
	// from の id を、to の一番手前へ移す。無い・移す先に同じIDがある時は何もしない（false）
	static bool Transfer(SurfaceManager& from, SurfaceManager& to, int id);

	// この持ち主のサーフェスが1枚でもあるか（描き直しを、そのDLLがいる層にだけ回すため）
	bool HasOwner(const void* owner) const;

	// 中身が変わった回数（作る・消す・動かす・見せる/隠す・並び替え・移動）。
	// 描く側は前回の値と比べ、変わっていたら描き直す。DLLが描き直しを頼み忘れても、
	// 消えた・動いたサーフェスの古い絵が残らないようにするため。
	unsigned Revision() const { return m_revision; }

	// ドラッグ（ホストの責務。プラグインは自分が動いたことを知らなくてよい）
	bool BeginDrag(int x, int y);         // 掴めたらtrue（同時に最前面へ）
	void UpdateDrag(int x, int y);
	void EndDrag();
	bool IsDragging() const { return m_dragIndex >= 0; }
	// 掴んでいるサーフェスのID（掴んでいなければ0）。離した後に位置を保存する時に使う
	int  DraggingId() const { return m_dragIndex >= 0 ? m_surfaces[m_dragIndex].id : 0; }

	// --- 描画側（RenderManager）へ状態を読み取り専用で渡す窓口 ---
	// 台帳は描画の実体を持たない。RenderManager がこれらを使って描く。
	// const で返すので描画側から台帳を書き換えることはできない。
	const std::vector<Surface>& Surfaces()   const { return m_surfaces; }
	const RECT&                 MonitorRect() const { return m_monitorRect; }

private:
	int FindTopmostAt(int x, int y) const;   // 手前から探す。見つからなければ-1
	// 上の台帳がこの場所でクリックを拾うか（拾うなら、この台帳は何も無いと答える）
	bool CoveredAbove(int x, int y) const { return m_above && m_above->HitTest(x, y); }
	const SurfaceManager* m_above = nullptr;

	// 新しいID。発行元を共有していればそこから、無ければ自分で数える
	int NewId() { return m_idSource ? m_idSource->Next() : m_nextId++; }

	std::vector<Surface> m_surfaces;
	SurfaceIdSource* m_idSource = nullptr;
	unsigned m_revision = 0;          // 中身が変わった回数（Revision）
	int   m_nextId = 1;
	Layer m_layer = Layer::Front;     // この台帳の層
	int   m_dragIndex = -1;      // ドラッグ中のインデックス（m_surfaces基準）
	POINT m_dragGrab = {};      // 掴んだ位置と(絶対)左上の差分
	RECT  m_monitorRect = {};    // 座標解決の基準。main からセットされる
	bool  m_hiddenPause = false; // 非表示ポーズ中か（将来: 明示ポーズと OR）
	int   m_focusedPluginId = MEMESTICKER_NO_FOCUS;   // 最後に触られたサーフェスの持ち主ID（0=無し）
};
