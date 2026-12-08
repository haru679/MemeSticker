//============================================================
// HotkeyManager — ホットキーの一覧を持ち、押されたキーが該当するか答える。
//
//   ・ホストも各プラグインも、同じ形式の hotkey.json で申告する
//   ・「どの機能か」は owner（プラグインID）と id（機能名）の組で決まる
//   ・判定はフックから呼ばれるので軽さを厳守する。実際の処理はメインループへ回す
//
//   停止中のプラグインのキーは既定で奪わない（押しても何も起きないのに
//   他アプリでも使えない、という状態を作らないため）。起動用のホットキーが
//   欲しい場合だけ whileStopped で明示する。
//============================================================
#pragma once
#include <map>
#include <string>
#include <vector>
#include "Hotkey.h"
#include <windows.h>

struct HotkeyEntry {
	int         owner = 0;        // プラグインID（1=基盤、2〜=DLL）
	std::string id;               // 機能の識別子（DLL内で一意）
	std::string name;             // 一覧に出す表示名
	std::string desc;             // キー設定の詳細欄に出す説明（省略可）
	HotkeyCombo defaultCombo;     // 作者が決めた既定
	HotkeyCombo combo;            // 今の割り当て（未割り当てなら vk==0）
	bool        whileStopped = false;  // 持ち主が停止中でも受け取るか

	// このキーを自分だけのものにするか。既定は false ＝ 同じキーを持つ他の項目へ
	// そのまま流す（重ねるのはユーザーの自由）。true を立てた項目はそこで止め、
	// 後ろへは渡さない。「同時に鳴ると困る」と作者が判断した時だけ立てる。
	// マウスフックの「素通しが既定、必要な時だけ横取り」と同じ向き。
	bool        exclusive = false;

	// 停止中に押されて基盤が起動した時、その起動直後にも通知を配るか。
	// 既定は配らない（起動すれば OnInit が走るので二重に効く）。
	// 「押したら立ち上がって、そのまま開く」を出したい項目だけ立てる。
	bool        deliverOnStart = false;

	// 開発用の項目か。持ち主（基盤・DLL）が開発版の時だけ読み込む（Plugin.h の開発版の印）。
	// 普通の起動では登録もキー一覧への表示もしない（審査や配布で誤って押されないように）。
	bool        debug = false;

	// DLL が実行中に足した項目か（AddDynamic）。hotkey.json の読み直しでは消さず、
	// RemoveDynamic で消せるのはこれだけ。
	bool        dynamic = false;

	// キーが付いていない間は、キー設定の一覧に出さない（DLL の AddHotkey の MS_HOTKEY_HIDE_UNASSIGNED）
	bool        hideUnassigned = false;

	// 設定の保存・参照に使う鍵。プラグインをまたいで一意になる。
	std::string Key() const { return std::to_string(owner) + ":" + id; }
};

// 発動した機能。フックは「何が押されたか」だけを積み、処理はメインループが行う。
struct HotkeyFired {
	int         owner;
	std::string id;
	bool        deliverOnStart = false;   // 起動直後にも配るか（申告どおり運ぶ）
};

class HotkeyManager
{
public:
	// 一覧に追加する。同じ owner と id があれば上書きする。
	void Add(const HotkeyEntry& e);

	// hotkey.json を読んで一覧へ加える。ホストもプラグインも同じ形式。
	// ファイルが無ければ何もしない（ホットキーを使わない＝走査の対象外）。
	//   path  … hotkey.json の場所
	//   owner    … このファイルの持ち主（1=基盤、2〜=DLL）
	//   devBuild … 持ち主が開発版か。開発版の時だけ debug を立てた項目も読む
	// 戻り値：読み込んだ件数
	int LoadFromFile(const std::wstring& path, int owner, bool devBuild = false);

	// LoadFromFile の中身。ファイルを開いた後の処理で、テストからも呼べる。
	int LoadFromText(const std::string& text, int owner, bool devBuild = false);

	// 持ち主に関係なく、debug を立てた項目を全部読む（テスト用）。
	void SetDevMode(bool on) { m_devMode = on; }
	bool IsDevMode() const { return m_devMode; }

	// 既定に対する「ユーザーの変更差分」を当てる／書き出す。
	//   hotkey.json … 作者が決めた既定（読むだけ。触らない）
	//   config      … 変更した項目だけを持つ（自動生成）
	// 項目が無い＝既定のまま、"key" が空＝割り当てを消した、として区別する。
	// 生のファイルを書き換えると既定が失われるので、必ずこの2枚で持つ。
	// 読んだ差分は持ち主ごとに覚えておく。まだ足されていない項目（実行中に足す物）にも、
	// 足された時に当てる。消した項目の差分も、書き出す時に残す（足し直せば戻る）。
	int  ApplyOverrides(const std::wstring& path, int owner);
	int  ApplyOverridesText(const std::string& text, int owner);   // ファイルを開いた後の処理（テスト用にも）
	bool SaveOverrides(const std::wstring& path, int owner);
	std::string OverridesText(int owner);                          // 書き出す中身（差分が無ければ空）

