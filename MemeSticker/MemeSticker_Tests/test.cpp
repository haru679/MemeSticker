//============================================================
// MemeSticker ホスト基盤のユニットテスト（Google Test）
//
// プラグイン(DLL)は第三者が作るため、異常な入力がホストに来うる。
// 異常入力でもホストが落ちず・状態を壊さないことを確認するのが主目的。
//============================================================
#include "gtest/gtest.h"
#include "PlacementResolve.h"
#include "SurfaceManager.h"
#include "DesktopZ.h"
#include "RectMath.h"

// ============================================================
// Placement 変換テスト
//   台帳は絶対座標を持たず「アンカー＋オフセット＋サイズ」で位置を保持し、
//   ドラッグのたびに絶対座標との変換が往復で走る。ここがズレると位置が
//   狂うため、変換の正しさを検証する。
// ============================================================
namespace {
    const RECT kRef = RECT{ 0, 0, 1920, 1080 };  // 基準モニタ矩形（プライマリ想定）

    // 正変換→逆変換で元に戻るか（anchorは入力として固定）
    void ExpectRoundTrip(Anchor a, int offX, int offY, int w, int h) {
        Placement src{ a, offX, offY, w, h };
        RECT abs = resolveToAbsolute(src, kRef);
        Placement back = placementFromAbsolute(abs, a, kRef);

        EXPECT_EQ(back.offX, src.offX);
        EXPECT_EQ(back.offY, src.offY);
        EXPECT_EQ(back.w, src.w);
        EXPECT_EQ(back.h, src.h);
    }
}

// 9アンカーすべてで往復して元に戻るか（軸ごとに計算式が違うため全方向を確認）
TEST(PlacementRoundTrip, TopLeft) {
    ExpectRoundTrip(Anchor::TopLeft, 40, 60, 200, 150);
}
TEST(PlacementRoundTrip, TopCenter) {
    ExpectRoundTrip(Anchor::TopCenter, 0, 20, 200, 150);
}
TEST(PlacementRoundTrip, MiddleLeft) {
    ExpectRoundTrip(Anchor::MiddleLeft, 30, 0, 200, 150);
}
TEST(PlacementRoundTrip, Center) {
    ExpectRoundTrip(Anchor::Center, 0, 0, 200, 150);
}
TEST(PlacementRoundTrip, CenterWithOffset) {
    ExpectRoundTrip(Anchor::Center, 50, -30, 200, 150);
}
TEST(PlacementRoundTrip, MiddleRight) {
    ExpectRoundTrip(Anchor::MiddleRight, 30, 0, 200, 150);
}
TEST(PlacementRoundTrip, BottomCenter) {
    ExpectRoundTrip(Anchor::BottomCenter, 0, 20, 200, 150);
}
TEST(PlacementRoundTrip, TopRight) {
    ExpectRoundTrip(Anchor::TopRight, 80, 80, 280, 180);
}
TEST(PlacementRoundTrip, BottomLeft) {
    ExpectRoundTrip(Anchor::BottomLeft, 10, 10, 100, 100);
}
TEST(PlacementRoundTrip, BottomRight) {
    ExpectRoundTrip(Anchor::BottomRight, 80, 80, 280, 180);
}

// 具体値の確認: 中央アンカー(0,0)は基準の中心に来る（1920-280)/2 = 820
TEST(PlacementResolve, CenterIsCentered) {
    RECT r = resolveToAbsolute(Placement{ Anchor::Center, 0, 0, 280, 180 }, kRef);
    EXPECT_EQ(r.left, 820);
    EXPECT_EQ(r.top, (1080 - 180) / 2);
}

// 中央アンカーのオフセットは「中心からのずれ」として効く
TEST(PlacementResolve, CenterOffsetShiftsFromCenter) {
    RECT r = resolveToAbsolute(Placement{ Anchor::Center, 50, -30, 280, 180 }, kRef);
    EXPECT_EQ(r.left, 820 + 50);
    EXPECT_EQ(r.top, (1080 - 180) / 2 - 30);
}

