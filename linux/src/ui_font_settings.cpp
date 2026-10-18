#include "ui_font_settings.h"

#include "bitmap_font.h"

#include <algorithm>
#include <cmath>

namespace jpegview_linux {
namespace {

constexpr int kDefaultUiFontPixelSize = 12;
constexpr int kMinimumSystemFontPixelSize = 8;
constexpr int kMaximumSystemFontPixelSize = 24;
constexpr double kReferenceDisplayDpi = 96.0;

const char* SizeDescription(int pixelSize) {
	if (pixelSize <= 12) return "Small";
	if (pixelSize <= 14) return "Medium";
	if (pixelSize <= 16) return "Large";
	if (pixelSize <= 20) return "Extra large";
	return "Very large";
}

double EffectiveDisplayDpi(double displayDpi) {
	if (!std::isfinite(displayDpi) || displayDpi <= 0.0) return kReferenceDisplayDpi;
	return std::clamp(displayDpi, kReferenceDisplayDpi, 384.0);
}

} // namespace

bool ParseUiFontMode(const std::string& value, UiFontMode& mode) {
	if (value == "bitmap") {
		mode = UiFontMode::Bitmap;
		return true;
	}
	if (value == "system") {
		mode = UiFontMode::System;
		return true;
	}
	return false;
}

const char* UiFontModeSettingName(UiFontMode mode) {
	return mode == UiFontMode::System ? "system" : "bitmap";
}

std::vector<int> AvailableUiFontSizes(UiFontMode mode) {
	std::vector<int> sizes;
	if (mode == UiFontMode::Bitmap) {
		sizes.reserve(TerminusBitmapFontCount());
		for (std::size_t index = 0; index < TerminusBitmapFontCount(); ++index) {
			const BitmapFontFace* face = TerminusBitmapFontAtIndex(index);
			if (face != nullptr) sizes.push_back(face->pixelSize);
		}
		return sizes;
	}
	sizes.reserve(kMaximumSystemFontPixelSize - kMinimumSystemFontPixelSize + 1);
	for (int size = kMinimumSystemFontPixelSize; size <= kMaximumSystemFontPixelSize; ++size) {
		sizes.push_back(size);
	}
	return sizes;
}

const std::vector<UiFontSizeChoice>& UiFontSizeChoices(UiFontMode mode) {
	static const std::vector<UiFontSizeChoice> bitmapChoices = [] {
		std::vector<UiFontSizeChoice> choices;
		choices.push_back({0, "Automatic (DPI)"});
		for (const int size : AvailableUiFontSizes(UiFontMode::Bitmap)) {
			choices.push_back({size, std::to_string(size) + " px (" + SizeDescription(size) + ")"});
		}
		return choices;
	}();
	static const std::vector<UiFontSizeChoice> systemChoices = [] {
		std::vector<UiFontSizeChoice> choices;
		choices.push_back({0, "Automatic (DPI)"});
		for (const int size : AvailableUiFontSizes(UiFontMode::System)) {
			choices.push_back({size, std::to_string(size) + " px (" + SizeDescription(size) + ")"});
		}
		return choices;
	}();
	return mode == UiFontMode::System ? systemChoices : bitmapChoices;
}

std::string UiFontSizeLabel(UiFontMode mode, int pixelSize) {
	const std::vector<UiFontSizeChoice>& choices = UiFontSizeChoices(mode);
	const int index = UiFontSizeChoiceIndex(mode, pixelSize);
	return choices[static_cast<std::size_t>(index)].label;
}

int UiFontSizeChoiceIndex(UiFontMode mode, int pixelSize) {
	const std::vector<UiFontSizeChoice>& choices = UiFontSizeChoices(mode);
	const auto found = std::find_if(choices.begin(), choices.end(), [pixelSize](const auto& choice) {
		return choice.pixelSize == pixelSize;
	});
	return found == choices.end() ? 0 : static_cast<int>(found - choices.begin());
}

int UiFontSizeChoiceValue(UiFontMode mode, int choiceIndex) {
	const std::vector<UiFontSizeChoice>& choices = UiFontSizeChoices(mode);
	if (choices.empty()) return 0;
	const int index = std::clamp(choiceIndex, 0, static_cast<int>(choices.size()) - 1);
	return choices[static_cast<std::size_t>(index)].pixelSize;
}

int NormalizeUiFontSize(UiFontMode mode, int pixelSize) {
	if (pixelSize == 0) return 0;
	if (mode == UiFontMode::System) {
		return std::clamp(pixelSize, kMinimumSystemFontPixelSize, kMaximumSystemFontPixelSize);
	}
	if (pixelSize < 0) return 0;
	return TerminusBitmapFont(pixelSize).pixelSize;
}

int ResolveUiFontPixelSize(UiFontMode mode, int configuredPixelSize, double displayDpi) {
	if (configuredPixelSize != 0) return NormalizeUiFontSize(mode, configuredPixelSize);
	const double scale = EffectiveDisplayDpi(displayDpi) / kReferenceDisplayDpi;
	const double targetSize = kDefaultUiFontPixelSize * scale;
	if (mode == UiFontMode::Bitmap) {
		int nearest = TerminusBitmapFontAtIndex(0)->pixelSize;
		double nearestDistance = std::abs(targetSize - nearest);
		for (std::size_t index = 1; index < TerminusBitmapFontCount(); ++index) {
			const int candidate = TerminusBitmapFontAtIndex(index)->pixelSize;
			const double distance = std::abs(targetSize - candidate);
			if (distance < nearestDistance || (distance == nearestDistance && candidate > nearest)) {
				nearest = candidate;
				nearestDistance = distance;
			}
		}
		return nearest;
	}
	return std::clamp(static_cast<int>(std::lround(targetSize)),
		kDefaultUiFontPixelSize, kMaximumSystemFontPixelSize);
}

} // namespace jpegview_linux
