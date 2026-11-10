#include "ZipFile.h"
#include "miniz.h"
#include <cstring>

namespace fs = std::filesystem;

fs::path ZipPathFromUtf8(const std::string& utf8)
{
	return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

std::string ZipUtf8FromPath(const fs::path& p)
{
	const std::u8string s = p.u8string();
	return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}

FILE* ZipOpenFile(const fs::path& p, bool write)
{
	FILE* f = nullptr;
#ifdef _WIN32
	if (_wfopen_s(&f, p.c_str(), write ? L"wb" : L"rb") != 0) return nullptr;
#else
	f = std::fopen(p.c_str(), write ? "wb" : "rb");
#endif
	return f;
}

bool ZipFileCrc(const fs::path& p, uint32_t& crc)
{
	FILE* f = ZipOpenFile(p, false);
	if (!f) return false;
	mz_ulong c = mz_crc32(0, nullptr, 0);
	unsigned char buf[64 * 1024];
	size_t n = 0;
	while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) c = mz_crc32(c, buf, n);
	const bool ok = !std::ferror(f);
	std::fclose(f);
	crc = (uint32_t)c;
	return ok;
}

//------------------------------------------------------------
// 読む
//------------------------------------------------------------
bool ZipReader::Open(const fs::path& zip)
{
	Close();
	std::error_code ec;
	const uint64_t size = fs::file_size(zip, ec);
	if (ec) return false;
	m_file = ZipOpenFile(zip, false);
	if (!m_file) return false;
	mz_zip_archive* z = new mz_zip_archive;
	std::memset(z, 0, sizeof(*z));
	if (!mz_zip_reader_init_cfile(z, m_file, size, 0)) {
		delete z;
		Close();
		return false;
	}
	m_zip = z;
	const mz_uint n = mz_zip_reader_get_num_files(z);
	m_entries.reserve(n);
	for (mz_uint i = 0; i < n; ++i) {
		mz_zip_archive_file_stat st;
		if (!mz_zip_reader_file_stat(z, i, &st)) continue;
		Entry e;
		e.index = i;
		e.name = st.m_filename;
		e.size = st.m_uncomp_size;
		e.crc = st.m_crc32;
		e.dir = st.m_is_directory != 0;
		m_entries.push_back(std::move(e));
	}
	return true;
}

void ZipReader::Close()
{
	if (m_zip) {
		mz_zip_reader_end((mz_zip_archive*)m_zip);
		delete (mz_zip_archive*)m_zip;
		m_zip = nullptr;
	}
	if (m_file) { std::fclose(m_file); m_file = nullptr; }
	m_entries.clear();
}

bool ZipReader::ReadText(unsigned index, std::string& out, size_t limit)
{
	if (!m_zip) return false;
	for (const Entry& e : m_entries)
		if (e.index == index && e.size > limit) return false;
	size_t size = 0;
	void* p = mz_zip_reader_extract_to_heap((mz_zip_archive*)m_zip, index, &size, 0);
	if (!p) return false;
	out.assign((const char*)p, size);
	mz_free(p);
	return true;
}

bool ZipReader::ExtractTo(unsigned index, const fs::path& dst)
{
	if (!m_zip) return false;
	std::error_code ec;
	fs::create_directories(dst.parent_path(), ec);
	FILE* f = ZipOpenFile(dst, true);
	if (!f) return false;
	const bool ok = mz_zip_reader_extract_to_cfile((mz_zip_archive*)m_zip, index, f, 0) != 0;
	const bool closed = std::fclose(f) == 0;
	if (!ok || !closed) { fs::remove(dst, ec); return false; }
	return true;
}

//------------------------------------------------------------
// 作る
//------------------------------------------------------------
bool ZipWriter::Create(const fs::path& zip)
{
	Abort();
	std::error_code ec;
	fs::create_directories(zip.parent_path(), ec);
	m_file = ZipOpenFile(zip, true);
	if (!m_file) return false;
	mz_zip_archive* z = new mz_zip_archive;
	std::memset(z, 0, sizeof(*z));
	if (!mz_zip_writer_init_cfile(z, m_file, 0)) {
		delete z;
		std::fclose(m_file);
		m_file = nullptr;
		return false;
	}
	m_zip = z;
	return true;
}

bool ZipWriter::AddFile(const std::string& name, const fs::path& src)
{
	if (!m_zip) return false;
	std::error_code ec;
	const uint64_t size = fs::file_size(src, ec);
	if (ec) return false;
	FILE* f = ZipOpenFile(src, false);
	if (!f) return false;
	const bool ok = mz_zip_writer_add_cfile((mz_zip_archive*)m_zip, name.c_str(), f, size, nullptr,
		nullptr, 0, MZ_DEFAULT_LEVEL, nullptr, 0, nullptr, 0) != 0;
	std::fclose(f);
	return ok;
}

bool ZipWriter::AddText(const std::string& name, const std::string& text)
{
	if (!m_zip) return false;
	return mz_zip_writer_add_mem((mz_zip_archive*)m_zip, name.c_str(), text.data(), text.size(), MZ_DEFAULT_LEVEL) != 0;
}

bool ZipWriter::Finish()
{
	if (!m_zip) return false;
	mz_zip_archive* z = (mz_zip_archive*)m_zip;
	const bool ok = mz_zip_writer_finalize_archive(z) != 0;
	mz_zip_writer_end(z);
	delete z;
	m_zip = nullptr;
	const bool closed = std::fclose(m_file) == 0;
	m_file = nullptr;
	return ok && closed;
}

void ZipWriter::Abort()
{
	if (m_zip) {
		mz_zip_writer_end((mz_zip_archive*)m_zip);
		delete (mz_zip_archive*)m_zip;
		m_zip = nullptr;
	}
	if (m_file) { std::fclose(m_file); m_file = nullptr; }
}
