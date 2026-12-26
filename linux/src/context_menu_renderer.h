#pragma once

#include "context_menu_model.h"
#include "sdl_abi.h"
#include "viewer_chrome.h"

#include <limits>
#include <vector>

namespace jpegview_linux {

class ChromeRendererAdapter;
class TextRenderer;
class SystemFont;

struct ContextMenuColumnLayout {
	std::size_t begin = 0;
	std::size_t end = 0;
	int x = 0;
	int width = 260;
	int height = 0;
	int page = 0;
};

struct ContextMenuRowMetrics {
	std::string label;
	int shortcutWidth = 0;
	int underlineX = 0;
	int underlineWidth = 0;
};

struct ContextMenuLayout {
	std::vector<ContextMenuColumnLayout> columns;
	std::vector<ContextMenuRowMetrics> rows;
	int width = 0;
	int page = 0;
	int pageCount = 1;
	int arrowWidth = 0;

	void Reveal(int selection);
	int PageStepAt(int localX) const;
};

ContextMenuLayout MeasureContextMenu(const std::vector<MenuItem>& items, const SystemFont& font,
	int maximumContentHeight, int rowHeight, int separatorHeight,
	int maximumWidth = std::numeric_limits<int>::max());

// Paints a value snapshot from the context-menu controller. It does not read
// Viewer state or dispatch menu commands.
class ContextMenuRendererAdapter {
public:
	ContextMenuRendererAdapter(ChromeRendererAdapter& chromeRenderer,
		TextRenderer& textRenderer) noexcept
		: chromeRenderer_(chromeRenderer), textRenderer_(textRenderer) {}

	void Render(const std::vector<MenuItem>& items,
		const ContextMenuLayout& layout,
		const SDL_Rect& menu, int selected, int rowHeight,
		int separatorHeight, int verticalPadding);

private:
	ChromeRendererAdapter& chromeRenderer_;
	TextRenderer& textRenderer_;
};

} // namespace jpegview_linux
