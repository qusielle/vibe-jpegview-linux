#pragma once

#include "sdl_abi.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace jpegview_linux {

// SDL transfers file and text payloads to the event receiver even when a
// modal owns input. Never open only part of a drop that crossed that boundary.
class SdlDropBatch {
public:
	std::vector<std::string> Consume(SDL_DropEvent& event, bool viewerActive) {
		if (event.type == SDL_DROPBEGIN) {
			files_.clear();
			ignored_ = false;
		}
		if (!viewerActive) ignored_ = true;
		if (event.type == SDL_DROPFILE || event.type == SDL_DROPTEXT) {
			std::unique_ptr<char, decltype(&SDL_free)> payload(
				std::exchange(event.file, nullptr), SDL_free);
			if (!ignored_ && event.type == SDL_DROPFILE && payload) files_.emplace_back(payload.get());
		} else if (event.type == SDL_DROPCOMPLETE) {
			if (ignored_) files_.clear();
			ignored_ = false;
			return std::exchange(files_, {});
		}
		return {};
	}

private:
	std::vector<std::string> files_;
	bool ignored_ = false;
};

} // namespace jpegview_linux