// 辺の中央：横は中央揃え、縦は上辺からの距離
TEST(PlacementResolve, TopCenterUsesEdgeAndCenter) {
    RECT r = resolveToAbsolute(Placement{ Anchor::TopCenter, 0, 20, 280, 180 }, kRef);
    EXPECT_EQ(r.left, 820);
    EXPECT_EQ(r.top, 20);
}

// 具体値の確認: 右下アンカー(offX=80)を1920幅で解決 → 右端は1840
TEST(PlacementResolve, BottomRightRightEdge) {
    RECT r = resolveToAbsolute(Placement{ Anchor::BottomRight, 80, 80, 280, 180 }, kRef);
    EXPECT_EQ(r.right, 1840);
}

// ============================================================
// SurfaceManager 境界テスト
//   異常な入力（無効ID・空状態・範囲外座標・不正な操作順）でも
//   台帳が落ちず・状態を壊さないことを確認する。
// ============================================================
namespace {
    // 基準モニタ矩形をセットした台帳を用意（未設定だと当たり判定が全て外れるため）
    SurfaceManager MakeManager() {
        SurfaceManager m;
        m.SetMonitorRect(RECT{ 0, 0, 1920, 1080 });
        return m;
    }
}

// 存在しないIDでDestroy → 何も消えない
TEST(SurfaceBoundary, DestroyNonexistentId_DoesNothing) {
    SurfaceManager m = MakeManager();
    m.Create(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, 1, 1, 1, 1);
    EXPECT_EQ(m.Count(), 1);
    m.Destroy(99999);
    EXPECT_EQ(m.Count(), 1);
}

// 空の台帳でDestroy → 落ちない
TEST(SurfaceBoundary, DestroyOnEmpty_DoesNotCrash) {
    SurfaceManager m = MakeManager();
    EXPECT_EQ(m.Count(), 0);
    m.Destroy(1);
    EXPECT_EQ(m.Count(), 0);
}

// 正常なIDでDestroy → 消える（正常系の担保）
TEST(SurfaceBoundary, DestroyValidId_Removes) {
    SurfaceManager m = MakeManager();
    int id = m.Create(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, 1, 1, 1, 1);
    EXPECT_EQ(m.Count(), 1);
    m.Destroy(id);
    EXPECT_EQ(m.Count(), 0);
}

// 空の台帳でHitTest → 該当なし
TEST(SurfaceBoundary, HitTestOnEmpty_ReturnsFalse) {
    SurfaceManager m = MakeManager();
    EXPECT_FALSE(m.HitTest(100, 100));
}

// サーフェスの外をHitTest → 該当なし（透明部分は素通し）
TEST(SurfaceBoundary, HitTestOutsideSurface_ReturnsFalse) {
    SurfaceManager m = MakeManager();
    m.Create(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, 1, 1, 1, 1);
    EXPECT_FALSE(m.HitTest(500, 500));
}

// 極端な座標でHitTest → 落ちず該当なし
TEST(SurfaceBoundary, HitTestExtremeCoords_DoesNotCrash) {
    SurfaceManager m = MakeManager();
    m.Create(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, 1, 1, 1, 1);
    EXPECT_FALSE(m.HitTest(-999999, -999999));
    EXPECT_FALSE(m.HitTest(999999, 999999));
}

// Begin前にUpdateDrag → 何も起きない
TEST(SurfaceBoundary, UpdateDragWithoutBegin_DoesNothing) {
    SurfaceManager m = MakeManager();
    m.Create(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, 1, 1, 1, 1);
    EXPECT_FALSE(m.IsDragging());
    m.UpdateDrag(50, 50);
    EXPECT_FALSE(m.IsDragging());
}

// 空の台帳でBeginDrag → 掴めず false
TEST(SurfaceBoundary, BeginDragOnEmpty_ReturnsFalse) {
    SurfaceManager m = MakeManager();
    EXPECT_FALSE(m.BeginDrag(100, 100));
    EXPECT_FALSE(m.IsDragging());
}

// Begin前にEndDrag → 落ちない
TEST(SurfaceBoundary, EndDragWithoutBegin_DoesNotCrash) {
    SurfaceManager m = MakeManager();
    m.EndDrag();
    EXPECT_FALSE(m.IsDragging());
}

