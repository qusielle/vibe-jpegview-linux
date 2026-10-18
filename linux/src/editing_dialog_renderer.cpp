#include "editing_dialog_renderer.h"

#include "chrome_renderer.h"
#include "text_renderer.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace jpegview_linux {
namespace {

constexpr int kTextScale = 1;

std::size_t NextUtf8Boundary(const std::string& value, std::size_t position) {
	if (position >= value.size()) return value.size();
	++position;
	while (position < value.size() &&
		(static_cast<unsigned char>(value[position]) & 0xc0u) == 0x80u) ++position;
	return position;
}

} // namespace

void EditingDialogRendererAdapter::Fill(const SDL_Rect& rect,
	Uint8 red, Uint8 green, Uint8 blue, Uint8 alpha) {
	if (renderer_ == nullptr) return;
	SDL_SetRenderDrawColor(renderer_, red, green, blue, alpha);
	SDL_RenderFillRect(renderer_, &rect);
}

std::string EditingDialogRendererAdapter::ClipText(const std::string& value,
	int maximumWidth) const {
	if (maximumWidth <= 0) return {};
	if (textRenderer_.TextWidth(value, kTextScale) <= maximumWidth) return value;
	const std::string ellipsis = "...";
	if (textRenderer_.TextWidth(ellipsis, kTextScale) > maximumWidth) return {};
	std::size_t end = 0;
	while (end < value.size()) {
		const std::size_t next = NextUtf8Boundary(value, end);
		if (textRenderer_.TextWidth(value.substr(0, next) + ellipsis,
			kTextScale) > maximumWidth) break;
		end = next;
	}
	return value.substr(0, end) + ellipsis;
}

void EditingDialogRendererAdapter::DrawButton(const DialogButtonPaint& button,
	bool compact) {
	const Uint8 red = !button.enabled ? 24 : button.hovered ? 52 : 28;
	const Uint8 green = !button.enabled ? 26 : button.hovered ? 78 : 28;
	const Uint8 blue = !button.enabled ? 30 : button.hovered ? 108 : 28;
	Fill(button.rect, red, green, blue, 220);
	chromeRenderer_.DrawRect(button.rect, button.enabled ? 125 : 58,
		button.enabled ? 145 : 62, button.enabled ? 165 : 66);
	const Uint8 textShade = button.enabled ? 255 : 125;
	const int horizontalPadding = compact ? 12 : 6;
	const std::string label = ClipText(button.label,
		std::max(0, button.rect.w - 2 * horizontalPadding));
	const int labelX = button.rect.x + std::max(horizontalPadding,
		(button.rect.w - textRenderer_.TextWidth(label, kTextScale)) / 2);
	textRenderer_.Draw(label, labelX,
		button.rect.y + (button.rect.h - textRenderer_.LineHeight(kTextScale)) / 2,
		kTextScale, textShade, textShade, textShade);
}

