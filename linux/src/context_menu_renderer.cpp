#include "context_menu_renderer.h"

#include "chrome_renderer.h"
#include "system_font.h"
#include "text_renderer.h"

#include <algorithm>

namespace jpegview_linux {

ContextMenuLayout MeasureContextMenu(const std::vector<MenuItem>& items, const SystemFont& font,
	int maximumContentHeight, int rowHeight, int separatorHeight) {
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
	for (const ContextMenuColumnLayout& column : layout.columns) {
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
			if (!item.shortcut.empty()) {
				const Uint8 shortcutColor = item.enabled ? 175 : 90;
				textRenderer_.Draw(item.shortcut,
					columnX + column.width - 12 - row.shortcutWidth, textY, 1,
					shortcutColor, shortcutColor, shortcutColor);
			}
			itemTop += rowHeight;
		}
		if (&column != &layout.columns.back()) {
			chromeRenderer_.DrawLine(columnX + column.width,
				menu.y + verticalPadding, columnX + column.width,
				menu.y + menu.h - verticalPadding, 75, 75, 75);
		}
	}
}

} // namespace jpegview_linux
