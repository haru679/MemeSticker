//============================================================
// SurfaceManager
//   「サーフェス＝プラグインに貸し出すウィンドウ領域」の台帳。
//   位置・大きさ・Z順・表示・ドラッグはすべてホスト(ここ)が
//   スクリーン座標で一元管理し、プラグインには
//   ローカル座標しか見せない…という設計の土台部分。
//
//   ※継承は使わない。Surfaceはただのデータ(POD寄り)であり、
//     振る舞いの差はプラグインの関数テーブル委譲で表現する。
//============================================================
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vector>

class Renderer;

struct Surface
{
    int  id      = 0;
    RECT rect    = {};        // 透明ウィンドウ(≒スクリーン)座標
    bool visible = true;

    // デモ用の塗り色（プラグイン接続後は OnDraw 委譲に置き換え）
    float r = 1, g = 1, b = 1, a = 1;

    // 将来のSDK接続点：
    //   const IPlugin* plugin;   … OnDraw / OnHitTest / OnInput の関数テーブル
    //   int pluginSurfaceId;     … プラグイン側から見たサーフェス番号
};

class SurfaceManager
{
public:
    // 生成順=描画順(後ろほど手前)。将来はZ変更APIを足す。
    int  Create(const RECT& rect, float r, float g, float b, float a);
    void Destroy(int id);

    // 一次判定(矩形)。ヒットした場合、将来はそのプラグインの
    // OnHitTest(ローカル座標) を呼ぶ二次判定をここに追加する。
    bool HitTest(int x, int y) const;

    // ドラッグ（ホストの責務。プラグインは自分が動いたことを知らなくてよい）
    bool BeginDrag(int x, int y);         // 掴めたらtrue（同時に最前面へ）
    void UpdateDrag(int x, int y);
    void EndDrag();
    bool IsDragging() const { return m_dragIndex >= 0; }

    void Draw(Renderer& renderer) const;

private:
    int FindTopmostAt(int x, int y) const;   // 手前から探す。見つからなければ-1

    std::vector<Surface> m_surfaces;
    int   m_nextId    = 1;
    int   m_dragIndex = -1;      // ドラッグ中のインデックス（m_surfaces基準）
    POINT m_dragGrab  = {};      // 掴んだ位置とrect左上の差分
};
