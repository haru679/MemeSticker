#include "UpdatePanel.h"
#include "HostUiStyle.h"
#include "SurfaceManager.h"
#include "PluginManager.h"
#include "InputState.h"
#include "PlacementResolve.h"
#include "UpdateCore.h"
#include "ZipFile.h"
#include <ctime>

namespace fs = std::filesystem;

namespace {
	const int kPad = 16;
	const int kTitleH = 32;
	const int kLineH = 24;        // 補足の1行（zip の名前・注意）
	const int kBaseH = 30;        // 基盤の行
	const int kRowH = 30;
	const int kNoteH = 66;        // 読ませる文（3行）
	const int kBtnH = 32;
	const int kBtnW = 170;
	const int kCancelW = 110;
	const int kCloseW = 32;
	const int kMaxRows = 8;       // これより多いプラグインは「ほか N 個」にまとめる
	const int kCheckW = 18;

	std::string Bytes(uint64_t b) {
		char buf[32];
		if (b >= 1024ull * 1024) sprintf_s(buf, "%.1f MB", b / (1024.0 * 1024.0));
		else if (b >= 1024) sprintf_s(buf, "%llu KB", (unsigned long long)(b / 1024));
		else sprintf_s(buf, "%llu B", (unsigned long long)b);
		return buf;
	}

	// 読ませる文を、指定の色で折り返して描く
	void DrawWrapped(const DrawContext* dc, const RECT& box, const std::string& text, const UiColor& c, int font) {
		UiFont(dc, font);
		const int lh = dc->TextHeight ? dc->TextHeight(dc->impl) : 18;
		const int maxLines = lh > 0 ? (int)(box.bottom - box.top) / lh : 1;
		if (maxLines > 0) {
			const auto lines = UiWrapText(dc, text.c_str(), (int)(box.right - box.left), maxLines);
			for (size_t i = 0; i < lines.size(); ++i)
				UiDrawTextColored(dc, lines[i].c_str(), (int)box.left, (int)box.top + (int)i * lh, c);
		}
		UiFont(dc, 0);
	}

	int TextW(const DrawContext* dc, const std::string& s) {
		return dc->TextWidth ? dc->TextWidth(dc->impl, s.c_str()) : (int)s.size() * 9;
	}

	// 入る物が「読み込まない」中身の注意に当たる時の一言（当たらなければ空）。
	// 入れること自体は止めない（設定を変えれば動く）
	std::string BlockedWarning(const Updater::Analysis& a, const std::vector<std::string>& blocked) {
		for (const Updater::PluginRow& p : a.plugins) {
			if (p.state == Updater::PluginRow::kSame) continue;
			const std::string t = PluginMeta::FirstBlocked(p.contentTags, blocked);
			if (!t.empty())
				return "「" + PluginMeta::Label(t) + "」は読み込まない設定なので、" + p.displayName
					+ " は入れても動きません（設定の「中身の注意」で変えられます）。";
		}
		return std::string();
	}
}

UpdatePanel::~UpdatePanel()
{
	if (m_job.joinable()) m_job.join();
}

void UpdatePanel::Create(SurfaceManager& surfaces, PluginManager& plugins, InputState& input,
	const int& cursorX, const int& cursorY, const std::wstring& exeDir, const std::string& appVersion, Hooks hooks)
{
	m_style = HostUiStyle();
	m_surfaces = &surfaces;
	m_plugins = &plugins;
	m_input = &input;
	m_cursorX = &cursorX;
	m_cursorY = &cursorY;
	m_exeDir = exeDir;
	m_appVersion = appVersion;
	m_hooks = std::move(hooks);
	m_surfaceId = m_surfaces->CreateHostDraw(
		Placement{ Anchor::Center, 0, -40, m_width, m_height },
		[this](const DrawContext* dc) { Draw(dc); },
		[this](const HitTestContext* hc) { return HitTest(hc); });
}

std::string UpdatePanel::NowText(bool forFile)
{
	const std::time_t t = std::time(nullptr);
	std::tm tm{};
	localtime_s(&tm, &t);
	char buf[32];
	std::strftime(buf, sizeof(buf), forFile ? "%Y%m%d_%H%M%S" : "%Y-%m-%d %H:%M", &tm);
	return buf;
}

