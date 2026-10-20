//============================================================
// FontManager
//   文字を「テクスチャ化した画像」として扱えるようにする。
//   DirectWrite（フォント）+ Direct2D（描画）+ WIC（ビットマップ）で
//   1文字ずつグリフをRGBAピクセルに変換し、既存のテクスチャ経路
//   （Renderer::CreateTextureArray）でGPUテクスチャにしてキャッシュする。
//   描画は今の画像描画経路と同じ（文字＝1枚のテクスチャ）。
//
//   ・多言語対応：フォントを差し替えれば任意の言語（まずは Noto Sans JP）。
//     DLLが読むフォントも同じ作り（1ファイル×1つの大きさ）で、FontLibrary が番号で束ねる。
//   ・日本語は字数が多いので、使う文字だけ都度ピクセル化してキャッシュする
//     （全字テクスチャ化はしない）。
//   ・DirectWrite/D2D/WIC 依存のため Windows 専用。
//============================================================
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <unordered_map>

using Microsoft::WRL::ComPtr;

// GPUへアップロードする関数を注入（Rendererに依存させない＝AssetManagerと同じ思想）。
//   引数：RGBAピクセル・幅・高さ → 戻り値：テクスチャ番号（0=失敗）
using FontUploader = int(*)(const uint8_t* rgba, int width, int height, void* user);

// 1文字のキャッシュ情報。テクスチャ番号と、字送り・描画サイズを持つ。
struct Glyph {
	int texIndex = 0;    // GPUテクスチャ番号（既存の描画経路で使う）
	int width = 0;       // ビットマップ幅（px）
	int height = 0;      // ビットマップ高さ（px）
	int advance = 0;     // 次の文字までの横送り（px）
};

class FontManager
{
public:
	// フォントを読み込んで初期化する。fontPath は .ttf/.otf のパス（Noto Sans JP）。
	// pxSize は生成するグリフの高さ（px）。uploader/user はGPUアップロード注入。
	bool Init(const std::wstring& fontPath, float pxSize, FontUploader uploader, void* user);
	void Uninit();

	// 1文字（UTF-16コードポイント）のグリフを取得する。未キャッシュなら生成する。
	// 生成はDirectWrite+D2Dで行い、RGBAにしてuploaderでテクスチャ化しキャッシュ。
	const Glyph* GetGlyph(wchar_t ch);

	float PixelSize() const { return m_pxSize; }

	// 1行の高さ（px）。グリフのビットマップはこの高さで作られるので、
	// UI側が文字を縦中央に置く時の基準になる。未生成なら pxSize で概算。
	int LineHeight() const { return m_lineHeight > 0 ? m_lineHeight : (int)m_pxSize; }

	// 文字列の幅（px）。グリフの送り幅を足して求める。
	// UI側が「枠に収まるか」を判断するのに使う（収まらなければ見切る）。
	int MeasureWidth(const wchar_t* text);

private:
	// 1文字をD2D+WICでRGBAビットマップに描く。成功で pixels/w/h/advance を埋める。
	bool RasterizeGlyph(wchar_t ch, std::vector<uint8_t>& pixels, int& w, int& h, int& advance);

	ComPtr<ID2D1Factory>        m_d2dFactory;
	ComPtr<IDWriteFactory5>     m_dwrite;        // 5: InMemoryFontFileLoader を持つ版
	ComPtr<IWICImagingFactory>  m_wic;
	ComPtr<IDWriteFontCollection1> m_fontColl;   // .ttfから作る自前コレクション
	ComPtr<IDWriteInMemoryFontFileLoader> m_memLoader;   // ファクトリに登録した読み手（Uninit で外す）
	ComPtr<IDWriteTextFormat>   m_textFormat;    // フォント＋サイズの指定

	float        m_pxSize = 24.0f;
	int          m_lineHeight = 0;   // 最初のグリフ生成時に確定する実測の行高
	FontUploader m_uploader = nullptr;
	void*        m_uploaderUser = nullptr;
	bool         m_comInited = false;

	std::unordered_map<wchar_t, Glyph> m_cache;   // 文字→グリフ（都度生成・再利用）
};