void EditingDialogRendererAdapter::Render(const UnsharpMaskDialogPaint& paint) {
	if (!paint.visible || renderer_ == nullptr) return;
	Fill(paint.dialog, 8, 12, 18, 248);
	chromeRenderer_.DrawRect(paint.dialog, 205, 210, 220);
	textRenderer_.Draw("APPLY UNSHARP MASK", paint.dialog.x + 20,
		paint.dialog.y + 18, kTextScale, 245, 245, 250);
	const int lineHeight = textRenderer_.LineHeight(kTextScale);
	const int valueOffset = std::max(72,
		textRenderer_.TextWidth("Threshold", kTextScale) + 12);
	const int trackOffset = std::max(156,
		textRenderer_.TextWidth("Threshold", kTextScale) +
		textRenderer_.TextWidth("20.00", kTextScale) + 20);
	for (const UnsharpSliderPaint& slider : paint.sliders) {
		textRenderer_.Draw(slider.label, slider.rect.x, slider.rect.y + 2,
			kTextScale, 220, 225, 232);
		textRenderer_.Draw(slider.value, slider.rect.x + valueOffset, slider.rect.y + 2,
			kTextScale, 190, 200, 212);
		const int left = slider.rect.x + trackOffset;
		const int right = slider.rect.x + slider.rect.w - 12;
		const int trackY = slider.rect.y + lineHeight + 8;
		chromeRenderer_.DrawLine(left, trackY, right, trackY, 95, 108, 124);
		const SDL_Rect knob{slider.knobX - 4, trackY - 5, 9, 11};
		Fill(knob, 120, 190, 235, 255);
	}
	for (const DialogButtonPaint& button : paint.buttons) {
		Fill(button.rect, button.hovered ? 66 : 36,
			button.hovered ? 82 : 48, button.hovered ? 104 : 62, 245);
		chromeRenderer_.DrawRect(button.rect, 130, 145, 165);
		const int labelX = button.rect.x +
			(button.rect.w - textRenderer_.TextWidth(button.label, kTextScale)) / 2;
		textRenderer_.Draw(ClipText(button.label, button.rect.w - 12), labelX,
			button.rect.y + (button.rect.h - lineHeight) / 2,
			kTextScale, 235, 240, 245);
	}
}