// 今入っている物（基盤の版と、プラグインの name・表示名・版・plugins の下のフォルダ）
Updater::Installed UpdatePanel::Installed() const
{
	Updater::Installed now;
	now.hostVersion = m_appVersion;
	const std::wstring base = m_exeDir + L"\\plugins\\";
	for (const PluginManager::PluginInfo& p : m_plugins->ListPlugins(true)) {
		Updater::Installed::Plugin ip{ p.name, p.displayName, p.version, std::string() };
		if (p.dir.size() > base.size() && _wcsnicmp(p.dir.c_str(), base.c_str(), base.size()) == 0) {
			std::wstring rest = p.dir.substr(base.size());
			const size_t cut = rest.find_first_of(L"\\/");
			if (cut != std::wstring::npos) rest = rest.substr(0, cut);
			ip.folder = ZipUtf8FromPath(fs::path(rest));
		}
		now.plugins.push_back(ip);
	}
	return now;
}

void UpdatePanel::RunJob(std::function<void()> job)
{
	if (m_job.joinable()) m_job.join();
	m_jobDone = false;
	m_jobOk = false;
	m_jobError.clear();
	m_progress.done = 0;
	m_progress.total = 0;
	m_shownDone = -1;
	m_job = std::thread([this, job]() {
		job();
		m_jobDone = true;
		if (m_hooks.wake) m_hooks.wake();   // 待っているループを起こす
	});
}

bool UpdatePanel::JobFinished()
{
	if (!m_jobDone) return false;
	if (m_job.joinable()) m_job.join();
	m_jobDone = false;
	return true;
}

void UpdatePanel::Show(State s)
{
	m_state = s;
	Layout();
	if (s != kExporting) m_surfaces->BringToFront(m_surfaceId, MEMESTICKER_HOST_PLUGINID);
	m_dirty = true;
}

void UpdatePanel::Hide()
{
	m_state = kHidden;
	m_btnCheck.clear();
	m_dirty = true;
}

void UpdatePanel::Fail(const std::string& message)
{
	m_error = message;
	Show(kError);
}

//------------------------------------------------------------
// 始める
//------------------------------------------------------------
void UpdatePanel::OpenUpdate(const std::wstring& zip)
{
	if (IsBusy()) return;
	const Updater::Installed now = Installed();
	const fs::path z(zip), exe(m_exeDir);
	Show(kUpdAnalyzing);
	RunJob([this, z, exe, now]() { m_upd = Updater::Analyze(z, exe, now); });
}

void UpdatePanel::OpenImport(const std::wstring& zip)
{
	if (IsBusy()) return;
	const Updater::Installed now = Installed();
	const fs::path z(zip);
	Show(kImpAnalyzing);
	RunJob([this, z, now]() { m_imp = Updater::AnalyzeTransfer(z, now); });
}

void UpdatePanel::StartExport(const std::wstring& zip)
{
	if (IsBusy()) return;
	m_exportZip = zip;
	const fs::path user = fs::path(m_exeDir) / "user", z(zip);
	const std::string ver = m_appVersion, created = NowText(false);
	Show(kExporting);
	RunJob([this, user, z, ver, created]() {
		m_jobOk = Updater::Export(user, z, ver, created, &m_progress, m_jobError);
	});
}

//------------------------------------------------------------
// 入れ替え（出し終えた後。ループで）
//------------------------------------------------------------
void UpdatePanel::FinishUpdate()
{
	std::string err;
	if (m_upd.hostChanged) {
		// 基盤の物が変わる：全部入れ替えて、新しい exe で起動し直す（動いている exe・DLL も名前は替えられる）
		if (!Updater::Swap(m_upd, fs::path(m_exeDir), err)) { Fail("更新できませんでした（元の版のままです）。" + err); return; }
		Hide();
		if (m_hooks.restart) m_hooks.restart(L"--after-update " + std::wstring(m_upd.oldVersion.begin(), m_upd.oldVersion.end()));
		return;
	}
	ApplyPluginOnly();
}

