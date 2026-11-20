#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace jpegview_linux {

struct OpenWithApplication {
	std::string name;
	std::string exec;
	std::filesystem::path desktopFile;
	bool terminal = false;
};

std::string FileUri(const std::filesystem::path& filename);
std::string UnescapeDesktopValue(const std::string& value);
bool MimeTypeMatches(const std::string& mimeTypes, const std::string& currentMime);
std::string MimeTypeForExtension(const std::string& extension);
bool ReadDesktopApplication(const std::filesystem::path& filename, const std::string& currentMime,
	OpenWithApplication& application);
std::vector<OpenWithApplication> DiscoverOpenWithApplications(const std::string& extension,
	const std::function<bool()>& shouldContinue = {});

class DesktopApplicationDiscovery {
public:
	struct Result {
		std::uint64_t generation;
		std::vector<OpenWithApplication> applications;
		bool failed = false;
	};

	~DesktopApplicationDiscovery();
	std::uint64_t Request(std::string extension);
	void Cancel();
	void Stop();
	std::optional<Result> TakeReady();

private:
	void Run();
	std::mutex mutex_;
	std::condition_variable condition_;
	std::optional<std::string> pending_;
	std::optional<Result> ready_;
	std::atomic<std::uint64_t> generation_{0};
	bool stopping_ = false;
	std::thread worker_;
};

std::vector<std::string> TokenizeDesktopExec(const std::string& commandLine);
std::vector<std::string> DesktopExecArguments(const OpenWithApplication& application,
	const std::filesystem::path& imageFilename);

} // namespace jpegview_linux
