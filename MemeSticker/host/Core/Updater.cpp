#include "Updater.h"
#include "UpdateCore.h"
#include "ZipFile.h"
#include "Json.h"
#include "JsonWriter.h"
#include "PluginMeta.h"
#include <algorithm>
#include <map>

namespace fs = std::filesystem;
using namespace UpdateCore;

namespace Updater {

namespace {
	const char* kNewDir = "_update_new";
	const char* kOldDir = "_update_old";

	fs::path Under(const fs::path& root, const std::string& rel) { return root / ZipPathFromUtf8(rel); }

	// 今のファイルと zip の中の物が同じか（大きさが違えば読まずに違うと分かる）
	bool SameAsLocal(const fs::path& local, uint64_t size, uint32_t crc) {
		std::error_code ec;
		if (!fs::is_regular_file(local, ec)) return false;
		if (fs::file_size(local, ec) != size || ec) return false;
		uint32_t c = 0;
		return ZipFileCrc(local, c) && c == crc;
	}

	const Installed::Plugin* FindByName(const Installed& now, const std::string& name) {
		for (const Installed::Plugin& p : now.plugins) if (p.name == name) return &p;
		return nullptr;
	}
	const Installed::Plugin* FindByFolder(const Installed& now, const std::string& folder) {
		for (const Installed::Plugin& p : now.plugins) if (Lower(p.folder) == Lower(folder)) return &p;
		return nullptr;
	}

