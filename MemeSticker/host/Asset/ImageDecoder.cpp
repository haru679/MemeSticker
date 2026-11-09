#include "ImageDecoder.h"
#include "stb_image.h"

// GIFヘッダか判定（先頭が "GIF8"）
static bool IsGif(const uint8_t* data, size_t size)
{
	return size > 4 && data[0] == 'G' && data[1] == 'I' && data[2] == 'F' && data[3] == '8';
}

bool DecodeImage(const uint8_t* data, size_t size, DecodedImage& outImage)
{
	// 失敗時は空で返る
	outImage = DecodedImage{};
	if (!data || size == 0) return false;

	int w = 0, h = 0, bpp = 0;

	if (IsGif(data, size)) {
		// GIF：全コマ＋各コマ遅延を一括デコード（第4引数4=RGBA8）
		int frames = 0;
		int* delays = nullptr;
		unsigned char* pixels =
			stbi_load_gif_from_memory(data, (int)size, &delays, &w, &h, &frames, &bpp, 4);
		if (!pixels) return false;
		if (w <= 0 || h <= 0 || frames <= 0) { stbi_image_free(pixels); if (delays) stbi_image_free(delays); return false; }

		outImage.width = w;
		outImage.height = h;
		outImage.frameCount = frames;
		outImage.pixels.assign(pixels, pixels + (size_t)w * h * 4 * frames);
		if (delays) {
			outImage.frameDelaysMs.assign(delays, delays + frames);
			stbi_image_free(delays);
		}
		stbi_image_free(pixels);
		return true;
	}

	// 静止画：1コマとしてデコード
	unsigned char* pixels = stbi_load_from_memory(data, (int)size, &w, &h, &bpp, 4);
	if (!pixels) return false;
	if (w <= 0 || h <= 0) { stbi_image_free(pixels); return false; }

	outImage.width = w;
	outImage.height = h;
	outImage.frameCount = 1;
	outImage.pixels.assign(pixels, pixels + (size_t)w * h * 4);
	stbi_image_free(pixels);
	return true;
}

void PremultiplyAlpha(DecodedImage& image)
{
	if (image.premultiplied) return;
	uint8_t* p = image.pixels.data();
	const size_t n = image.pixels.size();
	for (size_t i = 0; i + 3 < n; i += 4) {
		const float a = p[i + 3] / 255.0f;
		p[i + 0] = (uint8_t)(p[i + 0] * a);
		p[i + 1] = (uint8_t)(p[i + 1] * a);
		p[i + 2] = (uint8_t)(p[i + 2] * a);
	}
	image.premultiplied = true;
}
