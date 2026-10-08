#include "TextInput.h"
#include "SurfaceManager.h"
#include "PlacementResolve.h"
#include <imm.h>
#include <string>
#include <cstring>

#pragma comment(lib, "imm32.lib")

void TextInput::Init(HWND hwnd, SurfaceManager* surfaces)
{
	m_hwnd = hwnd;
	m_surfaces = surfaces;
	EnableIme(false);   // 既定は無効（打鍵で変換窓が出ないように）
	m_imeOn = false;
}

void TextInput::Begin(int owner, int surfaceId, int caretX, int caretY, int caretH, bool allowIme)
{
	if (owner == MEMESTICKER_NO_FOCUS) return;

	// 持ち主かサーフェスが変わったら、前の入力は終わらせてやり直す。
	// 前の持ち主は IsActive が false になるので、自分の欄を取り消しにする。
	const bool fresh = (owner != m_owner || surfaceId != m_surfaceId);
	if (fresh) {
		Reset();
		m_owner = owner;
		m_surfaceId = surfaceId;
		// 入力を受けるにはオーバーレイが前面である必要がある。
		// オーバーレイの欄は、クリックした時点で前面になっている。
		// デスクトップ層の欄は、一番下のウィンドウが前に出ないので、ここで前面にする
		//（直前のクリックを自分のプロセスが受けているので、OSに止められない）
		if (GetForegroundWindow() != m_hwnd && !SetForegroundWindow(m_hwnd))
			OutputDebugStringW(L"[TextInput] オーバーレイを前面にできなかった（文字入力は取り消される）\n");
	}

	bool place = fresh;
	if (caretX != m_caretX || caretY != m_caretY || caretH != m_caretH) {
		m_caretX = caretX; m_caretY = caretY; m_caretH = caretH;
		place = true;
	}
	if (allowIme != m_imeOn) {
		if (!allowIme) CancelComposition();   // 変換途中で数値欄へ移った等
		EnableIme(allowIme);
		m_imeOn = allowIme;
		place = true;
	}
	if (m_imeOn && place) PlaceImeWindows();
}

void TextInput::End(int owner)
{
	if (owner != m_owner) return;   // 持ち主以外は終わらせられない
	Reset();
}

void TextInput::Cancel()
{
	Reset();
}

void TextInput::Reset()
{
	if (m_imeOn) {
		CancelComposition();   // 変換途中の文字列が、終えた後に確定されて残らないように
		EnableIme(false);
		m_imeOn = false;
	}
	m_owner = MEMESTICKER_NO_FOCUS;
	m_surfaceId = 0;
	m_caretX = m_caretY = m_caretH = 0;
	m_queue.Clear();
	m_utf16.Reset();
}

bool TextInput::Poll(int owner, MsTextEvent& out)
{
	if (owner != m_owner || owner == MEMESTICKER_NO_FOCUS) return false;
	return m_queue.Pop(out);
}

bool TextInput::OnChar(WPARAM wParam)
{
	if (!IsAnyActive()) return false;

	uint32_t cp = 0;
	if (!m_utf16.Feed((uint32_t)wParam, cp)) return true;   // サロゲートの前半：後半を待つ
	if (!TextIsPrintable(cp)) return true;                   // 制御文字は編集キー側で拾う

	MsTextEvent e = {};
	e.type = MS_TEXT_CHAR;
	if (Utf8Encode(cp, e.utf8) > 0) m_queue.Push(e);
	return true;
}

bool TextInput::OnKeyDown(WPARAM vk)
{
	if (!IsAnyActive()) return false;

	// IMEが変換に使っているキー。欄にも効かせると二重になる（変換中の矢印・Enter等）
	if (vk == VK_PROCESSKEY) return false;

	const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
	const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
	const int key = TextEditKeyFromVk((int)vk, ctrl);
	if (key == MS_KEY_NONE) return false;

	MsTextEvent e = {};
	e.type = MS_TEXT_KEY;
	e.key = key;
	e.mods = (ctrl ? MS_MOD_CTRL : 0) | (shift ? MS_MOD_SHIFT : 0);
	m_queue.Push(e);
	return true;
}

