#pragma once

#include "sdl_abi.h"

#include <optional>

namespace jpegview_linux {

// Mouse events have no modifier field. SDL_GetModState can already reflect a
// later release in the same pump, so follow the keyboard events in queue order.
class SdlPointerModifiers {
public:
	void Observe(const SDL_Event& event) {
		if (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) {
			modifiers_ = event.key.keysym.mod;
		} else if (event.type == SDL_WINDOWEVENT &&
			event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
			modifiers_.reset();
		}
	}

	Uint16 Current() const {
		return modifiers_ ? *modifiers_ : static_cast<Uint16>(SDL_GetModState());
	}

private:
	std::optional<Uint16> modifiers_;
};

} // namespace jpegview_linux
