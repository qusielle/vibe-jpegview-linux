#include "bitmap_font.h"
#include "bitmap_font_data.h"

#include <algorithm>
#include <iterator>
#include <limits>

namespace jpegview_linux {
namespace {

constexpr unsigned char kFirstCharacter = 32;
constexpr unsigned char kLastCharacter = 126;
constexpr unsigned char kFallbackCharacter = '?';

} // namespace

const BitmapFontFace& TerminusBitmapFont(int pixelSize) {
	const BitmapFontFace* first = std::begin(kEmbeddedBitmapFontFaces);
	const BitmapFontFace* last = std::end(kEmbeddedBitmapFontFaces);
	const auto found = std::lower_bound(first, last, pixelSize,
		[](const BitmapFontFace& face, int wantedSize) {
			return face.pixelSize < wantedSize;
		});
	if (found == last) return last[-1];
	if (found == first) return *first;
	const BitmapFontFace& smaller = found[-1];
	const BitmapFontFace& larger = *found;
	return pixelSize - smaller.pixelSize < larger.pixelSize - pixelSize ? smaller : larger;
}

const BitmapFontFace* TerminusBitmapFontAtIndex(std::size_t index) {
	const std::size_t count = TerminusBitmapFontCount();
	return index < count ? &kEmbeddedBitmapFontFaces[index] : nullptr;
}

std::size_t TerminusBitmapFontCount() {
	return sizeof(kEmbeddedBitmapFontFaces) / sizeof(kEmbeddedBitmapFontFaces[0]);
}

const BitmapFontGlyph& TerminusBitmapGlyph(unsigned char character, int pixelSize) {
	const unsigned char available = character >= kFirstCharacter && character <= kLastCharacter ?
		character : kFallbackCharacter;
	return TerminusBitmapFont(pixelSize).glyphs[available - kFirstCharacter];
}

const std::uint8_t* TerminusBitmapGlyphPixels(const BitmapFontGlyph& glyph, int pixelSize) {
	return TerminusBitmapFont(pixelSize).pixels + glyph.pixelOffset;
}

BitmapGlyphInkBounds TerminusBitmapGlyphInkBounds(unsigned char character, int pixelSize) {
	const BitmapFontGlyph& glyph = TerminusBitmapGlyph(character, pixelSize);
	const std::uint8_t* pixels = TerminusBitmapGlyphPixels(glyph, pixelSize);
	int left = glyph.width;
	int right = -1;
	for (int row = 0; row < glyph.height; ++row) {
		for (int column = 0; column < glyph.width; ++column) {
			if (pixels[row * glyph.width + column] == 0) continue;
			left = std::min(left, column);
			right = std::max(right, column);
		}
	}
	if (right < left) return {};
	return {glyph.bearingLeft + left, right - left + 1};
}

bool TerminusBitmapCanRender(std::string_view text) {
	return std::all_of(text.begin(), text.end(), [](unsigned char character) {
		return character >= kFirstCharacter && character <= kLastCharacter;
	});
}

int TerminusBitmapTextWidth(std::string_view text, int pixelSize, int scale) {
	if (text.empty() || scale <= 0) return 0;
	const unsigned int advance = TerminusBitmapFont(pixelSize).glyphs[0].advance;
	const std::size_t limit = std::numeric_limits<int>::max();
	if (text.size() > limit / scale / advance) return std::numeric_limits<int>::max();
	return static_cast<int>(text.size() * advance * scale);
}

} // namespace jpegview_linux
