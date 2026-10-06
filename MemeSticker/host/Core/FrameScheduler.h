//============================================================
// FrameScheduler — いつループを回し、誰を更新し、いつ描くかの判断
//
//   基盤の原則（設計メモ：ダーティ制御）
//     A. 見えないものは止める       … 全員参加。退避中は止まるか動き続けるかだけ選ぶ
//     B. いらない時は回さない       … 任意参加（updatePolicy が onEvent / manual）
//     C. 変わらない時は描かない     … 任意参加（updatePolicy が manual）
//
//   ここは判断だけを持つ純粋な計算。時刻は呼ぶ側が渡す（テストで注入できる）。
//   時刻はすべて 64bit の整数ms。経過は差分で扱い、浮動小数点で累積しない。
//============================================================
#pragma once
#include <string>
#include <cstdint>

// プラグインがダーティにどこまで参加するか（plugin.json の updatePolicy）
enum class UpdatePolicy {
	Always,    // 段階0（既定）：表示中は毎フレーム更新・毎フレーム描画
	OnEvent,   // 段階1：起こされた時だけ更新、更新したら描画
	Manual,    // 段階2：起こされた時だけ更新、描画は RequestRedraw の時だけ
};

// plugin.json の文字列 → 段階。知らない値・空は既定（段階0）に倒す。
// 書き間違いで「描かれない」側に倒れると表示が壊れるので、安全な方に倒す。
inline UpdatePolicy ParseUpdatePolicy(const std::string& s)
{
	if (s == "onEvent") return UpdatePolicy::OnEvent;
	if (s == "manual")  return UpdatePolicy::Manual;
	return UpdatePolicy::Always;
}

inline const char* UpdatePolicyName(UpdatePolicy p)
{
	switch (p) {
	case UpdatePolicy::OnEvent: return "onEvent";
	case UpdatePolicy::Manual:  return "manual";
	default:                    return "always";
	}
}

//------------------------------------------------------------
// 起こしてほしい時刻（1件）。申請は1回で消費される。
// 複数回申請されたら一番早いものが有効。
//------------------------------------------------------------
struct WakeTimer
{
	static const long long kNone = -1;
	long long at = kNone;

	void RequestAfter(long long nowMs, int ms) {
		const long long t = nowMs + (ms > 0 ? ms : 0);
		if (at == kNone || t < at) at = t;
	}
	bool IsSet() const { return at != kNone; }
	bool Due(long long nowMs) const { return at != kNone && nowMs >= at; }
	void Clear() { at = kNone; }
};

//------------------------------------------------------------
// プラグイン1つの、このフレームでの扱い
//------------------------------------------------------------
struct PluginFrameState
{
	UpdatePolicy policy = UpdatePolicy::Always;
	bool visible = true;           // 表示中か（オーバーレイ・プラグイン単位の両方が見えている）
	bool keepUpdating = false;     // 退避中も更新を続けるか（A の選択）
	bool continuous = false;       // SetContinuous(1) 中か（段階1以上で一時的に毎フレーム）
	bool woken = false;            // 入力などで起こされたか
	bool timerDue = false;         // 申請した時刻が来たか
	bool redrawRequested = false;  // RequestRedraw が呼ばれたか
	bool asleep = false;           // 基盤がスリープ中か（放置・ロック・画面の消灯）
	bool fixedRate = false;        // 実行FPSが固定型か（plugin.json の updateRate）
	bool interpolate = false;      // 固定型で、描画の補間に参加しているか（plugin.json の interpolate）
};

struct PluginFrameDecision
{
	bool update = false;     // OnUpdate を呼ぶか
	bool redraw = false;     // 画面を描き直すか
	bool continuous = false; // 動き続けている状態での更新か（固定型はこの時だけ刻みで進める）
};

// 動き続けている状態か（表示中で毎フレーム回る、または退避中も動き続ける）。
// 固定型の刻みが効くのはこの状態の時だけ。段階1で入力に起こされた時は含まない。
inline bool RunsContinuously(const PluginFrameState& s, bool forceContinuous)
{
	if (s.asleep) return false;
	if (s.visible) return forceContinuous || s.continuous || s.policy == UpdatePolicy::Always;
	return s.keepUpdating;
}

