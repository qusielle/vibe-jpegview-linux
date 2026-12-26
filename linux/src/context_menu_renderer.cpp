#include "context_menu_renderer.h"

#include "chrome_renderer.h"
#include "system_font.h"
#include "text_renderer.h"

#include <algorithm>

namespace jpegview_linux {

void ContextMenuLayout::Reveal(int selection) {
	if (selection < 0 || pageCount == 1) return;
	for (const auto& column : columns) {
		if (static_cast<std::size_t>(selection) >= column.begin &&
			static_cast<std::size_t>(selection) < column.end) {
			page = column.page;
			return;
		}
	}
}

int ContextMenuLayout::PageStepAt(int localX) const {
	if (localX < 0 || localX >= width) return 0;
	if (localX < arrowWidth && page > 0) return -1;
	if (localX >= width - arrowWidth && page + 1 < pageCount) return 1;
	return 0;
}

ContextMenuLayout MeasureContextMenu(const std::vector<MenuItem>& items, const SystemFont& font,
	int maximumContentHeight, int rowHeight, int separatorHeight, int maximumWidth) {
	ContextMenuLayout result;
	result.rows.resize(items.size());
	int columnX = 0;
	for (const auto& source : LayoutMenuColumns(items, maximumContentHeight, rowHeight, separatorHeight)) {
		ContextMenuColumnLayout column{source.begin, source.end, columnX, 260, source.height};
		for (std::size_t index = column.begin; index < column.end; ++index) {
			const MenuItem& item = items[index];
			if (item.separator) continue;
			auto& row = result.rows[index];
			row.label = item.checked ? "[X] " + item.label : item.label;
			row.shortcutWidth = font.TextWidth(item.shortcut);
			column.width = std::max(column.width, font.TextWidth(row.label) +
				row.shortcutWidth + (row.shortcutWidth > 0 ? 40 : 24));
			if (item.mnemonicOffset < 0) continue;
			const std::size_t offset = static_cast<std::size_t>(item.mnemonicOffset) +
				(item.checked ? 4u : 0u);
			if (offset >= row.label.size()) continue;
			const std::string_view label(row.label);
			row.underlineX = font.TextWidth(label.substr(0, offset));
			row.underlineWidth = std::max(1, font.TextWidth(label.substr(offset, 1)));
			if (font.UsesBitmapFont(label)) {
				const auto ink = font.GlyphInkBounds(static_cast<unsigned char>(label[offset]));
				if (ink.width > 0) {
					row.underlineX += ink.left;
					row.underlineWidth = ink.width;
				}
			}
		}
		result.columns.push_back(column);
		result.width = columnX + column.width;
		columnX += column.width + 1;
	}
	if (result.width <= maximumWidth) return result;

	// Keep whole columns together. Page changes reuse the measured rows and
	// the same hit regions, even when the last page has fewer columns.
	result.width = std::max(1, maximumWidth);
	if (result.columns.size() > 1) result.arrowWidth = std::min(24, result.width / 4);
	const int available = result.width - 2 * result.arrowWidth;
	columnX = result.arrowWidth;
	for (auto& column : result.columns) {
		if (column.width > available) {
			column.width = available;
			for (auto index = column.begin; index < column.end; ++index) {
				auto& row = result.rows[index];
				if (row.label.empty()) continue;
				// Preserve the command name ahead of its optional shortcut.
				if (font.TextWidth(row.label) + row.shortcutWidth + 40 > available)
					row.shortcutWidth = 0;
				if (font.TextWidth(row.label) > available - 24) {
					row.label = font.ClipText(row.label, available - 24);
					const auto& item = items[index];
					if (item.mnemonicOffset >= 0 && static_cast<std::size_t>(item.mnemonicOffset) +
						(item.checked ? 4u : 0u) + 3 >= row.label.size()) row.underlineWidth = 0;
				}
			}
		}
		if (columnX + column.width > result.width - result.arrowWidth) {
			++result.pageCount;
			columnX = result.arrowWidth;
		}
		column.page = result.pageCount - 1;
		column.x = columnX;
		columnX += column.width + 1;
	}
	return result;
}

void ContextMenuRendererAdapter::Render(const std::vector<MenuItem>& items,
	const ContextMenuLayout& layout,
	const SDL_Rect& menu, int selected, int rowHeight,
	int separatorHeight, int verticalPadding) {
	chromeRenderer_.FillRect(menu, UiColor{12, 12, 12, 220});
	chromeRenderer_.DrawRect(menu, 185, 185, 185);
	for (int side : {-1, 1}) {
		const int x = side < 0 ? layout.arrowWidth / 2 : menu.w - 1 - layout.arrowWidth / 2;
		if (!layout.PageStepAt(x)) continue;
		const int y = menu.y + menu.h / 2;
		for (int dy : {-7, 7}) {
			chromeRenderer_.DrawLine(menu.x + x - 3 * side, y + dy,
				menu.x + x + 4 * side, y, 235, 235, 235);
		}
	}
	for (const ContextMenuColumnLayout& column : layout.columns) {
		if (column.page != layout.page) continue;
		const int columnX = menu.x + column.x;
		int itemTop = menu.y + verticalPadding;
		for (std::size_t index = column.begin; index < column.end; ++index) {
			const MenuItem& item = items[index];
			if (item.separator) {
				chromeRenderer_.DrawLine(columnX + 10, itemTop + 4,
					columnX + column.width - 10, itemTop + 4, 75, 75, 75);
				itemTop += separatorHeight;
				continue;
			}
			if (static_cast<int>(index) == selected) {
				chromeRenderer_.FillRect(
					SDL_Rect{columnX + 3, itemTop, column.width - 6, rowHeight},
					UiColor{45, 82, 120, 205});
			}
			const Uint8 textColor = item.command == 0 ? 135 : (item.enabled ? 235 : 100);
			const auto& row = layout.rows[index];
			const int textY = itemTop + (rowHeight - textRenderer_.LineHeight(1)) / 2;
			textRenderer_.Draw(row.label, columnX + 12, textY, 1,
				textColor, textColor, textColor);
			if (row.underlineWidth > 0) {
				const int underlineY = textY + std::max(0, textRenderer_.LineHeight(1) - 2);
				chromeRenderer_.FillRect(
					SDL_Rect{columnX + 12 + row.underlineX, underlineY, row.underlineWidth, 1},
					UiColor{textColor, textColor, textColor, 255});
			}
			if (row.shortcutWidth > 0) {
				const Uint8 shortcutColor = item.enabled ? 175 : 90;
				textRenderer_.Draw(item.shortcut,
					columnX + column.width - 12 - row.shortcutWidth, textY, 1,
					shortcutColor, shortcutColor, shortcutColor);
			}
			itemTop += rowHeight;
		}
		if (column.x + column.width < menu.w - layout.arrowWidth) {
			chromeRenderer_.DrawLine(columnX + column.width,
				menu.y + verticalPadding, columnX + column.width,
				menu.y + menu.h - verticalPadding, 75, 75, 75);
		}
	}
}

} // namespace jpegview_linux
