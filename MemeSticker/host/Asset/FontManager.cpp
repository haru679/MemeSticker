#include "FontManager.h"
#include <vector>
#include <fstream>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
// windowscodecs.lib（WIC）はシステムにより自動リンクされるが、明示しておく
#pragma comment(lib, "windowscodecs.lib")

bool FontManager::Init(const std::wstring& fontPath, float pxSize,
	FontUploader uploader, void* user)
{
	m_pxSize = pxSize;
	m_uploader = uploader;
	m_uploaderUser = user;

	// COM（WIC用）。既に別で初期化済みでも害はない。
	HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	m_comInited = SUCCEEDED(hr);

	// D2D ファクトリ
	if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
		m_d2dFactory.GetAddressOf()))) return false;

	// DirectWrite ファクトリ（5：InMemoryFontFileLoader を使う）
	if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
		__uuidof(IDWriteFactory5), reinterpret_cast<IUnknown**>(m_dwrite.GetAddressOf()))))
		return false;

	// WIC ファクトリ
	if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
		IID_PPV_ARGS(m_wic.GetAddressOf())))) return false;

	// --- .ttf ファイルを読んでメモリ上のフォントとして登録する ---
	// インストール不要（実行環境に同梱したファイルをそのまま使う）。

	// 1) ファイルをメモリに読む
	std::vector<uint8_t> fontBytes;
	{
		std::ifstream f(fontPath, std::ios::binary | std::ios::ate);
		if (!f) return false;
		std::streamsize size = f.tellg();
		if (size <= 0) return false;
		f.seekg(0);
		fontBytes.resize((size_t)size);
		if (!f.read(reinterpret_cast<char*>(fontBytes.data()), size)) return false;
	}

	// 2) メモリ上のバイト列をフォントファイル参照にする
	ComPtr<IDWriteInMemoryFontFileLoader> memLoader;
	if (FAILED(m_dwrite->CreateInMemoryFontFileLoader(memLoader.GetAddressOf()))) return false;
	if (FAILED(m_dwrite->RegisterFontFileLoader(memLoader.Get()))) return false;
	m_memLoader = memLoader;   // 共有のファクトリに登録したままにしないよう、Uninit で外す

	ComPtr<IDWriteFontFile> fontFile;
	if (FAILED(memLoader->CreateInMemoryFontFileReference(
		m_dwrite.Get(), fontBytes.data(), (UINT32)fontBytes.size(), nullptr,
		fontFile.GetAddressOf())))
		return false;

	// 3) FontSetBuilder1 に追加 → FontSet → FontCollection
	//    （AddFontFile は FontSetBuilder1 のメンバー）
	ComPtr<IDWriteFontSetBuilder1> setBuilder;
	if (FAILED(m_dwrite->CreateFontSetBuilder(setBuilder.GetAddressOf()))) return false;
	if (FAILED(setBuilder->AddFontFile(fontFile.Get()))) return false;

	ComPtr<IDWriteFontSet> fontSet;
	if (FAILED(setBuilder->CreateFontSet(fontSet.GetAddressOf()))) return false;
	if (FAILED(m_dwrite->CreateFontCollectionFromFontSet(fontSet.Get(), m_fontColl.GetAddressOf())))
		return false;

	// 4) コレクション先頭のファミリ名を取り出す（同梱フォントの名前）
	wchar_t familyName[128] = L"";
	if (m_fontColl->GetFontFamilyCount() > 0) {
		ComPtr<IDWriteFontFamily> family;
		if (SUCCEEDED(m_fontColl->GetFontFamily(0, family.GetAddressOf()))) {
			ComPtr<IDWriteLocalizedStrings> names;
			if (SUCCEEDED(family->GetFamilyNames(names.GetAddressOf()))) {
				UINT32 idx = 0; BOOL exists = FALSE;
				names->FindLocaleName(L"en-us", &idx, &exists);
				if (!exists) idx = 0;
				names->GetString(idx, familyName, 128);
			}
		}
	}
	if (familyName[0] == L'\0') return false;

	// 5) 読み込んだコレクション＋ファミリ名で TextFormat を作る
	if (FAILED(m_dwrite->CreateTextFormat(
		familyName, m_fontColl.Get(),
		DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
		m_pxSize, L"ja-jp", m_textFormat.GetAddressOf())))
		return false;

	return true;
}

void FontManager::Uninit()
{
	m_cache.clear();
	m_textFormat.Reset();
	m_fontColl.Reset();
	if (m_dwrite && m_memLoader) m_dwrite->UnregisterFontFileLoader(m_memLoader.Get());
	m_memLoader.Reset();
	m_wic.Reset();
	m_dwrite.Reset();
	m_d2dFactory.Reset();
	if (m_comInited) { CoUninitialize(); m_comInited = false; }
}