// サーフェス内配置：resolveToAbsolute を reference=サーフェス矩形 で使うと
// サーフェス内ローカルAnchor解決になる（モニタ配置と同じ関数の再利用）。
TEST(SubSurfacePlacement, LocalAnchorResolvesWithinSurface) {
    RECT surf = { 100, 100, 400, 300 };   // 画面上の300x200サーフェス

    // 左上から(10,10)に50x50
    RECT r1 = resolveToAbsolute(Placement{ Anchor::TopLeft, 10, 10, 50, 50 }, surf);
    EXPECT_EQ(r1.left, 110); EXPECT_EQ(r1.top, 110);
    EXPECT_EQ(r1.right, 160); EXPECT_EQ(r1.bottom, 160);

    // 右下から(20,20)に40x40
    RECT r2 = resolveToAbsolute(Placement{ Anchor::BottomRight, 20, 20, 40, 40 }, surf);
    EXPECT_EQ(r2.left, 340); EXPECT_EQ(r2.top, 240);
}

// サーフェスサイズが変わっても、右下Anchorは右下に追従する
TEST(SubSurfacePlacement, BottomRightFollowsResize) {
    RECT surfSmall = { 100, 100, 400, 300 };
    RECT surfBig   = { 100, 100, 500, 400 };
    Placement p{ Anchor::BottomRight, 20, 20, 40, 40 };

    RECT rs = resolveToAbsolute(p, surfSmall);
    RECT rb = resolveToAbsolute(p, surfBig);
    EXPECT_EQ(rs.left, 340); EXPECT_EQ(rs.top, 240);   // 小さい時
    EXPECT_EQ(rb.left, 440); EXPECT_EQ(rb.top, 340);   // 大きくなっても右下に貼り付く
}

// --- GetPlacement（位置の読み戻し）------------------------------------
// 位置の真実は台帳が持つ。DLLはこれで現在値を取ってから動かす（二重管理の解消）。

TEST(SurfaceBoundary, GetPlacement_ReturnsCurrentValue) {
    SurfaceManager m = MakeManager();
    int id = m.Create(Placement{ Anchor::TopLeft, 10, 20, 100, 50 }, 1, 1, 1, 1);
    Placement got{};
    EXPECT_TRUE(m.GetPlacement(id, got));
    EXPECT_EQ(got.offX, 10);
    EXPECT_EQ(got.offY, 20);
    EXPECT_EQ(got.w, 100);
    EXPECT_EQ(got.h, 50);
}

// SetPlacement で動かした後は、必ず新しい値が返ること
// （基盤のドラッグで動かされた状況に相当する）
TEST(SurfaceBoundary, GetPlacement_ReflectsAfterSet) {
    SurfaceManager m = MakeManager();
    int id = m.Create(Placement{ Anchor::TopLeft, 0, 0, 32, 32 }, 1, 1, 1, 1);
    m.SetPlacement(id, Placement{ Anchor::TopLeft, 300, 400, 32, 32 });
    Placement got{};
    ASSERT_TRUE(m.GetPlacement(id, got));
    EXPECT_EQ(got.offX, 300);
    EXPECT_EQ(got.offY, 400);
}

TEST(SurfaceBoundary, GetPlacement_InvalidId_ReturnsFalse) {
    SurfaceManager m = MakeManager();
    m.Create(Placement{ Anchor::TopLeft, 5, 5, 10, 10 }, 1, 1, 1, 1);
    Placement got{ Anchor::TopLeft, -1, -1, -1, -1 };
    EXPECT_FALSE(m.GetPlacement(99999, got));
    EXPECT_EQ(got.offX, -1);   // 失敗時は out を触らない
}

TEST(SurfaceBoundary, GetPlacement_OnEmpty_ReturnsFalse) {
    SurfaceManager m = MakeManager();
    Placement got{};
    EXPECT_FALSE(m.GetPlacement(1, got));
}

// --- ホスト版のクリック判定（onHitTestHost）-----------------------------
// DLLの OnHitTest と同じ二段判定の経路を、ホスト描画サーフェスでも通せること。
// ランチャーのボタン判定をプラグインと同じ仕組みで書くための土台。

