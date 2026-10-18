#pragma once

#include <cstdint>
#include <cstddef>
#include <string_view>

namespace jpegview_linux {

struct BitmapFontGlyph {
	std::uint16_t pixelOffset = 0;
	std::uint8_t width = 0;
	std::uint8_t height = 0;
	std::int8_t bearingLeft = 0;
	std::int8_t bearingTop = 0;
	std::uint8_t advance = 0;
};

struct BitmapGlyphInkBounds {
	int left = 0;
	int width = 0;
};

struct BitmapFontFace {
	int pixelSize = 0;
	int ascent = 0;
	int lineHeight = 0;
	const BitmapFontGlyph* glyphs = nullptr;
	const std::uint8_t* pixels = nullptr;
	std::size_t pixelCount = 0;
};

const BitmapFontFace& TerminusBitmapFont(int pixelSize = 12);
const BitmapFontFace* TerminusBitmapFontAtIndex(std::size_t index);
std::size_t TerminusBitmapFontCount();
const BitmapFontGlyph& TerminusBitmapGlyph(unsigned char character, int pixelSize = 12);
const std::uint8_t* TerminusBitmapGlyphPixels(const BitmapFontGlyph& glyph, int pixelSize = 12);
BitmapGlyphInkBounds TerminusBitmapGlyphInkBounds(unsigned char character, int pixelSize = 12);
bool TerminusBitmapCanRender(std::string_view text);
int TerminusBitmapTextWidth(std::string_view text, int pixelSize = 12, int scale = 1);

} // namespace jpegview_linux
