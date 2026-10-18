#include "perspective_dialog_layout.h"

#include <algorithm>

namespace jpegview_linux {
namespace {

SDL_Rect MakeRect(int x, int y, int width, int height) {
	return {x, y, std::max(0, width), std::max(0, height)};
}

} // namespace

PerspectiveCorrectionDialogLayout BuildPerspectiveCorrectionDialogLayout(
	int windowWidth, int windowHeight, int lineHeight) {
	PerspectiveCorrectionDialogLayout layout;
	windowWidth = std::max(0, windowWidth);
	windowHeight = std::max(0, windowHeight);
	lineHeight = std::max(1, lineHeight);
	const int horizontalMargin = windowWidth < 220 ? 0 : 16;
	const int verticalMargin = windowHeight < 208 ? 0 : 8;
	const int width = std::min(620,
		std::max(0, windowWidth - horizontalMargin * 2));
	const bool showHelp = width >= 500;
	const int normalFirstSliderOffset = std::max(86,
		14 + 2 * lineHeight + 6);
	const int normalSliderStep = std::max(60, lineHeight + 42);
	const int normalToggleHeight = std::max(26, lineHeight + 8);
	const int normalToggleStep = std::max(28, normalToggleHeight + 6);
	const int normalTogglesBottom = normalFirstSliderOffset + normalSliderStep +
		22 + 12 + 2 * normalToggleStep + normalToggleHeight;
	const int normalButtonHeight = std::max(30, lineHeight + 10);
	const int normalFooterOffset = showHelp ? 3 * lineHeight + 12 : lineHeight + 8;
	const int normalRequiredHeight = normalTogglesBottom + 4 + 13 +
		normalButtonHeight + normalFooterOffset;
	const int maximumHeight = std::max(390, normalRequiredHeight);
	const int height = std::min(maximumHeight,
		std::max(0, windowHeight - verticalMargin * 2));
	layout.dialog = MakeRect((windowWidth - width) / 2,
		(windowHeight - height) / 2, width, height);
	layout.veryCompact = width < 220 || height < std::max(158, 7 * lineHeight + 40);
	const int compactFirstSliderOffset = std::max(50, 14 + 2 * lineHeight + 10);
	const int compactSliderStep = std::max(40, lineHeight + 24);
	const int compactToggleHeight = std::max(22, lineHeight + 8);
	const int compactTogglesBottom = compactFirstSliderOffset + compactSliderStep +
		22 + 8 + compactToggleHeight;
	const int compactButtonHeight = std::max(30, lineHeight + 10);
	const int compactRequiredHeight = compactTogglesBottom + 13 +
		compactButtonHeight + 4;
	if (!layout.veryCompact && height >= 208 && height < compactRequiredHeight) {
		layout.veryCompact = true;
	}
	layout.compact = !layout.veryCompact && height < normalRequiredHeight;

	const SDL_Rect& dialog = layout.dialog;
	const int sliderWidth = std::max(0,
		dialog.w - (layout.veryCompact ? 16 : 48));
	const int sliderHeight = 22;
	const int toggleBaseHeight = layout.veryCompact ? 16 : layout.compact ? 22 : 26;
	const int toggleHeight = std::max(toggleBaseHeight, lineHeight + 8);
	const int buttonHeight = std::max(layout.veryCompact ? 20 : 30, lineHeight + 10);
	const int buttonMargin = layout.veryCompact ? 4 : 16;
	const int buttonGap = layout.veryCompact ? 4 : 10;
	const int requestedButtonWidth = std::max(86, 3 * lineHeight + 20);
	const int buttonWidth = std::min(requestedButtonWidth, std::max(0,
		(dialog.w - buttonMargin * 2 - buttonGap) / 2));
	const int buttonBottomMargin = layout.veryCompact ? 4 :
		(height < 208 ? 8 : 13);
	const int buttonY = dialog.y + dialog.h - buttonBottomMargin - buttonHeight;
	const int applyX = dialog.x + dialog.w - buttonMargin -
		buttonWidth * 2 - buttonGap;
	const int cancelX = dialog.x + dialog.w - buttonMargin - buttonWidth;
	layout.buttons[0] = MakeRect(applyX, buttonY, buttonWidth, buttonHeight);
	layout.buttons[1] = MakeRect(cancelX, buttonY, buttonWidth, buttonHeight);

	if (layout.veryCompact) {
		const int smallSliderHeight = std::min(sliderHeight,
			std::max(1, lineHeight / 2));
		const int firstSliderY = dialog.y + lineHeight + 8;
		const int sliderStep = std::max(22, lineHeight + smallSliderHeight + 6);
		for (int edge = 0; edge < 2; ++edge) {
			layout.sliders[static_cast<std::size_t>(edge)] = MakeRect(
				dialog.x + 8, firstSliderY + edge * sliderStep, sliderWidth,
				smallSliderHeight);
		}
		const int toggleWidth = std::max(0, (dialog.w - 12 - 4) / 3);
		const SDL_Rect& secondSlider = layout.sliders[1];
		const int toggleTop = secondSlider.y + secondSlider.h + 4;
		for (int index = 0; index < 3; ++index) {
			layout.toggles[static_cast<std::size_t>(index)] = MakeRect(
				dialog.x + 4 + index * (toggleWidth + 2), toggleTop,
				toggleWidth, std::min(toggleHeight, std::max(1, lineHeight)));
		}
		return layout;
	}

	if (layout.compact) {
		const bool compactWithoutFooter = height < 208;
		const int firstSliderY = compactWithoutFooter ? dialog.y + 43 :
			std::max(50, dialog.y + 14 + 2 * lineHeight + 10);
		const int sliderStep = compactWithoutFooter ? std::max(31, lineHeight + 18) :
			std::max(40, lineHeight + 24);
		for (int edge = 0; edge < 2; ++edge) {
			layout.sliders[static_cast<std::size_t>(edge)] = MakeRect(
				dialog.x + 24, firstSliderY + edge * sliderStep,
				sliderWidth, sliderHeight);
		}
		const int toggleTop = compactWithoutFooter ? dialog.y + 98 :
			firstSliderY + sliderStep + sliderHeight + 8;
		const int toggleWidth = std::max(0, (dialog.w - 36 - 16) / 3);
		for (int index = 0; index < 3; ++index) {
			layout.toggles[static_cast<std::size_t>(index)] = MakeRect(
				dialog.x + 18 + index * (toggleWidth + 8), toggleTop,
				toggleWidth, toggleHeight);
		}
		if (!compactWithoutFooter) {
			const bool showHelp = dialog.w >= 500;
			const int helpY = showHelp ? buttonY - lineHeight - 1 : -1;
			const int messageY = showHelp ? helpY - lineHeight - 4 : buttonY - lineHeight - 8;
			const int toggleBottom = layout.toggles[0].y + layout.toggles[0].h;
			if (messageY >= toggleBottom + 4 &&
				messageY + lineHeight <= (helpY >= 0 ? helpY - 4 : buttonY) &&
				(helpY < 0 || helpY + lineHeight <= buttonY)) {
				layout.message = MakeRect(dialog.x + 18, messageY,
					std::max(0, dialog.w - 36), lineHeight);
				layout.helpY = helpY;
			}
		}
		return layout;
	}

	const int firstSliderY = dialog.y + std::max(86,
		14 + 2 * lineHeight + 6);
	const int sliderStep = std::max(60, lineHeight + 42);
	for (int edge = 0; edge < 2; ++edge) {
		layout.sliders[static_cast<std::size_t>(edge)] = MakeRect(
			dialog.x + 24, firstSliderY + edge * sliderStep,
			sliderWidth, sliderHeight);
	}
	const int toggleTop = firstSliderY + sliderStep + sliderHeight + 12;
	const int toggleStep = std::max(28, toggleHeight + 6);
	for (int index = 0; index < 3; ++index) {
		layout.toggles[static_cast<std::size_t>(index)] = MakeRect(
			dialog.x + 18, toggleTop + index * toggleStep,
			std::max(0, dialog.w - 36), toggleHeight);
	}
	const int helpY = showHelp ? buttonY - 2 * lineHeight - 8 : -1;
	const int messageY = showHelp ? helpY - lineHeight - 4 : buttonY - lineHeight - 8;
	layout.message = MakeRect(dialog.x + 18, messageY,
		std::max(0, dialog.w - 36), lineHeight);
	layout.helpY = helpY;
	return layout;
}

} // namespace jpegview_linux