// 判定を渡さなければ、矩形全体が不透明（従来どおり）
TEST(SurfaceBoundary, HostHitTest_DefaultIsOpaque) {
    SurfaceManager m = MakeManager();
    m.CreateHostDraw(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, nullptr);
    EXPECT_TRUE(m.HitTest(50, 50));
}

// 判定を渡すと、透明を返した場所ではこのサーフェスが拾わない
TEST(SurfaceBoundary, HostHitTest_TransparentFallsThrough) {
    SurfaceManager m = MakeManager();
    // 左半分だけ不透明にする
    m.CreateHostDraw(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, nullptr,
        [](const HitTestContext* hc) { return hc->lx < 50 ? 1 : 0; });
    EXPECT_TRUE(m.HitTest(10, 50));    // 不透明側は拾う
    EXPECT_FALSE(m.HitTest(80, 50));   // 透明側は拾わない（下に何も無いのでfalse）
}

// 透明部分は下のサーフェスへ素通しする
TEST(SurfaceBoundary, HostHitTest_PassesToLowerSurface) {
    SurfaceManager m = MakeManager();
    m.Create(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, 1, 1, 1, 1);   // 下：全面不透明
    m.CreateHostDraw(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, nullptr,
        [](const HitTestContext* hc) { return hc->lx < 50 ? 1 : 0; });    // 上：左半分だけ
    EXPECT_TRUE(m.HitTest(80, 50));    // 上は透明でも、下が拾うので true
}

// 判定にはサーフェス内のローカル座標が渡る（絶対座標ではない）
TEST(SurfaceBoundary, HostHitTest_ReceivesLocalCoords) {
    SurfaceManager m = MakeManager();
    int gotLx = -1, gotLy = -1;
    m.CreateHostDraw(Placement{ Anchor::TopLeft, 200, 100, 100, 100 }, nullptr,
        [&](const HitTestContext* hc) { gotLx = hc->lx; gotLy = hc->ly; return 1; });
    m.HitTest(250, 130);
    EXPECT_EQ(gotLx, 50);   // 250 - 200
    EXPECT_EQ(gotLy, 30);   // 130 - 100
}

// --- 最前面の判定（重なり順を尊重するため）-----------------------------
// UI が「今カーソルの下にいるのは自分か」を確かめるのに使う。
// これを見ずに座標だけで操作を判定すると、手前に別のサーフェスがあっても
// 下のボタンが押せてしまう。

TEST(SurfaceBoundary, TopmostIdAt_ReturnsFrontSurface) {
    SurfaceManager m = MakeManager();
    const int back = m.Create(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, 1, 1, 1, 1);
    const int front = m.Create(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, 1, 1, 1, 1);
    EXPECT_EQ(m.TopmostIdAt(50, 50), front);   // 後から作った方が手前
    EXPECT_NE(m.TopmostIdAt(50, 50), back);
}

// 重なっていない場所では、それぞれのサーフェスが返る
TEST(SurfaceBoundary, TopmostIdAt_PicksByPosition) {
    SurfaceManager m = MakeManager();
    const int a = m.Create(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, 1, 1, 1, 1);
    const int b = m.Create(Placement{ Anchor::TopLeft, 200, 0, 100, 100 }, 1, 1, 1, 1);
    EXPECT_EQ(m.TopmostIdAt(50, 50), a);
    EXPECT_EQ(m.TopmostIdAt(250, 50), b);
}

TEST(SurfaceBoundary, TopmostIdAt_NothingThereReturnsZero) {
    SurfaceManager m = MakeManager();
    m.Create(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, 1, 1, 1, 1);
    EXPECT_EQ(m.TopmostIdAt(500, 500), 0);
}

// 透明を返す部分は拾わないので、下のサーフェスが最前面になる
TEST(SurfaceBoundary, TopmostIdAt_SkipsTransparentPart) {
    SurfaceManager m = MakeManager();
    const int back = m.Create(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, 1, 1, 1, 1);
    m.CreateHostDraw(Placement{ Anchor::TopLeft, 0, 0, 100, 100 }, nullptr,
        [](const HitTestContext* hc) { return hc->lx < 50 ? 1 : 0; });
    EXPECT_NE(m.TopmostIdAt(10, 50), back);    // 不透明側は手前が拾う
    EXPECT_EQ(m.TopmostIdAt(80, 50), back);    // 透明側は下へ抜ける
}