// 1文字を D2D+WIC で RGBA ビットマップに描く。
bool FontManager::RasterizeGlyph(wchar_t ch, std::vector<uint8_t>& pixels,
	int& outW, int& outH, int& advance)
{
	// まず文字のレイアウトを測って、必要なビットマップサイズを求める
	wchar_t str[2] = { ch, 0 };
	ComPtr<IDWriteTextLayout> layout;
	if (FAILED(m_dwrite->CreateTextLayout(str, 1, m_textFormat.Get(),
		m_pxSize * 2.0f, m_pxSize * 2.0f, layout.GetAddressOf())))
		return false;

	DWRITE_TEXT_METRICS tm{};
	layout->GetMetrics(&tm);

	// ビットマップサイズ（最低1px確保。余白を少し持たせる）
	int w = (int)ceilf(tm.widthIncludingTrailingWhitespace) + 2;
	int h = (int)ceilf(tm.height) + 2;
	if (w < 1) w = 1;
	if (h < 1) h = 1;
	advance = (int)ceilf(tm.widthIncludingTrailingWhitespace);

	// WIC ビットマップ（32bit PBGRA＝D2D標準）
	ComPtr<IWICBitmap> wicBmp;
	if (FAILED(m_wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA,
		WICBitmapCacheOnLoad, wicBmp.GetAddressOf())))
		return false;

	// WIC ビットマップ上に D2D レンダーターゲットを作る
	D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
		D2D1_RENDER_TARGET_TYPE_DEFAULT,
		D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
	ComPtr<ID2D1RenderTarget> rt;
	if (FAILED(m_d2dFactory->CreateWicBitmapRenderTarget(wicBmp.Get(), rtProps, rt.GetAddressOf())))
		return false;

	// 白文字で描く（色は描画時にシェーダ側で乗算できるよう、まずは白）
	ComPtr<ID2D1SolidColorBrush> brush;
	if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), brush.GetAddressOf())))
		return false;

	rt->BeginDraw();
	rt->Clear(D2D1::ColorF(0, 0, 0, 0));   // 透明背景
	rt->DrawTextLayout(D2D1::Point2F(0, 0), layout.Get(), brush.Get());
	if (FAILED(rt->EndDraw())) return false;

	// WIC ビットマップから RGBA ピクセルを取り出す
	// D2D は PBGRA（プリマルチ済みBGRA）。既存経路は RGBA なので並べ替える。
	ComPtr<IWICBitmapLock> lock;
	WICRect rc = { 0, 0, w, h };
	if (FAILED(wicBmp->Lock(&rc, WICBitmapLockRead, lock.GetAddressOf())))
		return false;

	UINT stride = 0, bufSize = 0;
	BYTE* src = nullptr;
	lock->GetStride(&stride);
	lock->GetDataPointer(&bufSize, &src);
	if (!src) return false;

	pixels.assign((size_t)w * h * 4, 0);
	for (int y = 0; y < h; ++y) {
		const BYTE* srow = src + (size_t)y * stride;
		uint8_t* drow = pixels.data() + (size_t)y * w * 4;
		for (int x = 0; x < w; ++x) {
			// PBGRA → RGBA
			BYTE b = srow[x * 4 + 0];
			BYTE g = srow[x * 4 + 1];
			BYTE r = srow[x * 4 + 2];
			BYTE a = srow[x * 4 + 3];
			drow[x * 4 + 0] = r;
			drow[x * 4 + 1] = g;
			drow[x * 4 + 2] = b;
			drow[x * 4 + 3] = a;
		}
	}

	outW = w;
	outH = h;
	if (m_lineHeight <= 0) m_lineHeight = h;   // 行の高さを控える（UIの縦揃え用）
	return true;
}

int FontManager::MeasureWidth(const wchar_t* text)
{
	if (!text) return 0;
	int w = 0;
	for (const wchar_t* p = text; *p; ++p) {
		const Glyph* g = GetGlyph(*p);
		if (g) w += g->advance;
	}
	return w;
}

const Glyph* FontManager::GetGlyph(wchar_t ch)
{
	// キャッシュにあれば再利用
	auto it = m_cache.find(ch);
	if (it != m_cache.end()) return &it->second;

	// 無ければ生成 → テクスチャ化 → キャッシュ
	std::vector<uint8_t> pixels;
	int w = 0, h = 0, advance = 0;
	if (!RasterizeGlyph(ch, pixels, w, h, advance)) return nullptr;
	if (!m_uploader) return nullptr;

	int tex = m_uploader(pixels.data(), w, h, m_uploaderUser);
	if (tex == 0) return nullptr;

	Glyph g;
	g.texIndex = tex;
	g.width = w;
	g.height = h;
	g.advance = advance;
	auto res = m_cache.emplace(ch, g);
	return &res.first->second;
}