void EditingDialogRendererAdapter::Render(const ResizeDialogPaint& paint) {
	if (!paint.visible || renderer_ == nullptr) return;
	Fill(paint.dialog, 12, 12, 12, 232);
	chromeRenderer_.DrawRect(paint.dialog, 190, 190, 190);
	textRenderer_.Draw("RESIZE IMAGE", paint.dialog.x + 20, paint.dialog.y + 16,
		kTextScale, 255, 255, 255);
	const int lineHeight = textRenderer_.LineHeight(kTextScale);
	if (paint.compact) {
		const std::string original = "ORIGINAL: " + paint.originalSize;
		const std::string visibleOriginal = ClipText(original, paint.dialog.w - 250);
		const int originalWidth = textRenderer_.TextWidth(visibleOriginal, kTextScale);
		textRenderer_.Draw(visibleOriginal,
			paint.dialog.x + paint.dialog.w - originalWidth - 20,
			paint.dialog.y + 16, kTextScale, 220, 220, 220);
	} else {
		const int originalY = std::max(43, 16 + lineHeight + 8);
		const int labelX = paint.dialog.x + 20;
		const int valueX = labelX + textRenderer_.TextWidth("ORIGINAL SIZE", kTextScale) + 12;
		textRenderer_.Draw("ORIGINAL SIZE", labelX, paint.dialog.y + originalY,
			kTextScale, 180, 195, 215);
		textRenderer_.Draw(ClipText(paint.originalSize,
			paint.dialog.x + paint.dialog.w - valueX - 20), valueX,
			paint.dialog.y + originalY, kTextScale, 220, 220, 220);
	}
	for (const ResizeFieldPaint& field : paint.fields) {
		Fill(field.rect, 30, 30, 30, 225);
		chromeRenderer_.DrawRect(field.rect, field.focused ? 100 : 75,
			field.focused ? 130 : 75, field.focused ? 165 : 75);
		const int labelX = paint.compact ? field.rect.x : paint.dialog.x + 20;
		const int labelY = paint.compact ? field.rect.y - lineHeight - 3 :
			field.rect.y + (field.rect.h - lineHeight) / 2;
		textRenderer_.Draw(field.label, labelX, labelY, kTextScale, 205, 215, 230);
		textRenderer_.Draw(field.value, field.rect.x + 8,
			field.rect.y + (field.rect.h - lineHeight) / 2,
			kTextScale, 255, 255, 255);
		if (!field.suffix.empty()) {
			textRenderer_.Draw(ClipText(field.suffix,
				paint.dialog.x + paint.dialog.w - (field.rect.x + field.rect.w + 10) - 12),
				field.rect.x + field.rect.w + 10,
				field.rect.y + (field.rect.h - lineHeight) / 2,
				kTextScale, 185, 185, 185);
		}
	}
	const ResizeSliderPaint& slider = paint.percentSlider;
	if (slider.rect.w > 0) {
		const int left = slider.rect.x + 8;
		const int right = slider.rect.x + slider.rect.w - 8;
		const int trackY = slider.rect.y + slider.rect.h / 2;
		const int span = std::max(1, slider.maximumPercent - slider.minimumPercent);
		const auto percentX = [&](int percent) {
			const double fraction = static_cast<double>(percent - slider.minimumPercent) /
				static_cast<double>(span);
			return left + static_cast<int>(std::lround(fraction * (right - left)));
		};
		chromeRenderer_.DrawRect(slider.rect,
			slider.focused ? 100 : 65, slider.focused ? 145 : 75,
			slider.focused ? 190 : 85);
		chromeRenderer_.DrawLine(left, trackY, right, trackY,
			slider.focused ? 115 : 85, slider.focused ? 140 : 100,
			slider.focused ? 170 : 115);
		for (int tick = 100; tick <= slider.maximumPercent; tick += 100) {
			if (tick <= slider.minimumPercent) continue;
			const int tickX = percentX(tick);
			chromeRenderer_.DrawLine(tickX, trackY - 3, tickX, trackY + 4,
				135, 145, 155);
		}
		const SDL_Rect knob{slider.knobX - 5,
			trackY - 8, 11, 17};
		Fill(knob, slider.focused ? 145 : 115,
			slider.focused ? 210 : 175, 235, 255);
	}
	const int textWidth = paint.dialog.w - 40;
	if (paint.compact) {
		if (paint.footerY >= 0) {
			const std::string footer = paint.message.empty() ?
				"Enter: Apply   Esc: Cancel" : paint.message;
			textRenderer_.Draw(ClipText(footer, textWidth), paint.dialog.x + 20,
				paint.footerY, kTextScale, paint.message.empty() ? 160 : 235,
				paint.message.empty() ? 160 : 180, paint.message.empty() ? 160 : 130);
		}
	} else {
		const int helpY = paint.buttons[0].rect.y - lineHeight - 8;
		const int helpAboveY = helpY - lineHeight - 4;
		if (!paint.message.empty()) {
			textRenderer_.Draw(ClipText(paint.message, textWidth), paint.dialog.x + 20,
				helpAboveY, kTextScale, 235, 180, 130);
		} else {
			textRenderer_.Draw(ClipText(
				"ON SLIDER: LEFT/RIGHT 1% (SHIFT: 10%)  HOME: 100%",
				textWidth), paint.dialog.x + 20, helpAboveY,
				kTextScale, 160, 160, 160);
		}
		if (paint.message.empty()) {
			textRenderer_.Draw(ClipText(
				"ARROWS: FILTER/FIELD   TAB: NEXT   ENTER: APPLY   ESC: CANCEL",
				textWidth), paint.dialog.x + 20, helpY, kTextScale, 160, 160, 160);
		} else {
			textRenderer_.Draw(ClipText(
				"TAB: NEXT FIELD   ENTER: APPLY   ESC: CANCEL",
				textWidth), paint.dialog.x + 20, helpY, kTextScale, 160, 160, 160);
		}
	}
	for (const DialogButtonPaint& button : paint.buttons) DrawButton(button, true);
}