// プラグインの物だけ：そのプラグインを外してから入れ替え、読み直す（基盤は動いたまま）
void UpdatePanel::ApplyPluginOnly()
{
	const std::vector<std::string> folders = m_upd.ChangedFolders();
	const std::wstring base = m_exeDir + L"\\plugins\\";
	std::vector<std::string> restart;
	for (const PluginManager::PluginInfo& p : m_plugins->ListPlugins(false)) {
		bool hit = false;
		for (const std::string& f : folders) {
			const std::wstring dir = base + ZipPathFromUtf8(f).wstring();
			if (p.dir.size() >= dir.size() && _wcsnicmp(p.dir.c_str(), dir.c_str(), dir.size()) == 0
				&& (p.dir.size() == dir.size() || p.dir[dir.size()] == L'\\')) hit = true;
		}
		if (!hit) continue;
		if (p.running) restart.push_back(p.name);
		m_plugins->UnloadPlugin(p.pluginId);   // DLL を手放す（掴んだままだと置き換えられない）
	}

	std::string err;
	const bool ok = Updater::Swap(m_upd, fs::path(m_exeDir), err);
	if (ok) Updater::CleanupLeftovers(fs::path(m_exeDir));   // 外した後なので、古い DLL も消せる
	if (m_hooks.reloadPlugins) m_hooks.reloadPlugins();      // 失敗した時も、元の物を読み直す
	for (const PluginManager::PluginInfo& p : m_plugins->ListPlugins(false))
		for (const std::string& n : restart)
			if (p.name == n && !p.running) m_plugins->StartPlugin(p.pluginId);

	if (!ok) { Fail("入れ替えられませんでした（元の版のままです）。" + err); return; }
	std::string msg;
	int changed = 0;
	for (const Updater::PluginRow& r : m_upd.plugins) {
		if (r.state == Updater::PluginRow::kSame) continue;
		++changed;
		if (msg.empty()) msg = r.displayName + (r.state == Updater::PluginRow::kAdded ? " を追加しました" : " を入れ替えました")
			+ (r.oldVersion.empty() || r.oldVersion == r.newVersion ? "" : "（" + r.oldVersion + " → " + r.newVersion + "）");
	}
	if (changed > 1) msg = std::to_string(changed) + " 個のプラグインを追加・更新しました";
	if (msg.empty()) msg = "プラグインを入れ替えました";
	Hide();
	if (m_hooks.notify) m_hooks.notify(msg);
}