// forceContinuous：検証用の常時描画モード。全員を段階0として扱う。
inline PluginFrameDecision DecidePluginFrame(const PluginFrameState& s, bool forceContinuous)
{
	PluginFrameDecision d;

	// スリープ中：誰も描かない。動き続けるもの（keepUpdating）だけ、頼んだ時刻に起こす。
	// 頼んでいなければ起きた時に眠っていた分をまとめて受け取る（オフライン報酬と同じ）
	if (s.asleep) {
		d.update = s.keepUpdating && s.timerDue;
		return d;
	}

	// A. 見えない間は描かない。更新は keepUpdating の時だけ
	if (!s.visible) {
		d.update = s.keepUpdating;
		d.continuous = s.keepUpdating;
		return d;
	}

	const bool everyFrame = forceContinuous || s.continuous || s.policy == UpdatePolicy::Always;
	if (everyFrame) {
		d.update = true;
		d.continuous = true;
		// 固定型は「刻みが来て更新した時だけ」描く（呼ぶ側が刻みの数で決める）。
		// 補間に参加していれば、刻みに関係なく描画の枠ごとに描く
		d.redraw = !s.fixedRate || s.interpolate;
		return d;
	}

	// B. 起こされた時だけ回す
	d.update = s.woken || s.timerDue;

	// C. 段階1は回したら描く。段階2は頼まれた時だけ描く
	if (s.policy == UpdatePolicy::OnEvent) d.redraw = d.update || s.redrawRequested;
	else                                   d.redraw = s.redrawRequested;
	return d;
}

// このプラグインのためにループを毎フレーム回す必要があるか（表示中で、段階0か一時的に常時）
inline bool NeedsEveryFrame(const PluginFrameState& s, bool forceContinuous)
{
	if (s.asleep) return false;
	// 固定型は刻みの時刻に起きればよい（補間に参加していれば描画の枠ごとに描く）
	if (s.fixedRate && !s.interpolate && !forceContinuous) return false;
	return s.visible && (forceContinuous || s.continuous || s.policy == UpdatePolicy::Always);
}

// 描画せずに更新だけを一定間隔で回す必要があるか（退避中も動き続けるもの）
inline bool NeedsPacedUpdate(const PluginFrameState& s)
{
	if (s.asleep) return false;   // スリープ中は頼まれた時刻にだけ起こす
	if (s.fixedRate) return false; // 固定型は刻みの時刻に起きる
	return !s.visible && s.keepUpdating;
}

//------------------------------------------------------------
// 放置でのスリープ（3段階目）
//   idleSeconds … 設定（0 = 無効）
//   lastInputMs … 最後に入力があった時刻
//------------------------------------------------------------
// 放置の時間に達したか
inline bool IdleExpired(long long nowMs, long long lastInputMs, int idleSeconds)
{
	if (idleSeconds <= 0) return false;
	return nowMs - lastInputMs >= (long long)idleSeconds * 1000;
}

// 次に放置を確かめる時刻（無効なら WakeTimer::kNone）。この時刻にだけ起きればよい
inline long long IdleCheckAt(long long lastInputMs, int idleSeconds)
{
	if (idleSeconds <= 0) return WakeTimer::kNone;
	return lastInputMs + (long long)idleSeconds * 1000;
}

//------------------------------------------------------------
// ループの待ち時間を決める。
//   runNow     … すぐ回す理由がある（毎フレーム要る・入力で起こされた・描き直しが溜まっている）
//   paced      … 描かずに更新だけを一定間隔で回すものがある
//   nextWakeAt … 一番早い申請時刻（無ければ WakeTimer::kNone）
// 戻り値：待つms。-1 = 何か起きるまで眠る（INFINITE）。
//------------------------------------------------------------
inline long long ComputeWaitMs(long long nowMs, bool runNow, bool paced, long long nextWakeAt,
                               int pacedIntervalMs = 16)
{
	if (runNow) return 0;
	long long wait = -1;
	if (paced) wait = pacedIntervalMs;
	if (nextWakeAt != WakeTimer::kNone) {
		long long t = nextWakeAt - nowMs;
		if (t < 0) t = 0;
		if (wait < 0 || t < wait) wait = t;
	}
	return wait;
}