// ============================================================
// サーフェスIDの共有と、台帳の間の移動（デスクトップ層）
//   ステッカーをオーバーレイ⇔デスクトップ層で移しても、IDと中身が変わらないこと。
//   DLLは自分のサーフェスをIDで覚えているので、移った後もそのIDで触れる必要がある。
// ============================================================
namespace {
    const Placement kBox{ Anchor::TopLeft, 0, 0, 100, 100 };
}

// 発行元を共有した台帳どうしでは、IDが重ならない
TEST(SurfaceLedgers, SharedIdSource_IdsNeverCollide) {
    SurfaceIdSource ids;
    SurfaceManager a = MakeManager();
    SurfaceManager b = MakeManager();
    a.SetIdSource(&ids);
    b.SetIdSource(&ids);
    const int a1 = a.Create(kBox, 1, 1, 1, 1);
    const int b1 = b.Create(kBox, 1, 1, 1, 1);
    const int a2 = a.Create(kBox, 1, 1, 1, 1);
    EXPECT_NE(a1, b1);
    EXPECT_NE(a1, a2);
    EXPECT_NE(b1, a2);
    EXPECT_TRUE(a.Contains(a1));
    EXPECT_FALSE(b.Contains(a1));
}

// 発行元を差さない台帳は、今までどおり1から数える
TEST(SurfaceLedgers, WithoutSource_CountsFromOne) {
    SurfaceManager m = MakeManager();
    EXPECT_EQ(m.Create(kBox, 1, 1, 1, 1), 1);
    EXPECT_EQ(m.Create(kBox, 1, 1, 1, 1), 2);
}

// 台帳の層が、作ったサーフェスに書かれる
TEST(SurfaceLedgers, CreateUsesLedgerLayer) {
    SurfaceManager m = MakeManager();
    m.SetLayer(Layer::Desktop);
    m.Create(kBox, 1, 1, 1, 1);
    EXPECT_EQ(m.Surfaces().back().layer, Layer::Desktop);
}

// 移してもIDと位置はそのまま。元の台帳からは消える
TEST(SurfaceLedgers, MoveKeepsIdAndPlacement) {
    SurfaceIdSource ids;
    SurfaceManager a = MakeManager();
    SurfaceManager b = MakeManager();
    a.SetIdSource(&ids);
    b.SetIdSource(&ids);
    b.SetLayer(Layer::Desktop);
    const int id = a.Create(Placement{ Anchor::TopLeft, 30, 40, 100, 50 }, 1, 1, 1, 1);

    Surface s;
    ASSERT_TRUE(a.Detach(id, s));
    EXPECT_FALSE(a.Contains(id));
    ASSERT_TRUE(b.Attach(s));
    EXPECT_TRUE(b.Contains(id));

    Placement got{};
    ASSERT_TRUE(b.GetPlacement(id, got));
    EXPECT_EQ(got.offX, 30);
    EXPECT_EQ(got.offY, 40);
    EXPECT_EQ(got.w, 100);
    EXPECT_EQ(got.h, 50);
    EXPECT_EQ(b.Surfaces().back().layer, Layer::Desktop);   // 移った先の層になる
}

// 移した物は、移った先で一番手前に来る（既にある物に隠れない）
TEST(SurfaceLedgers, AttachPutsOnTop) {
    SurfaceIdSource ids;
    SurfaceManager a = MakeManager();
    SurfaceManager b = MakeManager();
    a.SetIdSource(&ids);
    b.SetIdSource(&ids);
    b.Create(kBox, 1, 1, 1, 1);                 // 移す先に、同じ場所の物が既にある
    const int moved = a.Create(kBox, 1, 1, 1, 1);

    Surface s;
    ASSERT_TRUE(a.Detach(moved, s));
    ASSERT_TRUE(b.Attach(s));
    EXPECT_EQ(b.TopmostIdAt(50, 50), moved);
}

