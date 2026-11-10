//============================================================
// ZipFile — zip を読む・作る（miniz を包む）
//
//   更新（新しい版の zip を開く）と引き継ぎ（user\ を zip に書き出す・読み込む）で使う。
//   ファイルは FILE* で少しずつ読み書きする（丸ごと読むと、大きい GIF の入った引き継ぎで
//   メモリを食うため）。パスは std::filesystem::path で受け、Windows では wide で開く
//  （日本語の名前のフォルダでも開けるように）。
//   zip の中の名前は UTF-8（'/' 区切り）のまま扱う。
//============================================================
#pragma once
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

// UTF-8 の文字列 ⇔ パス。Windows の path::string() は ANSI に変えてしまうので、必ずこれを通す
std::filesystem::path ZipPathFromUtf8(const std::string& utf8);
std::string ZipUtf8FromPath(const std::filesystem::path& p);

// ファイルを開く（Windows は wide で）。write=true なら書き出し用に作り直す
FILE* ZipOpenFile(const std::filesystem::path& p, bool write);

// ファイルの CRC32（zip の中の値と比べるため。同じ方式）。読めなければ false
bool ZipFileCrc(const std::filesystem::path& p, uint32_t& crc);

class ZipReader
{
public:
	struct Entry {
		unsigned    index = 0;
		std::string name;      // zip の中の名前（UTF-8・'/' 区切り）
		uint64_t    size = 0;  // 展開した大きさ
		uint32_t    crc = 0;
		bool        dir = false;
	};

	ZipReader() = default;
	~ZipReader() { Close(); }
	ZipReader(const ZipReader&) = delete;
	ZipReader& operator=(const ZipReader&) = delete;

	bool Open(const std::filesystem::path& zip);
	void Close();
	const std::vector<Entry>& Entries() const { return m_entries; }

	// 小さいファイル（release.json など）を文字列で読む。limit より大きい物は読まない
	bool ReadText(unsigned index, std::string& out, size_t limit = 1u << 20);
	// ファイルに書き出す（フォルダは作る）
	bool ExtractTo(unsigned index, const std::filesystem::path& dst);

private:
	void* m_zip = nullptr;    // mz_zip_archive
	FILE* m_file = nullptr;
	std::vector<Entry> m_entries;
};

class ZipWriter
{
public:
	ZipWriter() = default;
	~ZipWriter() { Abort(); }
	ZipWriter(const ZipWriter&) = delete;
	ZipWriter& operator=(const ZipWriter&) = delete;

	bool Create(const std::filesystem::path& zip);
	bool AddFile(const std::string& name, const std::filesystem::path& src);
	bool AddText(const std::string& name, const std::string& text);
	// 書き終える。false なら壊れた zip が残るので、呼ぶ側で消す
	bool Finish();
	void Abort();

private:
	void* m_zip = nullptr;
	FILE* m_file = nullptr;
};
