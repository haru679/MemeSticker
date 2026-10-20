//============================================================
// FontLibrary — 読み込んだフォントの一覧（基盤の文字と、DLLが読んだフォント）
//
//   FontManager は「1つのフォントファイル × 1つの大きさ」。ここはそれを番号で束ねる。
//   番号 0 は基盤の文字（Noto Sans JP 18px。main が持つ FontManager）。1 から先が読んだ物。
//
//   ・同じファイル・同じ大きさは同じ番号を返す（DLLをまたいでも使い回す）。
//   ・読んだフォントは基盤が終わるまで持つ。DLLを止めて読み直した時も同じ番号で使い回す
//     （文字の形はGPUのテクスチャにしてあり、テクスチャを捨てる窓口がまだ無いため。
//      捨てずに持ち続ければ、止めて起動し直すたびに増えることも無い）。
//   ・ファイルを読むのは Load の時。文字の形を作るのは、その文字が初めて描かれた時（FontManager）。
//   ・数には上限を置く（間違って毎フレーム違う大きさを読むDLLがあっても、増え続けないように）。
//============================================================
#pragma once
#include <cstdint>
#include "FontManager.h"
#include <memory>
#include <string>
#include <vector>

class FontLibrary
{
public:
	// hostFont：番号 0 の文字（持ち主は呼び出し側）。hostFontPath：その元のファイル（大きさ違いを読む時に使う）
	void Init(FontManager* hostFont, const std::wstring& hostFontPath, FontUploader uploader, void* user);
	void Uninit();

	// フォントを読んで番号を返す。path が空なら基盤の文字のファイルを、この大きさで読む。
	// 失敗（ファイルが無い・読めない・大きさが範囲外・数の上限）は 0。
	int Load(const std::wstring& path, int px);

	// 番号のフォント。0・知らない番号は基盤の文字
	FontManager* Get(int id) const;

	static constexpr int kMinPx = 6, kMaxPx = 128;
	static constexpr int kMaxFonts = 64;

private:
	struct Entry {
		std::wstring key;                    // 小文字にしたパス（同じ物か比べる）
		int px = 0;
		std::unique_ptr<FontManager> font;
	};
	std::vector<Entry> m_entries;            // 番号 = 添字 + 1
	FontManager* m_host = nullptr;
	std::wstring m_hostPath;
	FontUploader m_uploader = nullptr;
	void*        m_uploaderUser = nullptr;
};