//------------------------------------------------------------
// 毎フレーム
//------------------------------------------------------------
bool UpdatePanel::Update()
{
	if (m_state == kHidden) { const bool d = m_dirty; m_dirty = false; return d; }
	bool changed = m_dirty;
	m_dirty = false;

	// 別の作業の進み具合
	if (m_progress.done.load() != m_shownDone) { m_shownDone = m_progress.done.load(); changed = true; }
	if (JobFinished()) {
		changed = true;
		switch (m_state) {
		case kUpdAnalyzing:
			if (!m_upd.ok) Fail(m_upd.error);
			else Show(kUpdPlan);
			break;
		case kUpdStaging:
			if (!m_jobOk) Fail("新しい物を出せませんでした（元の版のままです）。" + m_jobError);
			else FinishUpdate();
			break;
		case kImpAnalyzing:
			if (!m_imp.ok) { Fail(m_imp.error); break; }
			m_checked.assign(m_imp.owners.size(), false);
			for (size_t i = 0; i < m_imp.owners.size(); ++i) m_checked[i] = m_imp.owners[i].installed;
			m_btnCheck.assign(m_imp.owners.size(), UiButton{});
			Show(kImpPlan);
			break;
		case kImporting:
			if (m_jobOk) { Hide(); if (m_hooks.restart) m_hooks.restart(L"--after-import"); }
			else {
				// 止めた物を戻してから知らせる
				for (const PluginManager::PluginInfo& p : m_plugins->ListPlugins(false))
					for (const std::string& n : m_wasRunning)
						if (p.name == n && !p.running) m_plugins->StartPlugin(p.pluginId);
				Fail("読み込めませんでした。" + m_jobError);
			}
			break;
		case kExporting: {
			Hide();
			const std::string name = ZipUtf8FromPath(fs::path(m_exportZip).filename());
			if (m_hooks.notify) m_hooks.notify(m_jobOk ? "書き出しました：" + name : "書き出せませんでした（" + m_jobError + "）");
			break;
		}
		default: break;
		}
		if (m_state == kHidden) return true;
	}
	if (m_state == kExporting) return changed;

	Placement pl{};
	if (!m_surfaces->GetPlacement(m_surfaceId, pl)) return changed;
	const RECT abs = resolveToAbsolute(pl, m_surfaces->MonitorRect());
	const int mx = *m_cursorX - abs.left, my = *m_cursorY - abs.top;
	if (m_surfaces->TopmostIdAt(*m_cursorX, *m_cursorY) != m_surfaceId) {
		auto clear = [&](UiButton& b) { if (b.hovered || b.pressed) changed = true; b.hovered = b.pressed = false; };
		clear(m_btnClose); clear(m_btnCancel); clear(m_btnOk);
		for (UiButton& b : m_btnCheck) clear(b);
		return changed;
	}
	const bool down = m_input->IsDown(VK_LBUTTON);
	const bool pressed = m_input->IsPressed(VK_LBUTTON);
	const bool released = m_input->IsReleased(VK_LBUTTON);
	auto button = [&](UiButton& b) {
		const bool before = b.hovered;
		const bool fired = b.Update(mx, my, down, pressed, released);
		if (b.hovered != before) changed = true;
		return fired;
	};

	// 作業の途中は閉じさせない（入れ替えの途中で止めると、半分だけ入れ替わるため）
	const bool working = m_state == kUpdAnalyzing || m_state == kUpdStaging || m_state == kImpAnalyzing || m_state == kImporting;
	if (working) return changed;

	if (button(m_btnClose) || button(m_btnCancel)) { Hide(); return true; }

	if (m_state == kUpdPlan && !m_upd.files.empty() && button(m_btnOk)) {
		const Updater::Analysis a = m_upd;
		const fs::path exe(m_exeDir);
		Show(kUpdStaging);
		RunJob([this, a, exe]() { m_jobOk = Updater::Stage(a, exe, &m_progress, m_jobError); });
		return true;
	}

	if (m_state == kImpPlan) {
		for (size_t i = 0; i < m_btnCheck.size(); ++i)
			if (button(m_btnCheck[i])) { m_checked[i] = !m_checked[i]; changed = true; }
		std::set<std::string> owners;
		for (size_t i = 0; i < m_checked.size(); ++i) if (m_checked[i]) owners.insert(m_imp.owners[i].owner);
		if (!owners.empty() && button(m_btnOk)) {
			// 全部止めてから置き換える（止める時にプラグインが保存するので、読み込んだ物を上書きさせない）
			m_wasRunning.clear();
			for (const PluginManager::PluginInfo& p : m_plugins->ListPlugins(false))
				if (p.running) { m_wasRunning.push_back(p.name); m_plugins->StopPlugin(p.pluginId); }
			const Updater::TransferAnalysis a = m_imp;
			const fs::path user = fs::path(m_exeDir) / "user";
			const fs::path backup = fs::path(m_exeDir) / "backup" / ("user_" + NowText(true) + ".zip");
			const std::string ver = m_appVersion, created = NowText(false);
			Show(kImporting);
			RunJob([this, a, owners, user, backup, ver, created]() {
				m_jobOk = Updater::Import(a, owners, user, backup, ver, created, &m_progress, m_jobError);
			});
			return true;
		}
	}
	return changed;
}