void EditingDialogRendererAdapter::Render(const FreeRotationDialogPaint& paint) {
	if (!paint.visible || renderer_ == nullptr) return;
	Fill(paint.dialog, 9, 13, 20, 246);
	chromeRenderer_.DrawRect(paint.dialog, 200, 210, 225);
	const int lineHeight = textRenderer_.LineHeight(kTextScale);
	if (!paint.veryCompact) {
		textRenderer_.Draw("FREE ROTATION", paint.dialog.x + 18,
			paint.dialog.y + 14, kTextScale, 245, 245, 250);
		const int angleY = paint.angleSlider.y - lineHeight - 8;
		textRenderer_.Draw("ANGLE", paint.dialog.x + 18,
			angleY, kTextScale, 205, 215, 230);
		textRenderer_.Draw(paint.angleValue, paint.dialog.x + paint.dialog.w -
			textRenderer_.TextWidth(paint.angleValue, kTextScale) - 18,
			angleY, kTextScale, 235, 240, 245);
	}
	chromeRenderer_.DrawLine(paint.angleSlider.x, paint.angleSlider.y +
		paint.angleSlider.h / 2, paint.angleSlider.x + paint.angleSlider.w,
		paint.angleSlider.y + paint.angleSlider.h / 2, 100, 116, 132);
	Fill(SDL_Rect{paint.angleKnobX - 5, paint.angleSlider.y +
		paint.angleSlider.h / 2 - 7, 11, 15}, 130, 205, 240, 255);
	for (const DialogTogglePaint& toggle : paint.toggles) {
		const Uint8 shade = toggle.enabled ? 220 : 115;
		Fill(toggle.rect, toggle.checked ? 45 : 25,
			toggle.checked ? 68 : 25, toggle.checked ? 92 : 25, 225);
		chromeRenderer_.DrawRect(toggle.rect,
			toggle.enabled ? (toggle.checked ? 125 : 75) : 58,
			toggle.enabled ? (toggle.checked ? 155 : 75) : 62,
			toggle.enabled ? (toggle.checked ? 195 : 75) : 66);
		textRenderer_.Draw(toggle.label, toggle.rect.x + 10,
			toggle.rect.y + (toggle.rect.h - lineHeight) / 2,
			kTextScale, shade, shade, shade);
	}
	const int buttonTop = paint.buttons[0].rect.y;
	const int helpY = buttonTop - lineHeight - 8;
	const int helpAboveY = helpY - lineHeight - 4;
	const int textWidth = paint.dialog.w - 36;
	if (paint.veryCompact) {
		if (!paint.message.empty()) {
			const int messageY = paint.toggles[2].rect.y + paint.toggles[2].rect.h + 2;
			textRenderer_.Draw(ClipText(paint.message, textWidth),
				paint.dialog.x + 18, messageY, kTextScale, 235, 180, 130);
		}
	} else if (paint.compact) {
		const std::string footer = paint.message.empty() ?
			"Arrows: adjust   Enter: apply   Esc: cancel" : paint.message;
		textRenderer_.Draw(ClipText(footer, textWidth), paint.dialog.x + 18,
			helpY, kTextScale, paint.message.empty() ? 155 : 235,
			paint.message.empty() ? 165 : 185, paint.message.empty() ? 178 : 135);
	} else {
		if (!paint.message.empty()) {
			textRenderer_.Draw(ClipText(paint.message, textWidth), paint.dialog.x + 18,
				helpAboveY, kTextScale, 235, 185, 135);
		} else {
			textRenderer_.Draw(ClipText(
				"HOLD ARROWS: 0.1 DEG   SHIFT+ARROW: 1 DEG   HOME: RESET",
				textWidth), paint.dialog.x + 18, helpAboveY,
				kTextScale, 155, 165, 178);
		}
		textRenderer_.Draw(ClipText("ENTER: APPLY   ESC: CANCEL", textWidth),
			paint.dialog.x + 18, helpY, kTextScale, 155, 165, 178);
	}
	for (const DialogButtonPaint& button : paint.buttons) DrawButton(button, true);
}