// 無いIDは取り出せず、out も触らない
TEST(SurfaceLedgers, DetachUnknownId_ReturnsFalse) {
    SurfaceManager m = MakeManager();
    m.Create(kBox, 1, 1, 1, 1);
    Surface s;
    s.id = -5;
    EXPECT_FALSE(m.Detach(99999, s));
    EXPECT_EQ(s.id, -5);
    EXPECT_EQ(m.Count(), 1);
}

// 同じIDは二重に受け入れない（IDの重複で、別の物を触ってしまわないように）
TEST(SurfaceLedgers, AttachDuplicateId_Rejected) {
    SurfaceManager m = MakeManager();
    m.Create(kBox, 1, 1, 1, 1);
    const Surface copy = m.Surfaces().front();
    EXPECT_FALSE(m.Attach(copy));
    EXPECT_EQ(m.Count(), 1);
}

// IDが無効な物は受け入れない
TEST(SurfaceLedgers, AttachInvalidId_Rejected) {
    SurfaceManager m = MakeManager();
    Surface s;   // id = 0
    EXPECT_FALSE(m.Attach(s));
    EXPECT_EQ(m.Count(), 0);
}

// 掴んでいる物を取り出したら、ドラッグは終わる（消えた物を動かし続けない）
TEST(SurfaceLedgers, DetachDraggedSurface_EndsDrag) {
    SurfaceManager m = MakeManager();
    const int id = m.Create(kBox, 1, 1, 1, 1);
    ASSERT_TRUE(m.BeginDrag(50, 50));
    Surface s;
    ASSERT_TRUE(m.Detach(id, s));
    EXPECT_FALSE(m.IsDragging());
}

// 掴んでいる物より奥の物を取り出しても、掴んでいる物は変わらない
TEST(SurfaceLedgers, DetachBelowDragged_KeepsSameSurface) {
    SurfaceManager m = MakeManager();
    const int back = m.Create(kBox, 1, 1, 1, 1);
    const int front = m.Create(Placement{ Anchor::TopLeft, 200, 0, 100, 100 }, 1, 1, 1, 1);
    ASSERT_TRUE(m.BeginDrag(250, 50));
    ASSERT_EQ(m.DraggingId(), front);
    Surface s;
    ASSERT_TRUE(m.Detach(back, s));
    EXPECT_TRUE(m.IsDragging());
    EXPECT_EQ(m.DraggingId(), front);
}

// --- 層の切替（Transfer）と、描き直しの目印（Revision）---------------------

// Transfer：IDそのままで移り、元の台帳からは消える
TEST(SurfaceLedgers, Transfer_MovesSurface) {
    SurfaceIdSource ids;
    SurfaceManager a = MakeManager();
    SurfaceManager b = MakeManager();
    a.SetIdSource(&ids);
    b.SetIdSource(&ids);
    const int id = a.Create(kBox, 1, 1, 1, 1);
    EXPECT_TRUE(SurfaceManager::Transfer(a, b, id));
    EXPECT_FALSE(a.Contains(id));
    EXPECT_TRUE(b.Contains(id));
}

// Transfer：無いIDは何もしない。同じ台帳への移動も何もしない
TEST(SurfaceLedgers, Transfer_InvalidDoesNothing) {
    SurfaceManager a = MakeManager();
    SurfaceManager b = MakeManager();
    const int id = a.Create(kBox, 1, 1, 1, 1);
    EXPECT_FALSE(SurfaceManager::Transfer(a, b, 99999));
    EXPECT_FALSE(SurfaceManager::Transfer(a, a, id));
    EXPECT_EQ(a.Count(), 1);
    EXPECT_EQ(b.Count(), 0);
}

// 持ち主のサーフェスがあるか（描き直しを、そのDLLがいる層にだけ回す）
TEST(SurfaceLedgers, HasOwner) {
    SurfaceManager m = MakeManager();
    int ownerA = 0, ownerB = 0;   // 持ち主の識別はアドレスだけを使う
    m.CreateOwned(kBox, nullptr, 1, &ownerA, MEMESTICKER_FIRST_DLL_ID);
    EXPECT_TRUE(m.HasOwner(&ownerA));
    EXPECT_FALSE(m.HasOwner(&ownerB));
}