	// 指定プラグインのぶんを全て取り除く（アンロード時に呼ぶ）。覚えた差分も捨てる
	void RemoveByOwner(int owner);

	// 実行中に足す（DLL の AddHotkey）。同じ id の実行中に足した項目があれば名前・説明・既定を入れ替え、
	// 今の割り当ては残す。新しく足す時は、覚えている差分があればそれを、無ければ既定を当てる。
	// 一覧の並び（持ち主の順）を保つよう、同じ持ち主の最後に入れる。
	// hotkey.json の項目と同じ id は足せない（false）。
	bool AddDynamic(const HotkeyEntry& e);
	// 実行中に足した項目を消す。既定と違う割り当ては差分として覚えておく（足し直せば戻る）
	bool RemoveDynamic(int owner, const std::string& id);
	// hotkey.json の項目だけを取り除く（読み直す前に。実行中に足した項目は残す）
	void RemoveStaticByOwner(int owner);

	// 押されたキーが該当するか調べ、するなら発動を積んで true を返す。
	// true を返した時、呼び出し側はそのキーを消費する（他アプリへ流さない）。
	// 割り当てたキーだけを消費し、それ以外は完全に素通しする方針は変えない。
	//
	// 一覧の中では既定で「流す」。同じキーを持つ項目が複数あれば全部が発動する
	// （重ねるのはユーザーの自由）。exclusive を立てた項目に当たった時点で
	// そこで打ち切る。一覧は owner 順＝基盤が先頭なので、後から入った DLL が
	// 基盤のキーを止めることは構造上できない（逃げ道が守られる）。
	//   isRunning … その owner が今動いているかを答える関数
	// ※ フックから呼ばれる。重い処理はここでやらない。
	template <class IsRunningFn>
	bool OnKeyDown(int mods, int vk, IsRunningFn isRunning) {
		bool any = false;
		for (const HotkeyEntry& e : m_entries) {
			if (!e.combo.IsAssigned()) continue;
			if (e.combo.vk != vk || e.combo.mods != mods) continue;

			// 停止中は既定で奪わない（whileStopped を立てた物だけ受ける）
			if (!e.whileStopped && !isRunning(e.owner)) continue;

			m_fired.push_back(HotkeyFired{ e.owner, e.id, e.deliverOnStart });
			any = true;
			if (e.exclusive) break;   // ここで止める
		}
		return any;
	}

	// 積まれた発動を取り出して空にする（メインループが毎フレーム呼ぶ）。
	std::vector<HotkeyFired> TakeFired();

	// 割り当ての変更。空の組み合わせを渡せば「割り当てを消す」になる。
	bool SetCombo(int owner, const std::string& id, const HotkeyCombo& c);
	// 既定に戻す
	bool ResetCombo(int owner, const std::string& id);

	// 同じ組み合わせを使っている項目が他にあるか。自分自身は数えない。
	// 割り当て無しは衝突しない。
	bool IsConflicting(int owner, const std::string& id) const;

	// 設定画面の表示に使う、キーの重なり具合。
	// 重なっていること自体は異常ではない（意図的に重ねる使い方がある）ので、
	// 「重なっている」と「実際に発動しない」を分けて答える。
	struct HotkeyConflict {
		bool        shared  = false;   // 同じキーの項目が他にもある（区別だけ付ける）
		bool        blocking = false;  // 自分が止める側（exclusive で重なっている）
		bool        blocked = false;   // 自分より前で止められていて発動しない
		std::string blockedBy;         // 止めている項目の表示名（blocked の時）
	};
	HotkeyConflict Conflict(int owner, const std::string& id) const;

	const std::vector<HotkeyEntry>& Entries() const { return m_entries; }

private:
	HotkeyEntry* Find(int owner, const std::string& id);
	const HotkeyEntry* Find(int owner, const std::string& id) const;

	std::vector<HotkeyEntry> m_entries;
	std::vector<HotkeyFired> m_fired;   // フックが積み、メインループが取り出す
	bool m_devMode = false;             // debug の項目を読み込むか
	// 持ち主ごとの、既定と違う割り当て（id → キー）。読んだ差分と、消した項目の割り当て
	std::map<int, std::map<std::string, HotkeyCombo>> m_overrides;
};