void EditingDialogRendererAdapter::Render(const PerspectiveCorrectionDialogPaint& paint) {
	if (!paint.visible || renderer_ == nullptr) return;
	Fill(paint.dialog, 9, 13, 20, 246);
	chromeRenderer_.DrawRect(paint.dialog, 200, 210, 225);
	if (!paint.veryCompact) {
		textRenderer_.Draw("PERSPECTIVE CORRECTION", paint.dialog.x + 18,
			paint.dialog.y + 14, kTextScale, 245, 245, 250);
	}
	const int lineHeight = textRenderer_.LineHeight(kTextScale);
	for (const PerspectiveSliderPaint& slider : paint.sliders) {
		const int labelY = slider.rect.y - lineHeight - 4;
		textRenderer_.Draw(ClipText(slider.label,
			paint.dialog.x + paint.dialog.w - slider.rect.x - 100), slider.rect.x, labelY,
			kTextScale, slider.focused ? 235 : 205, slider.focused ? 240 : 215,
			slider.focused ? 248 : 230);
		textRenderer_.Draw(slider.value, paint.dialog.x + paint.dialog.w -
			textRenderer_.TextWidth(slider.value, kTextScale) - 18,
			labelY, kTextScale, 235, 240, 245);
		chromeRenderer_.DrawLine(slider.rect.x, slider.rect.y + slider.rect.h / 2,
			slider.rect.x + slider.rect.w, slider.rect.y + slider.rect.h / 2,
			slider.focused ? 135 : 100, slider.focused ? 160 : 116,
			slider.focused ? 195 : 132);
		const int knobHeight = std::min(15, slider.rect.h - 3);
		Fill(SDL_Rect{slider.knobX - 5,
			slider.rect.y + slider.rect.h / 2 - knobHeight / 2,
			11, knobHeight}, 130, 205, 240, 255);
	}
	for (const DialogTogglePaint& toggle : paint.toggles) {
		const Uint8 shade = toggle.enabled ? 220 : 115;
		Fill(toggle.rect, toggle.checked ? 45 : 25,
			toggle.checked ? 68 : 25, toggle.checked ? 92 : 25, 225);
		chromeRenderer_.DrawRect(toggle.rect,
			toggle.enabled ? (toggle.checked ? 125 : 75) : 58,
			toggle.enabled ? (toggle.checked ? 155 : 75) : 62,
			toggle.enabled ? (toggle.checked ? 195 : 75) : 66);
		textRenderer_.Draw(toggle.label,
			toggle.rect.x + (paint.veryCompact ? 2 : paint.compact ? 6 : 10),
			toggle.rect.y + (toggle.rect.h - lineHeight) / 2, kTextScale,
			shade, shade, shade);
	}
	if (!paint.message.empty()) {
		textRenderer_.Draw(ClipText(paint.message, paint.messageRect.w), paint.messageRect.x,
			paint.messageRect.y, kTextScale, 235, 185, 135);
	}
	if (paint.helpY >= 0) {
		if (paint.compact) {
			textRenderer_.Draw("HOLD ARROWS: ADJUST   ENTER: APPLY   ESC: CANCEL",
				paint.dialog.x + 18, paint.helpY, kTextScale, 155, 165, 178);
		} else {
			textRenderer_.Draw(ClipText(
				"TAB: SELECT EDGE   HOLD ARROWS: ADJUST   SHIFT: FINE   HOME: RESET",
				paint.dialog.w - 36),
				paint.dialog.x + 18, paint.helpY, kTextScale, 155, 165, 178);
			textRenderer_.Draw(ClipText(
				"A: AUTO-CROP   P: ASPECT   G: GRID   ENTER: APPLY   ESC: CANCEL",
				paint.dialog.w - 36),
				paint.dialog.x + 18, paint.helpY + lineHeight + 4,
				kTextScale, 155, 165, 178);
		}
	}
	for (const DialogButtonPaint& button : paint.buttons) {
		DrawButton(button, !paint.veryCompact);
	}
}