//------------------------------------------------------------
// 大きさ
//------------------------------------------------------------
void UpdatePanel::Layout()
{
	int h = kPad + kTitleH + 8;
	switch (m_state) {
	case kUpdPlan: {
		h += kLineH;                                  // zip の名前
		if (m_upd.full) h += kBaseH;                  // 基盤
		h += kLineH * ((m_upd.older ? 1 : 0) + (m_upd.majorDiffers ? 1 : 0) + (m_upd.hostVersionNotRaised ? 1 : 0));
		if (!m_upd.plugins.empty()) {
			h += kLineH;                              // 「プラグイン」
			m_visibleRows = (int)m_upd.plugins.size() < kMaxRows ? (int)m_upd.plugins.size() : kMaxRows;
			m_rowsTop = h;
			h += kRowH * m_visibleRows;
			if ((int)m_upd.plugins.size() > kMaxRows) h += kLineH;
		}
		if (!BlockedWarning(m_upd, m_plugins->BlockedTags()).empty()) h += kLineH * 2;
		h += kNoteH;
		break;
	}
	case kImpPlan:
		h += kLineH + kLineH;                         // zip の名前・「読み込む物」
		m_rowsTop = h;
		m_visibleRows = (int)m_imp.owners.size();
		h += kRowH * m_visibleRows + kNoteH;
		break;
	case kError:
		h += kNoteH + 22;
		break;
	default:                                          // 調べている・入れ替えている
		h += kBaseH + 18 + kLineH + 8;
		break;
	}
	h += kBtnH + kPad;
	m_height = h;

	const int w = m_width;
	m_btnClose.rect = RECT{ w - kPad - kCloseW, kPad, w - kPad, kPad + kTitleH };
	const LONG by = h - kPad - kBtnH;
	m_btnOk.rect = RECT{ w - kPad - kBtnW, by, w - kPad, by + kBtnH };
	m_btnCancel.rect = RECT{ m_btnOk.rect.left - 8 - kCancelW, by, m_btnOk.rect.left - 8, by + kBtnH };
	if (m_state == kError) { m_btnCancel.rect = m_btnOk.rect; m_btnOk.rect = RECT{}; }
	for (size_t i = 0; i < m_btnCheck.size(); ++i) {
		const LONG top = m_rowsTop + (LONG)i * kRowH;
		m_btnCheck[i].rect = RECT{ kPad, top, w - kPad, top + kRowH };   // 行のどこを押しても切り替わる
	}

	Placement pl{};
	if (m_surfaces->GetPlacement(m_surfaceId, pl)) {
		pl.w = m_width;
		pl.h = m_height;
		m_surfaces->SetPlacement(m_surfaceId, pl);
	}
}

