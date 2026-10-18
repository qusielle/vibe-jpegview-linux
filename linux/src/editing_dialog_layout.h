#pragma once

#include "sdl_abi.h"

#include <array>

namespace jpegview_linux {

struct ResizeDialogLayout {
	SDL_Rect dialog{};
	std::array<SDL_Rect, 4> fields{};
	SDL_Rect percentSlider{};
	std::array<SDL_Rect, 2> buttons{};
	int originalSizeY = 0;
	int footerY = -1;
	bool compact = false;
};

ResizeDialogLayout BuildResizeDialogLayout(int windowWidth, int windowHeight,
	int lineHeight, int applyButtonWidth, int cancelButtonWidth,
	int pixelSuffixWidth, int percentSuffixWidth);
int DialogFooterYBelowContent(int dialogBottomY, int buttonTopY,
	int contentBottomY, int lineHeight);

} // namespace jpegview_linux
