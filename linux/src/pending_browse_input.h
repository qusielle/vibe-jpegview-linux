#pragma once

#include "sdl_abi.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace jpegview_linux {

// Return can target a row that the directory worker has not delivered yet.
// Keep later edits behind that activation so they cannot change its target.
class PendingBrowseInput {
public:
	struct Activation {
		std::uint64_t generation;
		bool openDirectory;
		std::vector<SDL_Event> following;
	};
	enum class Result { Dispatch, Queued, Full };
	static constexpr std::size_t kCapacity = 64;

	void Begin(std::uint64_t generation, bool openDirectory) {
		if (!pending_) pending_ = Activation{generation, openDirectory, {}};
	}
	bool Pending() const { return pending_.has_value(); }
	void Clear() { pending_.reset(); }

	Result Defer(const SDL_Event& event) {
		if (!pending_) return Result::Dispatch;
		// Only value-owned keyboard payloads can be replayed. Escape, tab
		// changes and window events must still reach the dialog immediately.
		if (event.type == SDL_KEYDOWN) {
			switch (event.key.keysym.sym) {
			case SDLK_RETURN:
			case SDLK_BACKSPACE:
			case SDLK_UP:
			case SDLK_DOWN:
			case SDLK_PAGEUP:
			case SDLK_PAGEDOWN:
			case SDLK_HOME:
			case SDLK_END:
				break;
			default:
				return Result::Dispatch;
			}
		} else if (event.type != SDL_TEXTINPUT) {
			return Result::Dispatch;
		}
		if (pending_->following.size() >= kCapacity) return Result::Full;
		pending_->following.push_back(event);
		return Result::Queued;
	}

	std::optional<Activation> Take(std::uint64_t generation) {
		if (!pending_ || pending_->generation != generation) return std::nullopt;
		return std::exchange(pending_, std::nullopt);
	}

private:
	std::optional<Activation> pending_;
};

} // namespace jpegview_linux