// 中身が変わると Revision が進む（作る・動かす・消す・移す）
TEST(SurfaceRevision, AdvancesOnChange) {
    SurfaceIdSource ids;
    SurfaceManager a = MakeManager();
    SurfaceManager b = MakeManager();
    a.SetIdSource(&ids);
    b.SetIdSource(&ids);

    unsigned r = a.Revision();
    const int id = a.Create(kBox, 1, 1, 1, 1);
    EXPECT_NE(a.Revision(), r);

    r = a.Revision();
    a.SetPlacement(id, Placement{ Anchor::TopLeft, 10, 0, 100, 100 });
    EXPECT_NE(a.Revision(), r);

    r = a.Revision();
    const unsigned rb = b.Revision();
    ASSERT_TRUE(SurfaceManager::Transfer(a, b, id));
    EXPECT_NE(a.Revision(), r);    // 抜けた側も描き直す（古い絵を消す）
    EXPECT_NE(b.Revision(), rb);   // 入った側も描き直す

    r = b.Revision();
    b.Destroy(id);
    EXPECT_NE(b.Revision(), r);
}

// 同じ位置を渡し直しても Revision は進まない（毎フレーム渡すDLLで描きっぱなしにしない）
TEST(SurfaceRevision, SamePlacementDoesNotAdvance) {
    SurfaceManager m = MakeManager();
    const int id = m.Create(kBox, 1, 1, 1, 1);
    const unsigned r = m.Revision();
    m.SetPlacement(id, kBox);
    EXPECT_EQ(m.Revision(), r);
}

// 無いIDを消しても Revision は進まない
TEST(SurfaceRevision, DestroyUnknownDoesNotAdvance) {
    SurfaceManager m = MakeManager();
    m.Create(kBox, 1, 1, 1, 1);
    const unsigned r = m.Revision();
    m.Destroy(99999);
    EXPECT_EQ(m.Revision(), r);
}

// ============================================================
// デスクトップが見えているか（DesktopZ::VisibleAt）
//   デスクトップ層のステッカーは、他のアプリに隠れている所ではクリックを拾わない。
//   手前から並んだZ順を見て、点を含むウィンドウとデスクトップのどちらに先に当たるかで決める。
// ============================================================
namespace {
    DesktopZ::Entry Win(int l, int t, int r, int b) { return DesktopZ::Entry{ DesktopZ::Kind::Window, RECT{ l, t, r, b } }; }
    DesktopZ::Entry Desk() { return DesktopZ::Entry{ DesktopZ::Kind::Desktop, RECT{} }; }
}

// 何も重なっていなければ見えている
TEST(DesktopZ, NothingAbove_Visible) {
    EXPECT_TRUE(DesktopZ::VisibleAt({ Desk() }, POINT{ 100, 100 }));
}

// 点を含むウィンドウが手前にあれば隠れている
TEST(DesktopZ, WindowCoversPoint_Hidden) {
    EXPECT_FALSE(DesktopZ::VisibleAt({ Win(0, 0, 500, 500), Desk() }, POINT{ 100, 100 }));
}

// 手前にウィンドウがあっても、点を含まなければ見えている（ウィンドウの外のデスクトップ）
TEST(DesktopZ, WindowElsewhere_Visible) {
    EXPECT_TRUE(DesktopZ::VisibleAt({ Win(600, 0, 900, 500), Desk() }, POINT{ 100, 100 }));
}

// デスクトップより奥のウィンドウは関係ない（Win+D でデスクトップが持ち上がった時）
TEST(DesktopZ, WindowBehindDesktop_Visible) {
    EXPECT_TRUE(DesktopZ::VisibleAt({ Desk(), Win(0, 0, 500, 500) }, POINT{ 100, 100 }));
}

// 右端・下端はウィンドウに含まれない（RECT の約束どおり）
TEST(DesktopZ, RightEdgeIsOutside) {
    EXPECT_TRUE(DesktopZ::VisibleAt({ Win(0, 0, 100, 100), Desk() }, POINT{ 100, 50 }));
    EXPECT_FALSE(DesktopZ::VisibleAt({ Win(0, 0, 100, 100), Desk() }, POINT{ 99, 50 }));
}