	struct PluginJson { std::string name, version, displayName; std::vector<std::string> contentTags; };
	bool ReadPluginJson(ZipReader& z, unsigned index, PluginJson& out) {
		std::string text;
		if (!z.ReadText(index, text)) return false;
		Json j;
		j.Parse(text);
		out.name = j.GetString("name");
		out.version = j.GetString("version");
		out.displayName = j.GetString("displayName", out.name);
		out.contentTags = PluginMeta::ReadTags(j);
		return !out.name.empty();
	}
}

std::vector<std::string> Analysis::ChangedFolders() const
{
	std::vector<std::string> out;
	for (const File& f : files) {
		const std::string folder = PluginFolderOf(f.target);
		if (folder.empty()) continue;
		bool seen = false;
		for (const std::string& o : out) if (Lower(o) == Lower(folder)) seen = true;
		if (!seen) out.push_back(folder);
	}
	return out;
}

//------------------------------------------------------------
// 更新：調べる
//------------------------------------------------------------
Analysis Analyze(const fs::path& zip, const fs::path& exeDir, const Installed& now)
{
	Analysis a;
	a.zip = zip;
	a.zipName = ZipUtf8FromPath(zip.filename());
	a.oldVersion = now.hostVersion;

	ZipReader z;
	if (!z.Open(zip)) { a.error = "zip を開けませんでした"; return a; }

	// 名前をそろえる。外へ出る名前が1つでもあれば、壊れているか危ない物として断る
	std::vector<std::string> names;
	std::vector<const ZipReader::Entry*> files;
	for (const ZipReader::Entry& e : z.Entries()) {
		std::string n;
		if (!Normalize(e.name, n)) { a.error = "zip の中に、置けない名前があります（" + e.name + "）"; return a; }
		if (e.dir) continue;
		names.push_back(n);
		files.push_back(&e);
	}

	const Root root = FindRoot(names);
	if (root.kind == kNone) { a.error = "MemeSticker の更新ではありません（release.json も plugin.json もありません）"; return a; }
	a.full = root.kind == kFull;

	std::string singleFolder;
	if (a.full) {
		std::string text;
		Release rel;
		for (size_t i = 0; i < names.size(); ++i)
			if (Lower(names[i]) == Lower(root.prefix + "release.json")) z.ReadText(files[i]->index, text);
		if (!ParseRelease(text, rel)) { a.error = "release.json が読めません（MemeSticker の物ではないか、壊れています）"; return a; }
		a.newVersion = rel.version;
		a.older = CompareVersion(a.newVersion, a.oldVersion) < 0;
		a.majorDiffers = MajorOf(a.newVersion) != MajorOf(a.oldVersion);
	}
	else {
		// プラグイン1つ：入っていればそのフォルダへ、無ければ name のフォルダへ
		PluginJson pj;
		for (size_t i = 0; i < names.size(); ++i)
			if (Lower(names[i]) == Lower(root.prefix + "plugin.json")) ReadPluginJson(z, files[i]->index, pj);
		if (pj.name.empty()) { a.error = "plugin.json に name がありません"; return a; }
		const Installed::Plugin* cur = FindByName(now, pj.name);
		singleFolder = cur ? cur->folder : pj.name;
		if (!SafeFolderName(singleFolder)) { a.error = "プラグインの name がフォルダ名に使えません（" + pj.name + "）"; return a; }
	}

	// 中身を比べて、違う物だけを選ぶ
	for (size_t i = 0; i < names.size(); ++i) {
		const std::string& n = names[i];
		if (n.size() <= root.prefix.size() || Lower(n.substr(0, root.prefix.size())) != Lower(root.prefix)) continue;
		const std::string rel = n.substr(root.prefix.size());
		const std::string target = a.full ? rel : "plugins/" + singleFolder + "/" + rel;
		if (IsProtected(target)) continue;
		const ZipReader::Entry& e = *files[i];
		if (SameAsLocal(Under(exeDir, target), e.size, e.crc)) continue;
		a.files.push_back({ e.index, target, e.size });
		a.bytes += e.size;
		if (PluginFolderOf(target).empty()) a.hostChanged = true;
	}
	a.hostVersionNotRaised = a.full && a.hostChanged && a.newVersion == a.oldVersion;

	// プラグインの行：zip に入っている plugin.json ごと
	const std::vector<std::string> changed = a.ChangedFolders();
	auto isChanged = [&](const std::string& folder) {
		for (const std::string& c : changed) if (Lower(c) == Lower(folder)) return true;
		return false;
	};
	for (size_t i = 0; i < names.size(); ++i) {
		const std::string& n = names[i];
		if (Lower(n.substr(0, std::min(n.size(), root.prefix.size()))) != Lower(root.prefix)) continue;
		const std::string rel = n.substr(root.prefix.size());
		std::string folder;
		if (a.full) {
			// plugins/<folder>/plugin.json だけ
			const std::string f = PluginFolderOf(rel);
			if (f.empty() || Lower(rel) != Lower("plugins/" + f + "/plugin.json")) continue;
			folder = f;
		}
		else {
			if (Lower(rel) != "plugin.json") continue;
			folder = singleFolder;
		}
		PluginJson pj;
		if (!ReadPluginJson(z, files[i]->index, pj)) continue;
		PluginRow row;
		row.folder = folder;
		row.name = pj.name;
		row.displayName = pj.displayName;
		row.newVersion = pj.version;
		row.contentTags = pj.contentTags;
		const Installed::Plugin* cur = FindByName(now, pj.name);
		if (!cur) cur = FindByFolder(now, folder);
		if (cur) {
			row.oldVersion = cur->version;
			row.displayName = cur->displayName.empty() ? row.displayName : cur->displayName;
			row.state = isChanged(folder) ? PluginRow::kChanged : PluginRow::kSame;
			row.versionNotRaised = row.state == PluginRow::kChanged && row.oldVersion == row.newVersion;
		}
		else row.state = PluginRow::kAdded;
		a.plugins.push_back(row);
	}
	std::stable_sort(a.plugins.begin(), a.plugins.end(), [](const PluginRow& x, const PluginRow& y) {
		const bool cx = x.state != PluginRow::kSame, cy = y.state != PluginRow::kSame;
		if (cx != cy) return cx;
		return Lower(x.displayName) < Lower(y.displayName);
	});

	a.ok = true;
	return a;
}

//------------------------------------------------------------
// 更新：出す・入れ替える
//------------------------------------------------------------
bool Stage(const Analysis& a, const fs::path& exeDir, Progress* progress, std::string& error)
{
	const fs::path newRoot = exeDir / kNewDir;
	std::error_code ec;
	fs::remove_all(newRoot, ec);
	ZipReader z;
	if (!z.Open(a.zip)) { error = "zip を開けませんでした（動かしたか消しましたか？）"; return false; }
	if (progress) { progress->done = 0; progress->total = (int)a.files.size(); }
	for (const Analysis::File& f : a.files) {
		if (!z.ExtractTo(f.index, Under(newRoot, f.target))) {
			error = "zip から出せませんでした（" + f.target + "）";
			fs::remove_all(newRoot, ec);
			return false;
		}
		if (progress) ++progress->done;
	}
	return true;
}

bool Swap(const Analysis& a, const fs::path& exeDir, std::string& error)
{
	const fs::path newRoot = exeDir / kNewDir;
	std::error_code ec;
	// 前の更新の古い物を置く所。消せずに残っていても重ならないよう、番号を変える
	fs::path oldRoot = exeDir / kOldDir;
	fs::remove_all(oldRoot, ec);
	for (int n = 2; fs::exists(oldRoot, ec); ++n) oldRoot = exeDir / (std::string(kOldDir) + "/" + std::to_string(n));

	struct Done { fs::path target, staged, old; bool movedOld = false, placedNew = false; };
	std::vector<Done> done;
	auto rollback = [&]() {
		for (auto it = done.rbegin(); it != done.rend(); ++it) {
			std::error_code e;
			if (it->placedNew) fs::rename(it->target, it->staged, e);
			if (it->movedOld) fs::rename(it->old, it->target, e);
		}
	};

	for (const Analysis::File& f : a.files) {
		Done d;
		d.target = Under(exeDir, f.target);
		d.staged = Under(newRoot, f.target);
		d.old = Under(oldRoot, f.target);
		if (!fs::is_regular_file(d.staged, ec)) { error = "出した物が見つかりません（" + f.target + "）"; rollback(); return false; }
		if (fs::exists(d.target, ec)) {
			fs::create_directories(d.old.parent_path(), ec);
			fs::rename(d.target, d.old, ec);
			if (ec) { error = "今の物をどけられませんでした（" + f.target + "）"; rollback(); return false; }
			d.movedOld = true;
		}
		fs::create_directories(d.target.parent_path(), ec);
		fs::rename(d.staged, d.target, ec);
		if (ec) { done.push_back(d); error = "新しい物を置けませんでした（" + f.target + "）"; rollback(); return false; }
		d.placedNew = true;
		done.push_back(d);
	}
	fs::remove_all(newRoot, ec);
	return true;
}

void CleanupLeftovers(const fs::path& exeDir)
{
	std::error_code ec;
	fs::remove_all(exeDir / kOldDir, ec);
	fs::remove_all(exeDir / kNewDir, ec);
}

//------------------------------------------------------------
// 引き継ぎ
//------------------------------------------------------------
bool Export(const fs::path& userDir, const fs::path& zip, const std::string& appVersion,
	const std::string& created, Progress* progress, std::string& error)
{
	std::error_code ec;
	std::vector<fs::path> list;
	if (fs::is_directory(userDir, ec)) {
		for (fs::recursive_directory_iterator it(userDir, fs::directory_options::skip_permission_denied, ec), end;
			!ec && it != end; it.increment(ec)) {
			if (it->is_regular_file(ec)) list.push_back(it->path());
		}
	}
	if (progress) { progress->done = 0; progress->total = (int)list.size(); }

	// 途中で失敗した zip を残さないよう、別の名前に書いてから付け替える
	fs::path tmp = zip;
	tmp += ".tmp";
	ZipWriter w;
	if (!w.Create(tmp)) { error = "書き出す所に書けません"; return false; }
	JsonWriter j;
	j.BeginObject();
	j.Str("app", "MemeSticker");
	j.Str("kind", "user");
	j.Str("version", appVersion);
	j.Str("created", created);
	j.EndObject();
	bool ok = w.AddText("transfer.json", j.Result());
	for (const fs::path& p : list) {
		if (!ok) break;
		// zip の中は '/' 区切り（generic）の UTF-8
		const std::u8string g = fs::relative(p, userDir, ec).generic_u8string();
		const std::string rel(reinterpret_cast<const char*>(g.data()), g.size());
		ok = !ec && w.AddFile("user/" + rel, p);
		if (!ok) error = "zip に入れられませんでした（" + rel + "）";
		if (progress) ++progress->done;
	}
	if (ok && !w.Finish()) { ok = false; error = "zip を書き終えられませんでした"; }
	if (!ok) {
		w.Abort();
		if (error.empty()) error = "書き出せませんでした";
		fs::remove(tmp, ec);
		return false;
	}
	fs::rename(tmp, zip, ec);
	if (ec) { error = "書き出した物を置けませんでした（同じ名前のファイルが開いていませんか？）"; fs::remove(tmp, ec); return false; }
	return true;
}

TransferAnalysis AnalyzeTransfer(const fs::path& zip, const Installed& now)
{
	TransferAnalysis a;
	a.zip = zip;
	a.zipName = ZipUtf8FromPath(zip.filename());
	ZipReader z;
	if (!z.Open(zip)) { a.error = "zip を開けませんでした"; return a; }

	std::map<std::string, uint64_t> bytes;
	bool hasHeader = false;
	for (const ZipReader::Entry& e : z.Entries()) {
		std::string n;
		if (!Normalize(e.name, n)) { a.error = "zip の中に、置けない名前があります（" + e.name + "）"; return a; }
		if (e.dir) continue;
		if (n == "transfer.json") {
			std::string text;
			Json j;
			if (z.ReadText(e.index, text)) j.Parse(text);
			hasHeader = j.GetString("app") == "MemeSticker" && j.GetString("kind") == "user";
			a.version = j.GetString("version");
			a.created = j.GetString("created");
			continue;
		}
		const std::string owner = TransferOwnerOf(n);
		if (owner.empty() || !SafeFolderName(owner)) continue;
		bytes[owner] += e.size;
	}
	if (!hasHeader) { a.error = "引き継ぎのファイルではありません（設定の「書き出す」で作った zip を選んでください）"; return a; }

	auto it = bytes.find("_host");
	if (it != bytes.end()) a.owners.push_back({ "_host", "基盤の設定（キー・設定・位置）", it->second, true });
	std::vector<OwnerRow> rest;
	for (const auto& [owner, size] : bytes) {
		if (owner == "_host") continue;
		const Installed::Plugin* p = FindByName(now, owner);
		rest.push_back({ owner, p && !p->displayName.empty() ? p->displayName : owner, size, p != nullptr });
	}
	std::stable_sort(rest.begin(), rest.end(), [](const OwnerRow& x, const OwnerRow& y) {
		if (x.installed != y.installed) return x.installed;
		return Lower(x.label) < Lower(y.label);
	});
	a.owners.insert(a.owners.end(), rest.begin(), rest.end());
	a.ok = true;
	return a;
}

bool Import(const TransferAnalysis& a, const std::set<std::string>& owners, const fs::path& userDir,
	const fs::path& backupZip, const std::string& appVersion, const std::string& created,
	Progress* progress, std::string& error)
{
	std::error_code ec;
	// 先に今の物を残す（戻せるように）。残せなければ何も触らない
	if (fs::is_directory(userDir, ec)) {
		if (!Export(userDir, backupZip, appVersion, created, nullptr, error)) {
			error = "今の物を backup に残せなかったので、読み込みをやめました（" + error + "）";
			return false;
		}
	}

	ZipReader z;
	if (!z.Open(a.zip)) { error = "zip を開けませんでした（動かしたか消しましたか？）"; return false; }

	for (const std::string& o : owners) {
		if (!SafeFolderName(o)) continue;
		fs::remove_all(Under(userDir, "config/" + o), ec);
		fs::remove_all(Under(userDir, "data/" + o), ec);
	}

	std::vector<std::pair<unsigned, std::string>> todo;
	for (const ZipReader::Entry& e : z.Entries()) {
		std::string n;
		if (e.dir || !Normalize(e.name, n)) continue;
		const std::string owner = TransferOwnerOf(n);
		if (owner.empty() || !owners.count(owner)) continue;
		todo.push_back({ e.index, n.substr(n.find('/') + 1) });   // user/ を外す
	}
	if (progress) { progress->done = 0; progress->total = (int)todo.size(); }
	for (const auto& [index, rel] : todo) {
		if (!z.ExtractTo(index, Under(userDir, rel))) {
			error = "zip から出せませんでした（" + rel + "）。前の物は " + ZipUtf8FromPath(backupZip.filename()) + " に残っています";
			return false;
		}
		if (progress) ++progress->done;
	}
	return true;
}

}