void EditingDialogRendererAdapter::Render(const FixedCropSizeDialogPaint& paint) {
	if (!paint.visible || renderer_ == nullptr) return;
	Fill(paint.dialog, 12, 12, 12, 232);
	chromeRenderer_.DrawRect(paint.dialog, 190, 190, 190);
	textRenderer_.Draw("SET FIXED CROP SIZE", paint.dialog.x + 20,
		paint.dialog.y + 16, kTextScale, 255, 255, 255);
	for (const CropSizeFieldPaint& field : paint.fields) {
		Fill(field.rect, 30, 30, 30, 225);
		chromeRenderer_.DrawRect(field.rect, field.focused ? 100 : 75,
			field.focused ? 130 : 75, field.focused ? 165 : 75);
		textRenderer_.Draw(field.label, paint.dialog.x + 20,
			field.rect.y + (field.rect.h - textRenderer_.LineHeight(kTextScale)) / 2,
			kTextScale, 205, 215, 230);
		textRenderer_.Draw(field.value, field.rect.x + 8,
			field.rect.y + (field.rect.h - textRenderer_.LineHeight(kTextScale)) / 2,
			kTextScale, 255, 255, 255);
	}
	for (const CropSizeUnitPaint& unit : paint.units) {
		Fill(unit.rect, unit.selected ? 45 : 28, unit.selected ? 68 : 28,
			unit.selected ? 92 : 28, 220);
		chromeRenderer_.DrawRect(unit.rect, unit.selected ? 120 : 75,
			unit.selected ? 150 : 75, unit.selected ? 190 : 75);
		std::string label = unit.label;
		if (textRenderer_.TextWidth(label, kTextScale) > unit.rect.w - 20) {
			label = label == "Screen pixels" ? "Screen px" : "Image px";
		}
		textRenderer_.Draw(ClipText(label, unit.rect.w - 20), unit.rect.x + 10,
			unit.rect.y + (unit.rect.h - textRenderer_.LineHeight(kTextScale)) / 2,
			kTextScale, 235, 235, 235);
	}
	const int textWidth = paint.dialog.w - 40;
	if (!paint.compact) {
		textRenderer_.Draw(ClipText(
			"Screen-pixel sizes follow zoom; image-pixel sizes use source pixels.",
			textWidth), paint.dialog.x + 20, paint.helpY, kTextScale, 160, 160, 160);
	}
	if (!paint.message.empty() && paint.messageY >= 0) {
		textRenderer_.Draw(ClipText(paint.message, textWidth), paint.dialog.x + 20,
			paint.messageY, kTextScale, 235, 180, 130);
	} else if (paint.compact && paint.messageY >= 0) {
		textRenderer_.Draw(ClipText(
			"Screen-pixel sizes follow zoom; image-pixel sizes use source pixels.",
			textWidth), paint.dialog.x + 20, paint.messageY, kTextScale, 160, 160, 160);
	}
	for (const DialogButtonPaint& button : paint.buttons) DrawButton(button, true);
}