//------------------------------------------------------------
// 固定型の時計（plugin.json の updateRate）
//   実時間を貯めて、1/N 秒たまるごとに1回進める。端数は次へ持ち越すので、
//   長い時間で見てもずれない。止まっていた後の大きな経過は切り捨てる。
//------------------------------------------------------------
struct FixedClock
{
	double stepMs = 1000.0 / 60.0;   // 1回の間隔
	double accMs = 0.0;              // 次の1回までに貯まった時間（常に stepMs 未満）
	static constexpr double kMaxCatchUpMs = 100.0;   // 1フレームで取り戻す上限

	void SetRate(int perSecond) { stepMs = 1000.0 / (perSecond > 0 ? perSecond : 60); accMs = 0.0; }

	// 実時間 deltaMs を足し、今回進める回数を返す（0回のこともある）
	int Advance(double deltaMs) {
		if (deltaMs < 0.0) deltaMs = 0.0;
		if (deltaMs > kMaxCatchUpMs) deltaMs = kMaxCatchUpMs;
		accMs += deltaMs;
		int n = 0;
		while (accMs >= stepMs) { accMs -= stepMs; ++n; }
		return n;
	}
	// 前の刻みから次の刻みまで、どれだけ進んだか（0〜1）。描画の補間に使う
	double Alpha() const { return stepMs > 0.0 ? accMs / stepMs : 1.0; }
	// 次の刻みの時刻（ms。切り上げて、早く起きすぎない）。
	// 残りが1ms未満でも最低1ms先にする。時刻はms単位なので、同じmsの間は経過が0で
	// 刻みが進まず、「今すぐ」を返すとその1msの間ループが空回りする
	long long NextTickAt(long long nowMs) const {
		const double remain = stepMs - accMs;
		long long ms = (long long)remain;
		if ((double)ms < remain) ++ms;   // 切り上げ
		if (ms < 1) ms = 1;
		return nowMs + ms;
	}
	void Reset() { accMs = 0.0; }
};

//------------------------------------------------------------
// 描画の上限（基盤の設定）
//   垂直同期では、モニターの書き換えの「何回に1回」描くかしか選べない。
//   回数が一定なら間隔は均等（滑らか）、混ざるとばらつく。
//   上限を超えない範囲で、モニターの書き換えが割り切れる一番高い値を選ぶ。
//     144Hz・上限60 → 3回に1回 → 48fps
//------------------------------------------------------------
// 何回に1回描くか（1 = 毎回。上限0やモニター不明なら1）
inline int RenderDivisor(int refreshHz, int limitFps)
{
	if (limitFps <= 0 || refreshHz <= 0 || limitFps >= refreshHz) return 1;
	return (refreshHz + limitFps - 1) / limitFps;   // 切り上げ：上限を超えない
}
// 実際の描画FPS
inline double RenderFps(int refreshHz, int limitFps)
{
	if (refreshHz <= 0) return 0.0;
	return (double)refreshHz / RenderDivisor(refreshHz, limitFps);
}
// Present の同期の間隔（何回の書き換えにつき1回出すか）。DXGI が受け付けるのは1〜4。
// 4以下ならこれだけで、モニターの書き換えに揃った均等な間隔になる（タイマー不要）。
inline int RenderSyncInterval(int divisor)
{
	return (divisor >= 1 && divisor <= 4) ? divisor : 1;
}

// 次に描いてよい時刻。同期の間隔で表せない（5回以上に1回の）時だけ時刻で抑える。
// Present は前の絵が出るまで待つ（待ち行列を1枚にしている）ので、描いた直後は書き換えの
// 直後に近い。そこから (何回 - 0.5) 回分待ってから描けば、Present がちょうど何回目の
// 書き換えで出してくれる（半周期の余裕で、タイマーの1ms程度の誤差を吸収する）。
// 同期の間隔で足りる時・上限なしの時は、いつでも描いてよい（WakeTimer::kNone）。
inline long long RenderGateAt(long long lastPresentMs, int refreshHz, int divisor)
{
	if (divisor <= 4 || refreshHz <= 0 || lastPresentMs < 0) return WakeTimer::kNone;
	const double periodMs = 1000.0 / refreshHz;
	return lastPresentMs + (long long)(periodMs * (divisor - 0.5));
}