// デスクトップが見つからない時（エクスプローラーが居ない等）は、見えているとみなす
TEST(DesktopZ, NoDesktop_TreatedAsVisible) {
    EXPECT_TRUE(DesktopZ::VisibleAt({}, POINT{ 100, 100 }));
}

// ============================================================
// 矩形の引き算（RectMath::Subtract）
//   Win+D の間、オーバーレイはデスクトップより手前のウィンドウを避けて描く。
//   描く範囲＝画面から手前のウィンドウを引いた残り。残りが重なっていると
//   同じ所を2回描いて半透明が濃くなり、足りないと描けない所が出る。
// ============================================================
namespace {
    const RECT kScreen{ 0, 0, 1920, 1080 };

    long long TotalArea(const std::vector<RECT>& v) {
        long long a = 0;
        for (const RECT& r : v) a += RectMath::Area(r);
        return a;
    }
    // 残りの矩形どうしが重なっていないか
    bool Disjoint(const std::vector<RECT>& v) {
        for (size_t i = 0; i < v.size(); ++i)
            for (size_t j = i + 1; j < v.size(); ++j) {
                RECT x;
                if (IntersectRect(&x, &v[i], &v[j])) return false;
            }
        return true;
    }
}

// 何も引かなければ、画面そのまま
TEST(RectMath, NoHoles_ReturnsBase) {
    const auto p = RectMath::Subtract(kScreen, {});
    ASSERT_EQ(p.size(), 1u);
    EXPECT_TRUE(EqualRect(&p[0], &kScreen));
}

// 画面全体を覆うウィンドウを引けば、何も残らない（全体が隠れている）
TEST(RectMath, FullCover_Empty) {
    EXPECT_TRUE(RectMath::Subtract(kScreen, { RECT{ -10, -10, 2000, 1200 } }).empty());
}

// 真ん中に穴：周りの4つが残り、面積は画面−穴
TEST(RectMath, HoleInMiddle_FourPieces) {
    const RECT hole{ 500, 300, 900, 700 };
    const auto p = RectMath::Subtract(kScreen, { hole });
    EXPECT_EQ(p.size(), 4u);
    EXPECT_EQ(TotalArea(p), RectMath::Area(kScreen) - RectMath::Area(hole));
    EXPECT_TRUE(Disjoint(p));
    EXPECT_FALSE(RectMath::Contains(p, POINT{ 600, 400 }));   // 穴の中は描かない
    EXPECT_TRUE(RectMath::Contains(p, POINT{ 100, 100 }));    // 外は描く
}

// 画面の外のウィンドウは関係ない（別のモニターのタスクバー等）
TEST(RectMath, HoleOutside_NoChange) {
    const auto p = RectMath::Subtract(kScreen, { RECT{ 1920, 0, 3840, 40 } });
    ASSERT_EQ(p.size(), 1u);
    EXPECT_TRUE(EqualRect(&p[0], &kScreen));
}

// 下の帯（タスクバー）と、重なり合う2枚のウィンドウ：面積は重なりを1回だけ引いた値
TEST(RectMath, OverlappingHoles_AreaIsUnion) {
    const RECT taskbar{ 0, 1040, 1920, 1080 };
    const RECT a{ 100, 100, 600, 500 };
    const RECT b{ 400, 300, 900, 800 };     // a と 200x200 重なる
    const auto p = RectMath::Subtract(kScreen, { taskbar, a, b });
    const long long unionArea = RectMath::Area(taskbar) + RectMath::Area(a) + RectMath::Area(b) - 200 * 200;
    EXPECT_EQ(TotalArea(p), RectMath::Area(kScreen) - unionArea);
    EXPECT_TRUE(Disjoint(p));
    EXPECT_FALSE(RectMath::Contains(p, POINT{ 10, 1060 }));   // タスクバーの上には描かない
}

// 空の矩形は穴として扱わない
TEST(RectMath, EmptyHoleIgnored) {
    const auto p = RectMath::Subtract(kScreen, { RECT{ 100, 100, 100, 500 } });
    ASSERT_EQ(p.size(), 1u);
}