void EditingDialogRendererAdapter::Render(const BatchCopyDialogPaint& paint) {
	if (!paint.visible || renderer_ == nullptr) return;
	Fill(paint.dialog, 12, 12, 12, 224);
	chromeRenderer_.DrawRect(paint.dialog, 190, 190, 190);
	textRenderer_.Draw("BATCH RENAME/COPY OF FILES", paint.dialog.x + 18,
		paint.dialog.y + 14, kTextScale);
	textRenderer_.Draw(paint.directory, paint.dialog.x + 18,
		paint.dialog.y + 14 + textRenderer_.LineHeight(kTextScale) + 4,
		kTextScale, 170, 170, 170);

	Fill(paint.list, 25, 25, 25, 215);
	chromeRenderer_.DrawRect(paint.list, 75, 75, 75);
	const int lineHeight = textRenderer_.LineHeight(kTextScale);
	const int headerY = paint.list.y + std::max(0, (paint.headerHeight - lineHeight) / 2);
	textRenderer_.Draw(ClipText("SEL", paint.sourceColumnX - 12), paint.list.x + 8, headerY,
		kTextScale, 170, 170, 170);
	textRenderer_.Draw(ClipText("OLD NAME",
		paint.dateColumnX - paint.sourceColumnX - 8),
		paint.list.x + paint.sourceColumnX, headerY,
		kTextScale, 170, 170, 170);
	textRenderer_.Draw(ClipText("DATE",
		paint.destinationColumnX - paint.dateColumnX - 8),
		paint.list.x + paint.dateColumnX, headerY,
		kTextScale, 170, 170, 170);
	textRenderer_.Draw(ClipText("NEW NAME (>> COPY)",
		paint.list.w - paint.destinationColumnX - 8),
		paint.list.x + paint.destinationColumnX, headerY,
		kTextScale, 170, 170, 170);
	for (std::size_t rowIndex = 0; rowIndex < paint.rows.size(); ++rowIndex) {
		const BatchCopyRowPaint& row = paint.rows[rowIndex];
		const int rowTop = paint.list.y + paint.headerHeight +
			static_cast<int>(rowIndex) * paint.rowHeight;
		if (row.current) {
			Fill(SDL_Rect{paint.list.x + 2, rowTop, paint.list.w - 4, paint.rowHeight},
				45, 82, 120, 205);
		}
		const int textY = rowTop + std::max(0, (paint.rowHeight - lineHeight) / 2);
		const Uint8 selectionShade = row.selected ? 255 : 150;
		textRenderer_.Draw(row.selected ? "[X]" : "[ ]", paint.list.x + 8,
			textY, kTextScale, selectionShade, selectionShade, selectionShade);
		textRenderer_.Draw(row.source, paint.list.x + paint.sourceColumnX, textY,
			kTextScale, 235, 235, 235);
		textRenderer_.Draw(row.date, paint.list.x + paint.dateColumnX, textY,
			kTextScale, 210, 210, 210);
		textRenderer_.Draw(row.destination, paint.list.x + paint.destinationColumnX, textY,
			kTextScale, row.copy ? 255 : 220, 220, row.copy ? 150 : 220);
	}

	const int rightTextWidth = std::max(1, paint.rightWidth - 4);
	textRenderer_.Draw("PLACEHOLDERS", paint.rightX, paint.placeholderHeadingY,
		kTextScale, 190, 210, 235);
	const char* const helpLines[] = {
		"%x  consecutive number   %Nx  padded number",
		"%n  number from filename  %f  original filename",
		"%F  filename without ext  %e  extension",
		"%d %m %y  day/month/year   %2y  short year",
		"%h %min  hour/minute       %M %3M  month text",
		"%pictures%  HOME/Pictures or XDG_PICTURES_DIR"};
	for (std::size_t index = 0; index < std::size(helpLines); ++index) {
		textRenderer_.Draw(ClipText(helpLines[index], rightTextWidth), paint.rightX,
			paint.placeholderHelpY + static_cast<int>(index) * paint.placeholderHelpStep,
			kTextScale, 205, 205, 205);
	}
	textRenderer_.Draw(ClipText("TARGET PATTERN (use / for folders)", rightTextWidth),
		paint.rightX, paint.pattern.y - lineHeight - 6, kTextScale, 190, 210, 235);
	Fill(paint.pattern, 30, 30, 30, 220);
	chromeRenderer_.DrawRect(paint.pattern, paint.patternFocused ? 100 : 75,
		paint.patternFocused ? 130 : 75, paint.patternFocused ? 165 : 75);
	textRenderer_.Draw(ClipText(paint.patternText, paint.pattern.w - 16), paint.pattern.x + 8,
		paint.pattern.y + (paint.pattern.h - lineHeight) / 2, kTextScale);
	if (!paint.message.empty()) {
		textRenderer_.Draw(paint.message, paint.rightX,
			paint.messageY >= 0 ? paint.messageY : paint.dialog.y + paint.dialog.h - 88,
			kTextScale, 235, 180, 130);
	}
	for (const DialogButtonPaint& button : paint.buttons) DrawButton(button, false);
}

} // namespace jpegview_linux
