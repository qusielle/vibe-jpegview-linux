#pragma once

#include <string>
#include <vector>

namespace jpegview_linux {

enum class UiFontMode {
	Bitmap,
	System,
};

struct UiFontSizeChoice {
	int pixelSize = 0;
	std::string label;
};

bool ParseUiFontMode(const std::string& value, UiFontMode& mode);
const char* UiFontModeSettingName(UiFontMode mode);
std::vector<int> AvailableUiFontSizes(UiFontMode mode);
const std::vector<UiFontSizeChoice>& UiFontSizeChoices(UiFontMode mode);
std::string UiFontSizeLabel(UiFontMode mode, int pixelSize);
int UiFontSizeChoiceIndex(UiFontMode mode, int pixelSize);
int UiFontSizeChoiceValue(UiFontMode mode, int choiceIndex);
int NormalizeUiFontSize(UiFontMode mode, int pixelSize);
int ResolveUiFontPixelSize(UiFontMode mode, int configuredPixelSize, double displayDpi);

} // namespace jpegview_linux