void TextInput::EnableIme(bool on)
{
	if (!m_hwnd) return;
	// NULL を結び付ける＝IME無効。IACE_DEFAULT で既定のIMEに戻す。
	ImmAssociateContextEx(m_hwnd, nullptr, on ? IACE_DEFAULT : 0);
}

void TextInput::CancelComposition()
{
	if (!m_hwnd) return;
	HIMC himc = ImmGetContext(m_hwnd);
	if (!himc) return;
	ImmNotifyIME(himc, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
	ImmReleaseContext(m_hwnd, himc);
}

void TextInput::PlaceImeWindows()
{
	if (!m_hwnd || !m_surfaces) return;

	// サーフェスのローカル座標 → 画面座標 → ウィンドウのクライアント座標。
	// 欄はオーバーレイ・デスクトップ層のどちらにもありうる（層を移っても同じID）
	const SurfaceManager* ledger = LedgerOf(m_surfaceId);
	if (!ledger) return;
	Placement pl{};
	if (!ledger->GetPlacement(m_surfaceId, pl)) return;
	const RECT abs = resolveToAbsolute(pl, ledger->MonitorRect());
	POINT pt = { abs.left + m_caretX, abs.top + m_caretY };
	ScreenToClient(m_hwnd, &pt);

	HIMC himc = ImmGetContext(m_hwnd);
	if (!himc) return;

	// 変換窓：キャレットの位置から出す
	COMPOSITIONFORM cf = {};
	cf.dwStyle = CFS_POINT;
	cf.ptCurrentPos = pt;
	ImmSetCompositionWindow(himc, &cf);

	// 候補窓：キャレットの行を避けて出す（打っている文字を隠さない）
	CANDIDATEFORM cand = {};
	cand.dwIndex = 0;
	cand.dwStyle = CFS_EXCLUDE;
	cand.ptCurrentPos = pt;
	cand.rcArea = RECT{ pt.x, pt.y, pt.x + 1, pt.y + (m_caretH > 0 ? m_caretH : 16) };
	ImmSetCandidateWindow(himc, &cand);

	ImmReleaseContext(m_hwnd, himc);
}

const SurfaceManager* TextInput::LedgerOf(int surfaceId) const
{
	if (m_surfaces && m_surfaces->Contains(surfaceId)) return m_surfaces;
	if (m_desktop && m_desktop->Contains(surfaceId)) return m_desktop;
	return nullptr;
}

int TextInput::GetClipboardUtf8(char* out, int outSize) const
{
	if (!out || outSize <= 0) return 0;
	out[0] = '\0';
	if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return 0;
	if (!OpenClipboard(m_hwnd)) return 0;

	int written = 0;
	HANDLE h = GetClipboardData(CF_UNICODETEXT);
	if (h) {
		const wchar_t* w = (const wchar_t*)GlobalLock(h);
		if (w) {
			const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
			if (n > 1) {
				std::string s((size_t)n - 1, '\0');   // 貼り付け操作の時だけ。フレーム毎ではない
				WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);

				// 入りきらない分は文字の切れ目で切る（途中で切ると文字が壊れる）
				size_t len = s.size();
				if ((int)len >= outSize) {
					len = (size_t)outSize - 1;
					while (len > 0 && ((unsigned char)s[len] & 0xC0) == 0x80) --len;
				}
				memcpy(out, s.data(), len);
				out[len] = '\0';
				written = (int)len;
			}
			GlobalUnlock(h);
		}
	}
	CloseClipboard();
	return written;
}

void TextInput::SetClipboardUtf8(const char* utf8) const
{
	if (!utf8) return;
	const int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
	if (n <= 0) return;
	if (!OpenClipboard(m_hwnd)) return;

	EmptyClipboard();
	HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)n * sizeof(wchar_t));
	if (g) {
		wchar_t* w = (wchar_t*)GlobalLock(g);
		if (w) {
			MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, n);
			GlobalUnlock(g);
			// 成功したらメモリの持ち主はOSに移る。失敗した時だけ自分で解放する
			if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
		}
		else {
			GlobalFree(g);
		}
	}
	CloseClipboard();
}

int TextInput::CaretBlinkMs()
{
	const UINT t = GetCaretBlinkTime();
	return (t == INFINITE || t == 0) ? 0 : (int)t;
}
