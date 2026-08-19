#include "ImageDecoder.h"
#include "stb_image.h"

bool DecodeImage(const uint8_t* data, size_t size, DecodedImage& outImage)
{
	// 失敗時は空で返る
	outImage = DecodedImage{};
	if (!data || size == 0) return false;

	// stbでデコード。第4引数4=常にRGBA8で受け取る
	int w = 0, h = 0, bpp = 0;
	unsigned char* pixels = stbi_load_from_memory(data, (int)size, &w, &h, &bpp, 4);
	if (!pixels) return false;
	if (w <= 0 || h <= 0) { stbi_image_free(pixels); return false; }

	// 自前vectorへコピー（stbのバッファは即解放）
	outImage.width = w;
	outImage.height = h;
	outImage.pixels.assign(pixels, pixels + (size_t)w * h * 4);
	stbi_image_free(pixels);
	return true;
}
