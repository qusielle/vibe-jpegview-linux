#include "../JPEGView/JXLWrapper.h"
#include "../JPEGView/ICCProfileTransform.h"

#include <algorithm>
#include <cassert>
#include <cstdlib>

// Exercise the pixel conversion path without depending on the Windows settings singleton.
void* ICCProfileTransform::CreateTransform(const void*, unsigned int, PixelFormat) { return nullptr; }
bool ICCProfileTransform::DoTransform(void*, const void*, void*, unsigned int, unsigned int, unsigned int) {
	return false;
}
void ICCProfileTransform::DeleteTransform(void*) {}

namespace {
// Generated with libjxl 0.7.0's lossless RGB encoder. Both images are 1x1 sRGB.
// The still is red. The animation displays red for 100 ms, then blue for 200 ms.
const uint8_t still[] = {
	0xff, 0x0a, 0x00, 0x10, 0x10, 0x09, 0x08, 0x02, 0x01, 0x00, 0x2c, 0x00,
	0x4b, 0x18, 0x8b, 0x15, 0xc2, 0x49, 0x41, 0x1e, 0x40, 0xa4, 0x3f
};
const uint8_t animation[] = {
	0xff, 0x0a, 0x00, 0x10, 0x41, 0x13, 0x00, 0x88, 0x09, 0x08, 0x02, 0x01,
	0x00, 0x2c, 0x00, 0x4b, 0x18, 0x8b, 0x15, 0xc2, 0x49, 0x41, 0x1e, 0x40,
	0xa4, 0x3f, 0x08, 0x02, 0x0a, 0x04, 0x00, 0x2c, 0x00, 0x4b, 0x18, 0x8b,
	0x15, 0xc2, 0x49, 0x41, 0x1e, 0x40, 0xd4, 0x1f
};

void CheckRead(const uint8_t* bytes, int size, bool success, bool animated = false, int duration = 0) {
	std::unique_ptr<uint8_t[]> input;
	if (bytes) {
		input.reset(new uint8_t[size]);
		std::copy_n(bytes, size, input.get());
	}
	int width, height, channels, count, delay;
	bool hasAnimation, outOfMemory;
	void* exif;
	std::unique_ptr<uint8_t[]> pixels(static_cast<uint8_t*>(JxlReader::ReadImage(
		width, height, channels, hasAnimation, count, delay, exif, outOfMemory, std::move(input), size)));
	assert(!outOfMemory && !exif && bool(pixels) == success);
	if (success) {
		assert(width == 1 && height == 1 && channels == 4 && hasAnimation == animated);
		assert(!animated || delay == duration);
		const bool blue = duration == 200;
		assert(pixels[0] == (blue ? 255 : 0) && pixels[1] == 0 &&
			pixels[2] == (blue ? 0 : 255) && pixels[3] == 255);
	}
}
}

int main() {
	CheckRead(still, sizeof(still), true);
	CheckRead(nullptr, 0, false);
	CheckRead(animation, sizeof(animation), true, true, 100);
	CheckRead(nullptr, 0, true, true, 200);
	CheckRead(nullptr, 0, true, true, 100);
	JxlReader::DeleteCache();
	CheckRead(nullptr, 0, false);
	CheckRead(still, 0, false);
	CheckRead(still, sizeof(still), true);
}
