#include "editing_dialog_layout.h"

#include <algorithm>

namespace jpegview_linux {
namespace {

SDL_Rect MakeRect(int x, int y, int width, int height) {
	return {x, y, std::max(0, width), std::max(0, height)};
}

} // namespace

ResizeDialogLayout BuildResizeDialogLayout(int windowWidth, int windowHeight,
	int lineHeight, int applyButtonWidth, int cancelButtonWidth,
	int pixelSuffixWidth, int percentSuffixWidth) {
	ResizeDialogLayout layout;
	windowWidth = std::max(0, windowWidth);
	windowHeight = std::max(0, windowHeight);
	lineHeight = std::max(1, lineHeight);
	applyButtonWidth = std::max(86, applyButtonWidth);
	cancelButtonWidth = std::max(86, cancelButtonWidth);
	pixelSuffixWidth = std::max(0, pixelSuffixWidth);
	percentSuffixWidth = std::max(0, percentSuffixWidth);

	const int fieldHeight = std::max(28, lineHeight + 6);
	const int buttonHeight = std::max(30, lineHeight + 10);
	const int originalSizeY = std::max(43, 16 + lineHeight + 8);
	const int fieldTop = std::max(70, originalSizeY + lineHeight + 8);
	const int fieldStep = std::max(42, lineHeight + 8);
	const int normalRequiredHeight = fieldTop + 3 * fieldStep + fieldHeight +
		2 * lineHeight + buttonHeight + 32;
	const int dialogWidth = std::min(620, std::max(470, windowWidth - 40));
	const int dialogHeight = std::min(std::max(360, normalRequiredHeight),
		std::max(1, windowHeight - 32));
	const int dialogX = (windowWidth - dialogWidth) / 2;
	const int dialogY = (windowHeight - dialogHeight) / 2;
	layout.dialog = MakeRect(dialogX, dialogY, dialogWidth, dialogHeight);
	layout.originalSizeY = originalSizeY;
	layout.compact = dialogHeight < normalRequiredHeight;

	const int buttonY = dialogY + dialogHeight - buttonHeight - 10;
	layout.buttons[0] = MakeRect(dialogX + dialogWidth - cancelButtonWidth -
		applyButtonWidth - 12, buttonY, applyButtonWidth, buttonHeight);
	layout.buttons[1] = MakeRect(dialogX + dialogWidth - cancelButtonWidth,
		buttonY, cancelButtonWidth, buttonHeight);

	if (!layout.compact) {
		for (int field = 0; field < 4; ++field) {
			const int width = field == 0 ? 110 :
				(field == 1 || field == 2 ? std::max(100,
					std::min(220, dialogWidth - 190 - 20 - pixelSuffixWidth - 10)) : 220);
			layout.fields[static_cast<std::size_t>(field)] = MakeRect(
				dialogX + 190, dialogY + fieldTop + field * fieldStep,
				width, fieldHeight);
		}
		const SDL_Rect& percent = layout.fields[0];
		const int sliderX = std::max(dialogX + 320,
			percent.x + percent.w + 14 + percentSuffixWidth);
		layout.percentSlider = MakeRect(sliderX, percent.y,
			dialogX + dialogWidth - 20 - sliderX, percent.h);
		return layout;
	}

	// Reflow the four controls into two columns so large line heights still fit
	// above the fixed action row in short windows.
	const int cellWidth = std::max(1, (dialogWidth - 50) / 2);
	const int compactFieldTop = 20 + 2 * lineHeight;
	const int compactRowStep = lineHeight + fieldHeight + 12;
	for (int field = 0; field < 4; ++field) {
		const int column = field % 2;
		const int row = field / 2;
		int width = cellWidth;
		if (field == 0) width = std::min(88, cellWidth / 3);
		else if (field == 1 || field == 2) {
			width = std::max(100, std::min(160,
				cellWidth - pixelSuffixWidth - 26));
		}
		layout.fields[static_cast<std::size_t>(field)] = MakeRect(
			dialogX + 20 + column * (cellWidth + 10),
			dialogY + compactFieldTop + row * compactRowStep,
			width, fieldHeight);
	}
	const SDL_Rect& percent = layout.fields[0];
	const int percentCellRight = dialogX + 20 + cellWidth;
	// The percent sign is drawn after the input; keep the interactive slider
	// beyond its full width so it cannot cover the unit label.
	const int sliderOffset = 14 + percentSuffixWidth;
	layout.percentSlider = MakeRect(percent.x + percent.w + sliderOffset, percent.y,
		percentCellRight - percent.x - percent.w - sliderOffset - 4, percent.h);
	int fieldBottom = 0;
	for (const SDL_Rect& field : layout.fields) {
		fieldBottom = std::max(fieldBottom, field.y + field.h);
	}
	layout.footerY = DialogFooterYBelowContent(dialogY + dialogHeight,
		buttonY, fieldBottom, lineHeight);
	return layout;
}

int DialogFooterYBelowContent(int dialogBottomY, int buttonTopY,
	int contentBottomY, int lineHeight) {
	if (lineHeight <= 0 || contentBottomY < 0) return -1;
	const int footerY = buttonTopY - lineHeight - 8;
	if (footerY < contentBottomY + 4 || footerY + lineHeight > buttonTopY ||
		footerY + lineHeight > dialogBottomY) return -1;
	return footerY;
}

} // namespace jpegview_linux