//------------------------------------------------------------
// 描く
//------------------------------------------------------------
void UpdatePanel::Draw(const DrawContext* dc)
{
	if (m_state == kHidden || m_state == kExporting) return;
	const int w = m_width;
	UiDrawPanel(dc, RECT{ 0, 0, dc->width, dc->height }, m_style);

	const char* title = (m_state == kImpAnalyzing || m_state == kImpPlan || m_state == kImporting) ? "引き継ぎを読み込む" : "追加・更新";
	UiDrawTitle(dc, RECT{ kPad, kPad, w - kPad, kPad + kTitleH }, title, m_style);
	const bool working = m_state == kUpdAnalyzing || m_state == kUpdStaging || m_state == kImpAnalyzing || m_state == kImporting;
	if (!working) UiDrawButton(dc, m_btnClose, "×", m_style);
	const LONG lineY = kPad + kTitleH + 4;
	dc->FillRect(dc->impl, RECT{ kPad, lineY, w - kPad, lineY + 1 }, m_style.dim.r, m_style.dim.g, m_style.dim.b, 0.3f);
	int y = kPad + kTitleH + 8;
	const UiColor white{ 1, 1, 1, 1 };

	auto smallLine = [&](const std::string& s, const UiColor& c, int x) { UiDrawSmall(dc, RECT{ kPad, y, w - kPad, y + kLineH }, x, s.c_str(), c, m_style); };
	auto footer = [&](const char* ok, bool enabled) {
		UiDrawButton(dc, m_btnCancel, "取り消し", m_style);
		if (enabled) UiDrawButton(dc, m_btnOk, ok, m_style);
		else {
			dc->FillRect(dc->impl, m_btnOk.rect, m_style.item.r, m_style.item.g, m_style.item.b, 0.45f);
			UiDrawTextColored(dc, ok, (int)m_btnOk.rect.left + ((int)(m_btnOk.rect.right - m_btnOk.rect.left) - TextW(dc, ok)) / 2,
				UiTextTop(dc, m_btnOk.rect), m_style.faint);
		}
	};

	if (working) {
		const char* what = m_state == kUpdAnalyzing || m_state == kImpAnalyzing ? "調べています…"
			: m_state == kUpdStaging ? "新しい物を出しています…" : "読み込んでいます…";
		UiDrawTextColored(dc, what, kPad, y + 4, white);
		y += kBaseH;
		const int total = m_progress.total.load(), done = m_progress.done.load();
		const RECT bar{ kPad, y + 4, w - kPad, y + 10 };
		dc->FillRect(dc->impl, bar, m_style.item.r, m_style.item.g, m_style.item.b, 1.0f);
		if (total > 0) {
			const LONG fill = bar.left + (LONG)((bar.right - bar.left) * (double)done / total);
			dc->FillRect(dc->impl, RECT{ bar.left, bar.top, fill, bar.bottom }, m_style.ok.r, m_style.ok.g, m_style.ok.b, 1.0f);
		}
		y += 18;
		const std::string note = m_state == kUpdStaging
			? (m_upd.hostChanged ? "終わったら自動で再起動します。失敗した時は元の版に戻します。" : "終わったら、変わるプラグインだけ入れ替えます。")
			: m_state == kImporting ? "終わったら自動で再起動します。" : "zip の中と今のファイルを比べています。";
		DrawWrapped(dc, RECT{ kPad, y, w - kPad, y + kLineH * 2 }, note, m_style.dim, m_style.fontText);
		return;
	}

	if (m_state == kError) {
		DrawWrapped(dc, RECT{ kPad, y + 4, w - kPad, y + 4 + kNoteH }, m_error, m_style.danger, m_style.fontText);
		UiDrawButton(dc, m_btnCancel, "閉じる", m_style);
		return;
	}

	if (m_state == kUpdPlan) {
		smallLine(m_upd.zipName, m_style.faint, kPad);
		y += kLineH;
		if (m_upd.full) {
			const RECT r{ kPad, y, w - kPad, y + kBaseH };
			UiDrawTextColored(dc, "基盤", kPad, UiTextTop(dc, r), white);
			if (m_upd.hostChanged) {
				const std::string v = m_upd.oldVersion + "  →  " + m_upd.newVersion;
				UiDrawTextColored(dc, v.c_str(), w - kPad - TextW(dc, v), UiTextTop(dc, r), white);
			}
			else UiDrawTextColored(dc, "変わらない", w - kPad - TextW(dc, "変わらない"), UiTextTop(dc, r), m_style.faint);
			y += kBaseH;
		}
		if (m_upd.majorDiffers) { smallLine("大きい版が変わります。zip に入っていないプラグインは動かなくなります", m_style.danger, kPad); y += kLineH; }
		if (m_upd.older) { smallLine("今より古い版です", m_style.warn, kPad); y += kLineH; }
		if (m_upd.hostVersionNotRaised) { smallLine("基盤の中身が変わったのに、版の番号が同じです", m_style.warn, kPad); y += kLineH; }

		if (!m_upd.plugins.empty()) {
			smallLine("プラグイン", m_style.faint, kPad);
			y += kLineH;
			for (int i = 0; i < m_visibleRows; ++i, y += kRowH) {
				const Updater::PluginRow& p = m_upd.plugins[(size_t)i];
				const RECT r{ kPad + 8, y, w - kPad, y + kRowH };
				const bool same = p.state == Updater::PluginRow::kSame;
				UiDrawTextColored(dc, p.displayName.c_str(), (int)r.left, UiTextTop(dc, r), same ? m_style.faint : white);
				if (!p.contentTags.empty())   // 中身の注意は名前の横に（入れる前に気づけるように）
					UiDrawSmall(dc, r, (int)r.left + TextW(dc, p.displayName) + 12,
						PluginMeta::JoinLabels(p.contentTags).c_str(), m_style.warn, m_style);
				int x = w - kPad;
				if (same) {
					const std::string s = p.newVersion + "  変わらない";
					x -= TextW(dc, s);
					UiDrawTextColored(dc, s.c_str(), x, UiTextTop(dc, r), m_style.faint);
				}
				else if (p.state == Updater::PluginRow::kAdded) {
					x -= TextW(dc, p.newVersion);
					UiDrawTextColored(dc, p.newVersion.c_str(), x, UiTextTop(dc, r), white);
					x -= 8 + UiSmallWidth(dc, "追加", m_style);
					UiDrawSmall(dc, r, x, "追加", m_style.selected, m_style);
				}
				else {
					const std::string v = p.oldVersion + "  →  " + p.newVersion;
					x -= TextW(dc, v);
					UiDrawTextColored(dc, v.c_str(), x, UiTextTop(dc, r), white);
					if (p.versionNotRaised) {
						x -= 8 + UiSmallWidth(dc, "版が同じ", m_style);
						UiDrawSmall(dc, r, x, "版が同じ", m_style.warn, m_style);
					}
				}
			}
			const int more = (int)m_upd.plugins.size() - m_visibleRows;
			if (more > 0) {
				int changedMore = 0;
				for (size_t i = (size_t)m_visibleRows; i < m_upd.plugins.size(); ++i)
					if (m_upd.plugins[i].state != Updater::PluginRow::kSame) ++changedMore;
				const std::string s = "ほか " + std::to_string(more) + " 個" + (changedMore ? "（変わる物 " + std::to_string(changedMore) + " 個）" : "は変わらない");
				smallLine(s, m_style.faint, kPad + 8);
				y += kLineH;
			}
		}

		const std::string blockedNote = BlockedWarning(m_upd, m_plugins->BlockedTags());
		if (!blockedNote.empty()) {
			DrawWrapped(dc, RECT{ kPad, y + 6, w - kPad, y + 6 + kLineH * 2 }, blockedNote, m_style.warn, m_style.fontText);
			y += kLineH * 2;
		}
		// 新しいプラグインが増えるだけなら「追加」と言う（入れ替える物が無いのに「入れ替える」と言わない）
		bool onlyAdded = !m_upd.hostChanged;
		for (const Updater::PluginRow& p : m_upd.plugins)
			if (p.state == Updater::PluginRow::kChanged) onlyAdded = false;
		std::string note;
		if (m_upd.files.empty()) note = "今と同じです。入れる物はありません。";
		else if (m_upd.hostChanged) note = "設定と保存データ（user）はそのままです。入れ替えたら再起動します（" + Bytes(m_upd.bytes) + "）。";
		else if (onlyAdded) note = "設定と保存データ（user）はそのままです。新しいプラグインを足します。再起動はしません。";
		else note = "設定と保存データ（user）はそのままです。変わるプラグインだけ止めて入れ替えます。再起動はしません。";
		DrawWrapped(dc, RECT{ kPad, y + 6, w - kPad, y + kNoteH }, note, m_style.dim, m_style.fontText);
		footer(m_upd.hostChanged ? "更新して再起動" : (onlyAdded ? "追加する" : "入れ替える"), !m_upd.files.empty());
		return;
	}

	if (m_state == kImpPlan) {
		std::string head = m_imp.zipName;
		if (!m_imp.created.empty()) head += "（書き出した日 " + m_imp.created + (m_imp.version.empty() ? "" : "・" + m_imp.version) + "）";
		smallLine(head, m_style.faint, kPad);
		y += kLineH;
		smallLine("読み込む物", m_style.faint, kPad);
		y += kLineH;
		bool any = false;
		for (size_t i = 0; i < m_imp.owners.size(); ++i, y += kRowH) {
			const Updater::OwnerRow& o = m_imp.owners[i];
			const RECT r{ kPad, y, w - kPad, y + kRowH };
			if (i < m_btnCheck.size() && m_btnCheck[i].hovered)
				dc->FillRect(dc->impl, r, m_style.itemHover.r, m_style.itemHover.g, m_style.itemHover.b, 0.6f);
			// 選んだ印：枠と、選んだら中を青く（選択の色）
			const int cy = (int)(r.top + r.bottom) / 2;
			const RECT box{ kPad + 6, cy - kCheckW / 2, kPad + 6 + kCheckW, cy + kCheckW / 2 };
			UiDrawFrame(dc, box, m_style.dim);
			if (m_checked[i]) {
				any = true;
				dc->FillRect(dc->impl, RECT{ box.left + 4, box.top + 4, box.right - 4, box.bottom - 4 },
					m_style.selected.r, m_style.selected.g, m_style.selected.b, 1.0f);
			}
			UiDrawTextColored(dc, o.label.c_str(), (int)box.right + 10, UiTextTop(dc, r), o.installed ? white : m_style.faint);
			if (!o.installed) {
				const int x = w - kPad - 8 - UiSmallWidth(dc, "この PC に無い", m_style);
				UiDrawSmall(dc, r, x, "この PC に無い", m_style.warn, m_style);
			}
			else {
				const std::string s = Bytes(o.bytes);
				UiDrawSmall(dc, r, w - kPad - 8 - UiSmallWidth(dc, s.c_str(), m_style), s.c_str(), m_style.faint, m_style);
			}
		}
		DrawWrapped(dc, RECT{ kPad, y + 6, w - kPad, y + kNoteH },
			"選んだ物は今の物と置き換えます。今の物は backup フォルダに zip で残します（戻せます）。読み込んだら再起動します。",
			m_style.dim, m_style.fontText);
		footer("読み込んで再起動", any);
	}
}
