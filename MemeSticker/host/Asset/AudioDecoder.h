//============================================================
// AudioDecoder
//   音声ファイルのバイト列を、生PCMデータ＋フォーマット情報にする。
//   ファイル読み込みは呼ぶ側の責務（AssetManager/ImageDecoderと同じ分離）。
//   純粋な変換のみ（XAudio2・ファイルI/O非依存）＝GPU無し環境でテストできる。
//
//   対応：WAV（PCM）。
//   ※ mp3対応の席：フォーマット判定で分岐し、ここに mp3 デコーダを足す。
//     入口（DecodeAudio）は変えずに、内部の分岐を増やすだけで拡張できる。
//============================================================
#pragma once
#include <vector>
#include <cstdint>

// デコード済み音声。XAudio2 に渡すのに必要な最小情報を持つ。
struct DecodedAudio {
	std::vector<uint8_t> pcm;        // 生PCMデータ（そのまま再生バッファに使える）
	uint16_t formatTag = 0;          // WAVE_FORMAT_PCM(1) など
	uint16_t channels = 0;           // 1=モノ, 2=ステレオ
	uint32_t samplesPerSec = 0;      // サンプリングレート（44100など）
	uint16_t bitsPerSample = 0;      // 1サンプルのビット数（16など）
	uint16_t blockAlign = 0;         // 1フレームのバイト数（channels*bits/8）
	uint32_t avgBytesPerSec = 0;     // 1秒あたりのバイト数

	bool IsValid() const {
		return !pcm.empty() && channels > 0 && samplesPerSec > 0 && bitsPerSample > 0;
	}
};

// 4文字コードをリトルエンディアンの uint32 にする（"RIFF" 等の比較用）。
inline uint32_t FourCC(char a, char b, char c, char d) {
	return (uint32_t)(uint8_t)a
		| ((uint32_t)(uint8_t)b << 8)
		| ((uint32_t)(uint8_t)c << 16)
		| ((uint32_t)(uint8_t)d << 24);
}

// バイト列から uint32/uint16 を安全に読む（範囲外は0）。
inline uint32_t ReadU32(const std::vector<uint8_t>& b, size_t pos) {
	if (pos + 4 > b.size()) return 0;
	return (uint32_t)b[pos] | ((uint32_t)b[pos + 1] << 8)
		| ((uint32_t)b[pos + 2] << 16) | ((uint32_t)b[pos + 3] << 24);
}
inline uint16_t ReadU16(const std::vector<uint8_t>& b, size_t pos) {
	if (pos + 2 > b.size()) return 0;
	return (uint16_t)((uint32_t)b[pos] | ((uint32_t)b[pos + 1] << 8));
}

// WAV(RIFF)をパースして DecodedAudio に詰める。失敗は false（outは空）。
//   構造: "RIFF"[size]"WAVE" の後に "fmt "チャンク・"data"チャンクが続く。
//   fmt からフォーマット情報、data から生PCMを取り出す。
inline bool DecodeWav(const std::vector<uint8_t>& bytes, DecodedAudio& out) {
	out = DecodedAudio{};
	if (bytes.size() < 12) return false;

	// 先頭 "RIFF" ... "WAVE" を確認
	if (ReadU32(bytes, 0) != FourCC('R', 'I', 'F', 'F')) return false;
	if (ReadU32(bytes, 8) != FourCC('W', 'A', 'V', 'E')) return false;

	const uint32_t kFmt = FourCC('f', 'm', 't', ' ');
	const uint32_t kData = FourCC('d', 'a', 't', 'a');

	bool haveFmt = false, haveData = false;
	size_t pos = 12;   // "WAVE" の直後からチャンクが並ぶ

	// チャンクを順に走査（id[4] + size[4] + 本体[size]）
	while (pos + 8 <= bytes.size()) {
		uint32_t id = ReadU32(bytes, pos);
		uint32_t size = ReadU32(bytes, pos + 4);
		size_t body = pos + 8;
		if (body + size > bytes.size()) break;   // 壊れたチャンクは打ち切り

		if (id == kFmt) {
			// fmt チャンク：フォーマット情報
			out.formatTag = ReadU16(bytes, body + 0);
			out.channels = ReadU16(bytes, body + 2);
			out.samplesPerSec = ReadU32(bytes, body + 4);
			out.avgBytesPerSec = ReadU32(bytes, body + 8);
			out.blockAlign = ReadU16(bytes, body + 12);
			out.bitsPerSample = ReadU16(bytes, body + 14);
			haveFmt = true;
		}
		else if (id == kData) {
			// data チャンク：生PCM
			out.pcm.assign(bytes.begin() + body, bytes.begin() + body + size);
			haveData = true;
		}

		// 次のチャンクへ。サイズが奇数なら1バイトのパディングがある（RIFF仕様）
		pos = body + size + (size & 1);
	}

	return haveFmt && haveData && out.IsValid();
}

// フォーマット判定して振り分ける入口。今は WAV のみ。
//   ※ mp3対応の席：先頭バイトで mp3 を判定し DecodeMp3 に振り分ける分岐を
//     ここに足す（DecodeWav と同じく DecodedAudio を返す形にすれば、
//     管理層・再生層は一切変更不要）。
inline bool DecodeAudio(const std::vector<uint8_t>& bytes, DecodedAudio& out) {
	// WAV は "RIFF" で始まる
	if (bytes.size() >= 4 && ReadU32(bytes, 0) == FourCC('R', 'I', 'F', 'F')) {
		return DecodeWav(bytes, out);
	}
	// TODO(mp3): ここに mp3 判定と DecodeMp3(bytes, out) を足す
	//   （例: 先頭が "ID3" or 0xFFor 同期ワード → minimp3 等でデコード）
	return false;
}
