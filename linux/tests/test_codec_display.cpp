#include "test_harness.h"
#include "test_support.h"
#include "image_metadata_reader.h"
#include "image_decoder_internal.h"
#include "external_commands.h"
#include "external_process.h"
#include "crop_selection_model.h"

#include <array>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <cstdio>
#include <sys/resource.h>
#include <sys/wait.h>
#include <thread>
#include <zlib.h>

extern "C" {
#include <jpeglib.h>
}

#if JPEGVIEW_HAVE_TIFF
extern "C" {
#include <tiffio.h>
}
#endif

namespace {

void TestOpenWithMimeMappingsForSupportedFormats() {
	const std::vector<std::pair<std::string, std::string>> formats = {
		{".jpe", "image/jpeg"}, {".apng", "image/apng"},
		{".pbm", "image/x-portable-bitmap"}, {".pam", "image/x-portable-arbitrarymap"},
		{".qoi", "image/qoi"}, {".tif", "image/tiff"}, {".tiff", "image/tiff"},
		{".heic", "image/heif"}, {".heif", "image/heif"}, {".hif", "image/heif"},
		{".avif", "image/avif"}, {".avifs", "image/avif"}, {".jxl", "image/jxl"},
		{".jxr", "image/jxr"}, {".wdp", "image/jxr"}, {".hdp", "image/jxr"},
		{".mdp", "image/jxr"}, {".kra", "application/x-krita"},
		{".pef", "image/x-pentax-pef"}, {".dng", "image/x-adobe-dng"},
		{".crw", "image/x-canon-crw"}, {".nef", "image/x-nikon-nef"},
		{".cr2", "image/x-canon-cr2"}, {".mrw", "image/x-minolta-mrw"},
		{".rw2", "image/x-panasonic-rw2"}, {".orf", "image/x-olympus-orf"},
		{".x3f", "image/x-sigma-x3f"}, {".arw", "image/x-sony-arw"},
		{".kdc", "image/x-kodak-kdc"}, {".nrw", "image/x-nikon-nrw"},
		{".dcr", "image/x-kodak-dcr"}, {".sr2", "image/x-sony-sr2"},
		{".raf", "image/x-fuji-raf"}, {".cr3", "image/x-canon-cr3"},
		{".raw", "image/x-panasonic-rw"},
		{".kc2", "image/x-dcraw"}, {".erf", "image/x-dcraw"},
		{".3fr", "image/x-dcraw"}, {".mef", "image/x-dcraw"},
		{".mos", "image/x-dcraw"}, {".mdc", "image/x-dcraw"},
		{".iiq", "image/x-dcraw"}, {".rwl", "image/x-dcraw"},
	};
	TemporaryDirectory temporary;
	const fs::path dataHome = temporary.path() / "data";
	fs::create_directories(dataHome / "applications");
	fs::create_directories(temporary.path() / "system");
	ScopedEnvironment dataHomeEnvironment("XDG_DATA_HOME", dataHome.string());
	ScopedEnvironment dataDirsEnvironment("XDG_DATA_DIRS", (temporary.path() / "system").string());
	WriteText(dataHome / "applications" / "all-images.desktop",
		"[Desktop Entry]\nType=Application\nName=Image Viewer\nExec=test-viewer %f\nMimeType=*/*;\n");
	for (const auto& format : formats) {
		Expect(jpegview_linux::IsSupportedImagePath("image" + format.first) &&
			jpegview_linux::MimeTypeForExtension(format.first) == format.second,
			"supported format has no correct Open-with MIME mapping: " + format.first);
		const auto applications = jpegview_linux::DiscoverOpenWithApplications(format.first);
		Expect(applications.size() == 1 && applications.front().name == "Image Viewer",
			"matching desktop application was not discovered for " + format.first);
	}
	Expect(jpegview_linux::MimeTypeForExtension(".unknown").empty() &&
		jpegview_linux::MimeTypeForExtension("").empty() &&
		jpegview_linux::DiscoverOpenWithApplications(".unknown").empty(),
		"unknown image suffix acquired an Open-with MIME mapping");
	Expect(jpegview_linux::MimeTypeMatches("image/heic;", "image/heif") &&
		jpegview_linux::MimeTypeMatches("image/heif;", "image/heic"),
		"HEIC and HEIF MIME aliases did not match desktop applications");
	jpegview_linux::DesktopApplicationDiscovery discovery;
	discovery.Request(".unknown");
	discovery.Cancel();
	const auto generation = discovery.Request(".jpg");
	std::optional<jpegview_linux::DesktopApplicationDiscovery::Result> ready;
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
	while (!ready && std::chrono::steady_clock::now() < deadline) {
		ready = discovery.TakeReady();
		std::this_thread::yield();
	}
	Expect(ready && ready->generation == generation && !ready->failed &&
		ready->applications.size() == 1 && ready->applications.front().name == "Image Viewer",
		"desktop application worker published the wrong menu generation or MIME type");
	discovery.Request(".png");
	discovery.Stop();
	Expect(!discovery.TakeReady() && discovery.Request(".jpg") == 0,
		"desktop application discovery published after closing");
}

std::vector<std::uint8_t> MakeSvgz(const std::string& document) {
	z_stream stream{};
	if (deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED,
		MAX_WBITS + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK) return {};
	std::vector<std::uint8_t> compressed(static_cast<std::size_t>(
		deflateBound(&stream, static_cast<uLong>(document.size()))));
	stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(document.data()));
	stream.avail_in = static_cast<uInt>(document.size());
	stream.next_out = compressed.data();
	stream.avail_out = static_cast<uInt>(compressed.size());
	const int status = deflate(&stream, Z_FINISH);
	const std::size_t written = compressed.size() - stream.avail_out;
	deflateEnd(&stream);
	if (status != Z_STREAM_END) return {};
	compressed.resize(written);
	return compressed;
}

std::string MakeSvgWithExternalDoctype() {
	return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
		"<!DOCTYPE svg PUBLIC \"-//W3C//DTD SVG 1.1//EN\"\n"
		"  \"http://www.w3.org/Graphics/SVG/1.1/DTD/svg11.dtd\">\n"
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"4\" height=\"2\">"
		"<rect width=\"4\" height=\"2\" fill=\"#336699\"/></svg>";
}

void TestImageContentFormatDetection() {
	using jpegview_linux::DetectImageContent;
	using jpegview_linux::ImageContentFormat;
	const auto expect = [](const std::vector<std::uint8_t>& bytes,
		ImageContentFormat expected, const char* label) {
		Expect(DetectImageContent(bytes.data(), bytes.size()) == expected,
			std::string("content signature was not identified as ") + label);
	};
	expect({0xff, 0xd8, 0xff}, ImageContentFormat::Jpeg, "JPEG");
	expect({0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a},
		ImageContentFormat::Png, "PNG");
	expect({0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a,
		0, 0, 0, 8, 'a', 'c', 'T', 'L'}, ImageContentFormat::Apng, "APNG");
	expect({'G', 'I', 'F', '8', '9', 'a'}, ImageContentFormat::Gif, "GIF");
	expect({'B', 'M'}, ImageContentFormat::Bmp, "BMP");
	expect({'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P'},
		ImageContentFormat::WebP, "WebP");
	expect({'I', 'I', '*', 0}, ImageContentFormat::Tiff, "TIFF");
	expect({'I', 'I', '*', 0, 0, 0, 0, 0, 'C', 'R', 2, 0},
		ImageContentFormat::Raw, "CR2 RAW");
	expect({'I', 'I', 0x1a, 0, 0, 0, 'H', 'E', 'A', 'P', 'C', 'C', 'D', 'R'},
		ImageContentFormat::Raw, "CRW RAW");
	expect({'F', 'O', 'V', 'b'}, ImageContentFormat::Raw, "X3F RAW");
	expect({0, 0, 0, 24, 'f', 't', 'y', 'p', 'a', 'v', 'i', 'f', 0, 0, 0, 0,
		'a', 'v', 'i', 'f', 'm', 'i', 'f', '1'}, ImageContentFormat::Avif, "AVIF");
	expect({0, 0, 0, 24, 'f', 't', 'y', 'p', 'h', 'e', 'i', 'c', 0, 0, 0, 0,
		'h', 'e', 'i', 'c', 'm', 'i', 'f', '1'}, ImageContentFormat::Heif, "HEIF");
	expect({0xff, 0x0a}, ImageContentFormat::JpegXl, "JPEG XL");
	expect({'I', 'I', 0xbc, 1}, ImageContentFormat::JpegXr, "JPEG XR");
	expect({'8', 'B', 'P', 'S'}, ImageContentFormat::Psd, "PSD");
	expect({'P', '6', '\n'}, ImageContentFormat::Pnm, "PNM");
	expect({'q', 'o', 'i', 'f'}, ImageContentFormat::Qoi, "QOI");
	const std::string svg = "<?xml version=\"1.0\"?>\n<!-- SVG fixture -->\n"
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"4\" height=\"2\">";
	const std::vector<std::uint8_t> svgBytes(svg.begin(), svg.end());
	expect(svgBytes, ImageContentFormat::Svg, "SVG XML");
	const std::string svgWithDoctype = MakeSvgWithExternalDoctype();
	const std::vector<std::uint8_t> svgDoctypeBytes(svgWithDoctype.begin(),
		svgWithDoctype.end());
	expect(svgDoctypeBytes, ImageContentFormat::Svg,
		"SVG XML with an external SVG 1.1 document type");
	expect(MakeSvgz(svg), ImageContentFormat::Svgz, "SVGZ gzip");
	expect({0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 24, 0},
		ImageContentFormat::Tga, "TGA");
	expect({'n', 'o', 't', ' ', 'a', 'n', ' ', 'i', 'm', 'a', 'g', 'e'},
		ImageContentFormat::Unknown, "unknown content");
	TemporaryDirectory temporary;
	const fs::path canceledProbe = temporary.path() / "probe.png";
	WriteBytes(canceledProbe, {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a});
	Expect(jpegview_linux::ReadImageContentFormat(canceledProbe, [] { return false; }) ==
		ImageContentFormat::Unknown,
		"content probing ignored cancellation before reading a source");
}

void TestSvgAndSvgzDecoding() {
	TemporaryDirectory temporary;
	const std::string vectorDocument =
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"4\" height=\"2\" "
		"viewBox=\"0 0 4 2\"><rect width=\"2\" height=\"2\" fill=\"#ff0000\"/>"
		"<rect x=\"2\" width=\"2\" height=\"2\" fill=\"#0000ff\" "
		"fill-opacity=\"0.5\"/></svg>";
	const fs::path wrongExtension = temporary.path() / "vector.data";
	WriteText(wrongExtension, vectorDocument);
	Expect(!jpegview_linux::IsSupportedImagePath(wrongExtension) &&
		jpegview_linux::ReadImageContentFormat(wrongExtension) ==
			jpegview_linux::ImageContentFormat::Svg,
		"SVG content detection incorrectly depends on the file extension");
	Expect(jpegview_linux::IsSupportedImagePath(temporary.path() / "vector.SVG"),
		"SVG extension is not included in ordinary image lists");
	const fs::path externalDoctypePath = temporary.path() / "matplotlib.svg";
	WriteText(externalDoctypePath, MakeSvgWithExternalDoctype());
	Expect(jpegview_linux::ReadImageContentFormat(externalDoctypePath) ==
		jpegview_linux::ImageContentFormat::Svg,
		"SVG with a standard external doctype was not recognized by content detection");

#if JPEGVIEW_HAVE_SVG
	const fs::path mislabeledSvg = temporary.path() / "vector.jpg";
	WriteText(mislabeledSvg, vectorDocument);
	int detectedSvgWidth = 0;
	int detectedSvgHeight = 0;
	bool detectedSvgFormat = false;
	std::string dimensionsError;
	Expect(jpegview_linux::ReadSourceDimensions(mislabeledSvg, detectedSvgWidth,
		detectedSvgHeight, dimensionsError, {}, &detectedSvgFormat) &&
		detectedSvgFormat && detectedSvgWidth == 4 && detectedSvgHeight == 2,
		"JPEG-suffixed SVG content did not retain its detected vector source format");
	int width = 0;
	int height = 0;
	std::string error;
	const fs::path vectorPath = temporary.path() / "vector.svg";
	WriteText(vectorPath, vectorDocument);
	Expect(jpegview_linux::ReadSvgDimensions(vectorPath, width, height, error) &&
		width == 4 && height == 2,
		"SVG dimensions were not read from its intrinsic geometry: " + error);
	DecodedImage decoded;
	Expect(jpegview_linux::DecodeImage(wrongExtension, decoded, error) &&
		decoded.frames.size() == 1 && decoded.frames[0].width == 4 &&
		decoded.frames[0].height == 2 && decoded.isSvg,
		"content-detected SVG did not decode from a wrong extension: " + error);
	DecodedImage doctypeDecoded;
	Expect(jpegview_linux::DecodeImage(externalDoctypePath, doctypeDecoded, error) &&
		doctypeDecoded.isSvg && doctypeDecoded.frames.size() == 1 &&
		doctypeDecoded.frames.front().width == 4 &&
		doctypeDecoded.frames.front().height == 2,
		"SVG with a standard external document type did not decode: " + error);
	const fs::path internalEntityPath = temporary.path() / "internal-entity.svg";
	WriteText(internalEntityPath,
		"<!DOCTYPE svg [<!ENTITY unsafe \"external-data\">]>"
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"4\" height=\"2\">"
		"<text>&unsafe;</text></svg>");
	DecodedImage internalEntityDecoded;
	Expect(!jpegview_linux::DecodeImage(internalEntityPath, internalEntityDecoded, error),
		"SVG internal document type subsets and entities were accepted");
	const auto& pixels = decoded.frames[0].bgra;
	Expect(pixels[0] == 0 && pixels[1] == 0 && pixels[2] == 255 && pixels[3] == 255 &&
		pixels[8] >= 250 && pixels[9] == 0 && pixels[10] == 0 &&
		pixels[11] >= 127 && pixels[11] <= 128,
		"SVG rasterization did not publish straight-alpha BGRA pixels");
	const auto directRequest = jpegview_linux::MakeSvgDisplayImageRequest(
		vectorPath, 4, 2, 40, 30, false);
	Expect(directRequest.Valid() && !directRequest.decoded &&
		directRequest.fileBackedFormat == jpegview_linux::FileBackedDisplayFormat::Svg,
		"SVG display request did not retain its file-backed vector source");
	const auto wrongExtensionDisplayRequest =
		jpegview_linux::MakeSvgDisplayImageRequest(wrongExtension, 4, 2,
			40, 20, false);
	jpegview_linux::DisplayImageCache wrongExtensionDisplay(1024 * 1024, 1);
	const auto wrongExtensionPrepared = wrongExtensionDisplay.RequestAndWait(
		wrongExtensionDisplayRequest);
	Expect(wrongExtensionDisplayRequest.Valid() && wrongExtensionPrepared &&
		wrongExtensionPrepared->width == 40 && wrongExtensionPrepared->height == 20,
		"content-detected SVG could not use the direct file-backed display path from a wrong extension");
	const auto decodedSvgRequest = jpegview_linux::MakeDisplayImageRequest(
		vectorPath, std::make_shared<const DecodedImage>(decoded), 0, 40, 20, false);
	Expect(decodedSvgRequest.Valid() && decodedSvgRequest.key != directRequest.key &&
		!jpegview_linux::CanReuseDisplayImageRepresentation(
			directRequest.cacheKey, decodedSvgRequest.cacheKey),
		"file-backed SVG rendering reused a cache key for source-raster preparation");
	auto svgRebuildSource = jpegview_linux::MakeSvgDisplayImageRequest(
		vectorPath, 4, 2, 40, 30, true, 7, {}, 1, true);
	svgRebuildSource.workClass = jpegview_linux::PerfWorkClass::FocusedPreview;
	svgRebuildSource.selectionGeneration = 42;
	const auto rebuiltSvgRequest = jpegview_linux::RebuildDisplayImageRequestAtTarget(
		svgRebuildSource, 20, 15);
	Expect(rebuiltSvgRequest.Valid() &&
		rebuiltSvgRequest.fileBackedFormat == jpegview_linux::FileBackedDisplayFormat::Svg &&
		!rebuiltSvgRequest.decoded && rebuiltSvgRequest.targetWidth == 20 &&
		rebuiltSvgRequest.targetHeight == 15 &&
		rebuiltSvgRequest.rotationQuarterTurns == 1 &&
		rebuiltSvgRequest.includeSpectrum && rebuiltSvgRequest.autoContrast &&
		rebuiltSvgRequest.priority == 7 &&
		rebuiltSvgRequest.workClass == jpegview_linux::PerfWorkClass::FocusedPreview &&
		rebuiltSvgRequest.selectionGeneration == 42 &&
		rebuiltSvgRequest.cacheKey.renderVectorAtTarget,
		"rebuilding a display request lost SVG format, pixel settings or scheduling metadata");
	const fs::path jpegRequestPath = temporary.path() / "request.jpeg";
	WriteText(jpegRequestPath, "request identity fixture");
	auto jpegRebuildSource = jpegview_linux::MakeJpegDisplayImageRequest(
		jpegRequestPath, 100, 50, 80, 40, false, 3);
	const auto rebuiltJpegRequest = jpegview_linux::RebuildDisplayImageRequestAtTarget(
		jpegRebuildSource, 40, 20);
	Expect(jpegRebuildSource.Valid() && rebuiltJpegRequest.Valid() &&
		rebuiltJpegRequest.fileBackedFormat == jpegview_linux::FileBackedDisplayFormat::Jpeg &&
		rebuiltJpegRequest.cacheKey.targetWidth == 40 &&
		rebuiltJpegRequest.cacheKey.targetHeight == 20 &&
		rebuiltJpegRequest.priority == 3,
		"display request reconstruction changed the existing JPEG request identity");
	const auto rebuiltDecodedRequest = jpegview_linux::RebuildDisplayImageRequestAtTarget(
		decodedSvgRequest, 20, 10);
	Expect(rebuiltDecodedRequest.Valid() &&
		rebuiltDecodedRequest.decoded == decodedSvgRequest.decoded &&
		rebuiltDecodedRequest.frameIndex == decodedSvgRequest.frameIndex &&
		!rebuiltDecodedRequest.cacheKey.renderVectorAtTarget,
		"display request reconstruction converted a decoded raster into a file-backed vector request");
	jpegview_linux::DisplayImageCache display(1024 * 1024, 1);
	const auto directPrepared = display.RequestAndWait(directRequest);
	Expect(directPrepared && directPrepared->width == 40 && directPrepared->height == 20 &&
		directPrepared->bgra.size() == 40u * 20u * 4u &&
		directPrepared->source.Metadata().hasDimensions &&
		directPrepared->source.Metadata().width == 4 &&
		directPrepared->source.Metadata().height == 2,
		"SVG display preparation did not rasterize directly at fitted target resolution");
	DecodedImage noUpscaleSvg;
	int noUpscaleSourceWidth = 0;
	int noUpscaleSourceHeight = 0;
	Expect(jpegview_linux::DecodeSvgForDisplay(vectorPath, 40, 30, noUpscaleSvg,
		noUpscaleSourceWidth, noUpscaleSourceHeight, error, {}, false) &&
		noUpscaleSvg.frames.size() == 1 && noUpscaleSvg.frames.front().width == 4 &&
		noUpscaleSvg.frames.front().height == 2 && noUpscaleSourceWidth == 4 &&
		noUpscaleSourceHeight == 2,
		"SVG thumbnail rendering enlarged a source that already fits its requested bounds");
	const auto rotatedSvgRequest = jpegview_linux::MakeSvgDisplayImageRequest(
		vectorPath, 4, 2, 20, 40, false, 0, {}, 1);
	const auto rotatedSvg = display.RequestAndWait(rotatedSvgRequest);
	Expect(rotatedSvg && rotatedSvg->width == 20 && rotatedSvg->height == 40 &&
		rotatedSvg->rotationQuarterTurns == 1,
		"file-backed SVG rendering did not rotate into the requested final dimensions");
	const auto histogramSvgRequest = jpegview_linux::MakeSvgDisplayImageRequest(
		vectorPath, 4, 2, 40, 30, false, 0, {}, 0, true);
	const auto histogramSvg = display.RequestAndWait(histogramSvgRequest);
	Expect(histogramSvg && histogramSvg->width == 40 && histogramSvg->height == 20 &&
		histogramSvg->spectrum && histogramSvg->bgra == directPrepared->bgra,
		"SVG histogram preparation did not retain the direct target-rendered pixels");
	const fs::path fineDetailPath = temporary.path() / "fine-detail.svg";
	std::string fineDetailDocument =
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"4\" height=\"1\" "
		"viewBox=\"0 0 4 1\"><rect width=\"4\" height=\"1\" fill=\"white\"/>";
	for (int stripe = 0; stripe < 40; stripe += 2) {
		fineDetailDocument += "<rect x=\"" + std::to_string(stripe / 10) + "." +
			std::to_string(stripe % 10) +
			"\" width=\"0.05\" height=\"1\" fill=\"black\"/>";
	}
	fineDetailDocument += "</svg>";
	WriteText(fineDetailPath, fineDetailDocument);
	const auto fineDetailPlain = display.RequestAndWait(
		jpegview_linux::MakeSvgDisplayImageRequest(fineDetailPath, 4, 1,
			80, 20, false));
	const auto fineDetailHistogram = display.RequestAndWait(
		jpegview_linux::MakeSvgDisplayImageRequest(fineDetailPath, 4, 1,
			80, 20, false, 0, {}, 0, true));
	std::size_t fineDetailTransitions = 0;
	if (fineDetailPlain) {
		const auto isBlack = [&fineDetailPlain](int x) {
			return fineDetailPlain->bgra[static_cast<std::size_t>(x) * 4 + 2] < 128;
		};
		for (int x = 1; x < fineDetailPlain->width; ++x) {
			if (isBlack(x) != isBlack(x - 1)) ++fineDetailTransitions;
		}
	}
	Expect(fineDetailPlain && fineDetailHistogram && fineDetailHistogram->spectrum &&
		fineDetailHistogram->bgra == fineDetailPlain->bgra &&
		fineDetailTransitions >= 30,
		"SVG histogram preparation enlarged a low-resolution intrinsic raster instead of preserving fine vector detail");
	const jpegview_linux::DisplayImageTarget boundedSvgTarget =
		jpegview_linux::BoundSvgDisplayTarget(100000, 100000);
	Expect(boundedSvgTarget.width > 0 && boundedSvgTarget.height > 0 &&
		boundedSvgTarget.width <= 65535 && boundedSvgTarget.height <= 65535 &&
		static_cast<std::uint64_t>(boundedSvgTarget.width) * boundedSvgTarget.height <=
			100ull * 1024ull * 1024ull,
		"SVG display target was not bounded by decoder pixel limits");

	const fs::path physicalUnits = temporary.path() / "physical.svg";
	WriteText(physicalUnits,
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"2in\" height=\"25.4mm\"/>");
	Expect(jpegview_linux::ReadSvgDimensions(physicalUnits, width, height, error) &&
		width == 192 && height == 96,
		"SVG physical units were not converted at 96 DPI: " + error);
	const fs::path fontRelative = temporary.path() / "font-relative.svg";
	WriteText(fontRelative,
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10em\" height=\"5em\" "
		"font-size=\"20\"/>");
	Expect(jpegview_linux::ReadSvgDimensions(fontRelative, width, height, error) &&
		width == 200 && height == 100,
		"SVG font-relative dimensions ignored the computed root font size: " + error);
	const fs::path mixedFontUnits = temporary.path() / "mixed-font-units.svg";
	WriteText(mixedFontUnits,
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10em\" height=\"25px\" "
		"font-size=\"20\"/>");
	Expect(jpegview_linux::ReadSvgDimensions(mixedFontUnits, width, height, error) &&
		width == 200 && height == 25,
		"mixed SVG font-relative and pixel dimensions were not resolved by librsvg: " + error);
	const fs::path viewBoxOnly = temporary.path() / "viewbox.svg";
	WriteText(viewBoxOnly,
		"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 400 200\"/>");
	Expect(jpegview_linux::ReadSvgDimensions(viewBoxOnly, width, height, error) &&
		width == 400 && height == 200,
		"SVG viewBox did not provide the fallback intrinsic dimensions: " + error);
	const fs::path oneDimension = temporary.path() / "one-dimension.svg";
	WriteText(oneDimension,
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"120\" height=\"100%\" "
		"viewBox=\"0 0 200 100\"/>");
	Expect(jpegview_linux::ReadSvgDimensions(oneDimension, width, height, error) &&
		width == 120 && height == 60,
		"SVG percentage dimensions were not derived from the viewBox aspect ratio: " + error);
	const fs::path defaultSize = temporary.path() / "default.svg";
	WriteText(defaultSize, "<svg xmlns=\"http://www.w3.org/2000/svg\"><circle r=\"2\"/></svg>");
	Expect(jpegview_linux::ReadSvgDimensions(defaultSize, width, height, error) &&
		width == 300 && height == 150,
		"SVG without dimensions did not use the default viewport size: " + error);
	const fs::path tooLarge = temporary.path() / "too-large.svg";
	WriteText(tooLarge,
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"65536\" height=\"1\"/>");
	Expect(!jpegview_linux::ReadSvgDimensions(tooLarge, width, height, error) &&
		width == 0 && height == 0,
		"SVG dimensions above the decoder limit were accepted");

	const fs::path svgzPath = temporary.path() / "compressed.svgz";
	const std::vector<std::uint8_t> compressed = MakeSvgz(vectorDocument);
	Expect(!compressed.empty(), "could not create SVGZ test document");
	WriteBytes(svgzPath, compressed);
	Expect(jpegview_linux::ReadImageContentFormat(svgzPath) ==
		jpegview_linux::ImageContentFormat::Svgz &&
		jpegview_linux::ReadSvgDimensions(svgzPath, width, height, error) &&
		width == 4 && height == 2,
		"valid SVGZ content did not decompress to SVG geometry: " + error);
	Expect(jpegview_linux::DecodeImage(svgzPath, decoded, error) &&
		decoded.frames.size() == 1 && decoded.frames[0].width == 4,
		"valid SVGZ content did not decode: " + error);
	const fs::path truncatedSvgz = temporary.path() / "truncated.svgz";
	std::vector<std::uint8_t> truncated = compressed;
	truncated.resize(truncated.size() - 4);
	WriteBytes(truncatedSvgz, truncated);
	Expect(!jpegview_linux::DecodeImage(truncatedSvgz, decoded, error) &&
		decoded.frames.empty(), "truncated SVGZ input was accepted");
	const fs::path badCrcSvgz = temporary.path() / "bad-crc.svgz";
	std::vector<std::uint8_t> badCrc = compressed;
	badCrc[badCrc.size() - 8] ^= 0x80;
	WriteBytes(badCrcSvgz, badCrc);
	Expect(!jpegview_linux::DecodeImage(badCrcSvgz, decoded, error) &&
		decoded.frames.empty(), "SVGZ with a bad gzip checksum was accepted");
	std::vector<std::uint8_t> concatenated = compressed;
	concatenated.insert(concatenated.end(), compressed.begin(), compressed.end());
	const fs::path concatenatedSvgz = temporary.path() / "concatenated.svgz";
	WriteBytes(concatenatedSvgz, concatenated);
	Expect(!jpegview_linux::DecodeImage(concatenatedSvgz, decoded, error) &&
		decoded.frames.empty(), "concatenated SVGZ gzip members were accepted");

	const std::vector<std::string> rejectedDocuments = {
		"<!DOCTYPE svg [<!ENTITY x SYSTEM 'file:///etc/passwd'>]>"
		"<svg xmlns=\"http://www.w3.org/2000/svg\"><text>&x;</text></svg>",
		"<svg xmlns=\"http://www.w3.org/2000/svg\"><image href=\"file:///etc/passwd\"/></svg>",
		"<svg xmlns=\"http://www.w3.org/2000/svg\"><style>rect { fill: url(https://example.com/x) }</style></svg>",
		"<?xml-stylesheet href=\"file:///tmp/style.css\"?>"
		"<svg xmlns=\"http://www.w3.org/2000/svg\"/>"
	};
	for (std::size_t index = 0; index < rejectedDocuments.size(); ++index) {
		const fs::path unsafe = temporary.path() / ("unsafe-" + std::to_string(index) + ".svg");
		WriteText(unsafe, rejectedDocuments[index]);
		const bool unsafeDecoded = jpegview_linux::DecodeImage(unsafe, decoded, error);
		Expect(!unsafeDecoded && decoded.frames.empty(),
			"SVG external resource or entity policy was not enforced for case " +
			std::to_string(index) + " (decoded=" + std::to_string(unsafeDecoded) +
			", error=" + error + ")");
	}
	const fs::path localReference = temporary.path() / "local-reference.svg";
	WriteText(localReference,
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"2\" height=\"1\">"
		"<defs><linearGradient id=\"g\"><stop stop-color=\"red\"/></linearGradient></defs>"
		"<rect width=\"2\" height=\"1\" fill=\"url(#g)\"/></svg>");
	Expect(jpegview_linux::DecodeImage(localReference, decoded, error) &&
		decoded.frames.size() == 1,
		"SVG local fragment resources were rejected: " + error);
	const auto canceledContext = jpegview_linux::MakePathWorkContext(vectorPath,
		jpegview_linux::SourceWorkPriority::Foreground, [] { return false; });
	Expect(!jpegview_linux::DecodeImage(vectorPath, decoded, error, canceledContext) &&
		decoded.frames.empty() && error.find("cancel") != std::string::npos,
		"SVG decode ignored cancellation before parsing");
#else
	DecodedImage decoded;
	std::string error;
	Expect(!jpegview_linux::DecodeImage(wrongExtension, decoded, error) &&
		decoded.frames.empty() && error.find("support is not available") != std::string::npos,
		"build without librsvg did not report the unavailable SVG codec");
#endif
}

void TestImageWriterDecoderRoundTrips() {
	TemporaryDirectory temporary;
	const std::vector<std::uint8_t> pixels = TestPixels();
	ImageWriteOptions options;
	options.jpegQuality = 100;
	options.webpQuality = 100;

	struct FormatCase {
		const char* extension;
		bool exactRgb;
		bool exactAlpha;
		bool hasTransparency;
	};
	const std::vector<FormatCase> formats = {
		{".png", true, true, true},
		{".bmp", true, false, true},
		{".tga", true, true, true},
		{".ppm", true, false, false},
		{".qoi", true, true, true},
		{".psd", true, false, false},
		{".jpg", false, false, false},
	};
	for (const FormatCase& format : formats) {
		const fs::path filename = temporary.path() / ("roundtrip" + std::string(format.extension));
		std::string error;
		Expect(jpegview_linux::WriteImage(filename, pixels.data(), 2, 2, options, error),
			"cannot write " + filename.extension().string() + ": " + error);
		ExpectDecoded(filename, pixels, format.exactRgb, format.exactAlpha,
			format.hasTransparency);
		if (std::string(format.extension) == ".jpg") {
			int mcuWidth = 0;
			int mcuHeight = 0;
			Expect(jpegview_linux::ReadJpegMcuSize(filename, mcuWidth, mcuHeight, error) &&
				mcuWidth >= 8 && mcuHeight >= 8 && mcuWidth % 8 == 0 && mcuHeight % 8 == 0,
				"JPEG MCU dimensions were not read from the sampling factors");
			Expect(!jpegview_linux::ReadJpegMcuSize(temporary.path() / "missing.jpg",
				mcuWidth, mcuHeight, error), "JPEG MCU reader accepted a missing file");
			const fs::path malformed = temporary.path() / "malformed.jpg";
			WriteText(malformed, "not a JPEG image");
			Expect(!jpegview_linux::ReadJpegMcuSize(malformed, mcuWidth, mcuHeight, error),
				"JPEG MCU reader accepted a malformed file");
		}
	}
	std::vector<std::uint8_t> opaquePixels = pixels;
	for (std::size_t alpha = 3; alpha < opaquePixels.size(); alpha += 4) opaquePixels[alpha] = 255;
	const fs::path opaquePng = temporary.path() / "opaque.png";
	std::string opaqueError;
	Expect(jpegview_linux::WriteImage(opaquePng, opaquePixels.data(), 2, 2, options, opaqueError),
		"cannot write opaque PNG: " + opaqueError);
	ExpectDecoded(opaquePng, opaquePixels, true, true, false);
	const fs::path colorKeyPng = temporary.path() / "color-key.png";
	WriteBytes(colorKeyPng, MakeTransparentColorKeyPng());
	ExpectDecoded(colorKeyPng,
		{0, 0, 255, 0, 0, 255, 0, 255, 0, 255, 0, 255, 0, 0, 255, 0},
		true, true, true);

	const fs::path uppercase = temporary.path() / "uppercase.PNG";
	std::string error;
	Expect(jpegview_linux::WriteImage(uppercase, pixels.data(), 2, 2, options, error),
		"uppercase extension was not accepted by the writer: " + error);
	ExpectDecoded(uppercase, pixels, true, true, true);

	struct OptionalFormatCase {
		const char* extension;
		int dimension;
	};
	const std::vector<OptionalFormatCase> optionalFormats = {
#if JPEGVIEW_HAVE_GIF
		{".gif", 2},
#endif
#if JPEGVIEW_HAVE_TIFF
		{".tiff", 2},
#endif
#if JPEGVIEW_HAVE_WEBP
		{".webp", 2},
#endif
#if JPEGVIEW_HAVE_HEIF
		// Ubuntu 20.04's libheif/x265 encoder cannot encode a 2x2 image.
		// Exercise the codec with a realistic size while keeping the other
		// optional format tests sensitive to tiny-image regressions.
		{".heic", 64},
#endif
#if JPEGVIEW_HAVE_AVIF
		{".avif", 2},
#endif
#if JPEGVIEW_HAVE_JXL
		{".jxl", 2},
#endif
	};
	for (const OptionalFormatCase& format : optionalFormats) {
		const fs::path filename = temporary.path() / ("optional" + std::string(format.extension));
		std::vector<std::uint8_t> optionalPixels(
			static_cast<std::size_t>(format.dimension) * format.dimension * 4);
		for (int y = 0; y < format.dimension; ++y) {
			for (int x = 0; x < format.dimension; ++x) {
				const std::size_t target = (static_cast<std::size_t>(y) * format.dimension + x) * 4;
				const std::size_t source = (static_cast<std::size_t>(y % 2) * 2 + x % 2) * 4;
				std::copy_n(pixels.data() + source, 4, optionalPixels.data() + target);
			}
		}
		error.clear();
		Expect(jpegview_linux::WriteImage(filename, optionalPixels.data(), format.dimension,
			format.dimension, options, error),
			"cannot write optional " + filename.extension().string() + ": " + error);
		DecodedImage decoded;
		error.clear();
		Expect(jpegview_linux::DecodeImage(filename, decoded, error),
			"cannot decode optional " + filename.extension().string() + ": " + error);
		Expect(decoded.frames.size() == 1 && decoded.frames.front().width == format.dimension &&
			decoded.frames.front().height == format.dimension,
			"optional format returned incorrect decoded dimensions");
		const auto expectCancelled = [&](auto decoder, int cancelAt, const char* codec) {
			int checks = 0;
			const jpegview_linux::WorkContext context = jpegview_linux::MakePathWorkContext(
				filename, jpegview_linux::SourceWorkPriority::Foreground, [&] {
					return ++checks < cancelAt;
				});
			DecodedImage partial;
			std::string cancellationError;
			Expect(!decoder(filename, partial, cancellationError, context) &&
				cancellationError == "source work was cancelled" && checks == cancelAt &&
				partial.frames.empty(),
				std::string(codec) + " decoder did not stop cleanly at its cancellation checkpoint");
		};
#if JPEGVIEW_HAVE_WEBP
		if (std::string(format.extension) == ".webp") {
			expectCancelled(jpegview_linux::decoder_detail::DecodeWebP, 6, "WebP");
		}
#endif
#if JPEGVIEW_HAVE_HEIF
		if (std::string(format.extension) == ".heic") {
			expectCancelled(jpegview_linux::decoder_detail::DecodeHeif, 2, "HEIF");
		}
#endif
#if JPEGVIEW_HAVE_AVIF
		if (std::string(format.extension) == ".avif") {
			expectCancelled(jpegview_linux::decoder_detail::DecodeAvif, 2, "AVIF");
		}
#endif
#if JPEGVIEW_HAVE_JXL
		if (std::string(format.extension) == ".jxl") {
			expectCancelled(jpegview_linux::decoder_detail::DecodeJxl, 4, "JPEG XL");
		}
#endif
	}

	const fs::path unknown = temporary.path() / "image.unknown";
	error.clear();
	Expect(!jpegview_linux::WriteImage(unknown, pixels.data(), 2, 2, options, error),
		"unknown output extension was accepted");
	Expect(error.find("unsupported output format") != std::string::npos,
		"unknown output extension returned an unhelpful error");
	error.clear();
	Expect(!jpegview_linux::WriteImage(temporary.path() / "invalid.png", pixels.data(), 0, 2, options, error),
		"invalid dimensions were accepted by the writer");
	Expect(!error.empty(), "invalid dimensions did not produce an error message");
}

void TestStbRejectsOversizedHeadersBeforePixelDecode() {
	TemporaryDirectory temporary;
	for (const auto& dimensions : {std::make_pair(65536u, 1u),
		std::make_pair(16384u, 16384u)}) {
		std::vector<std::uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
		std::vector<std::uint8_t> header;
		for (const std::uint32_t value : {dimensions.first, dimensions.second}) {
			header.insert(header.end(), {static_cast<std::uint8_t>(value >> 24),
				static_cast<std::uint8_t>(value >> 16),
				static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value)});
		}
		header.insert(header.end(), {8, 2, 0, 0, 0});
		AppendPngChunk(png, "IHDR", header);
		AppendPngChunk(png, "IEND", {});
		const fs::path filename = temporary.path() / "oversized.png";
		WriteBytes(filename, png);
		DecodedImage decoded;
		std::string error;
		Expect(!jpegview_linux::decoder_detail::DecodeStb(filename, decoded, error) &&
			decoded.frames.empty() && error == (dimensions.first > 65535 ?
				"image dimensions are not supported" : "image is too large"),
			"stb decoded the pixel payload before applying the viewer's dimension limits: " + error);
	}
}

void TestStbDecodeStopsWhenItsSourceIsCancelled() {
	TemporaryDirectory temporary;
	constexpr int width = 512;
	constexpr int height = 512;
	std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
	for (std::size_t pixel = 0; pixel < pixels.size() / 4; ++pixel) {
		pixels[pixel * 4] = static_cast<std::uint8_t>(pixel * 37u);
		pixels[pixel * 4 + 1] = static_cast<std::uint8_t>(pixel * 71u);
		pixels[pixel * 4 + 2] = static_cast<std::uint8_t>(pixel * 109u);
		pixels[pixel * 4 + 3] = 255;
	}
	const fs::path filename = temporary.path() / "cancel-stb.png";
	ImageWriteOptions options;
	std::string error;
	Expect(jpegview_linux::WriteImage(filename, pixels.data(), width, height,
		options, error), "cannot create STB cancellation fixture: " + error);
	constexpr int cancelAt = 12;
	int checks = 0;
	const jpegview_linux::WorkContext context = jpegview_linux::MakePathWorkContext(
		filename, jpegview_linux::SourceWorkPriority::Foreground, [&] {
			return ++checks < cancelAt;
		});
	DecodedImage partial;
	const bool decoded = jpegview_linux::decoder_detail::DecodeStb(filename,
		partial, error, context);
	Expect(!decoded && error == "source work was cancelled" && checks == cancelAt &&
		partial.frames.empty(), std::string("STB decoding or RGBA conversion ignored source cancellation: ") +
		"decoded=" + std::to_string(decoded) + ", error=" + error + ", checks=" +
		std::to_string(checks) + ", frames=" + std::to_string(partial.frames.size()));
}

void TestContentDispatchPreservesContainerPolicy() {
	TemporaryDirectory temporary;
	const std::vector<std::uint8_t> pixels = TestPixels();
	ImageWriteOptions options;
	std::string error;
	const fs::path pngWithProjectSuffix = temporary.path() / "png-content.kra";
	Expect(jpegview_linux::WriteImageWithFormat(pngWithProjectSuffix, ".png",
		pixels.data(), 2, 2, options, error), "cannot write PNG container-policy fixture: " + error);
	ExpectDecoded(pngWithProjectSuffix, pixels, true, true, true);
	const fs::path pngWithRawSuffix = temporary.path() / "png-content.nef";
	fs::copy_file(pngWithProjectSuffix, pngWithRawSuffix);
	ExpectDecoded(pngWithRawSuffix, pixels, true, true, true);
	for (const char* suffix : {".jpg", ".image-data"}) {
		const fs::path colorKeyPng = temporary.path() / ("color-key" + std::string(suffix));
		WriteBytes(colorKeyPng, MakeTransparentColorKeyPng());
		ExpectDecoded(colorKeyPng,
			{0, 0, 255, 0, 0, 255, 0, 255, 0, 255, 0, 255, 0, 0, 255, 0},
			true, true, true);
	}
#if JPEGVIEW_HAVE_TIFF
	const fs::path tiffWithRawSuffix = temporary.path() / "tiff-content.nef";
	Expect(jpegview_linux::WriteImageWithFormat(tiffWithRawSuffix, ".tiff",
		pixels.data(), 2, 2, options, error), "cannot write TIFF container-policy fixture: " + error);
	Expect(jpegview_linux::ReadImageContentFormat(tiffWithRawSuffix) ==
		jpegview_linux::ImageContentFormat::Tiff,
		"TIFF container-policy fixture did not have ambiguous TIFF magic");
	DecodedImage decoded;
	Expect(!jpegview_linux::DecodeImage(tiffWithRawSuffix, decoded, error) &&
		error.find("RAW") != std::string::npos,
		"ambiguous TIFF magic bypassed the RAW reader selected by a camera suffix");
#endif
}

#if JPEGVIEW_HAVE_WEBP
void AppendTestWebpChunk(std::vector<std::uint8_t>& output, const char* type,
	const std::vector<std::uint8_t>& payload) {
	output.insert(output.end(), type, type + 4);
	const std::uint32_t size = static_cast<std::uint32_t>(payload.size());
	output.push_back(static_cast<std::uint8_t>(size));
	output.push_back(static_cast<std::uint8_t>(size >> 8));
	output.push_back(static_cast<std::uint8_t>(size >> 16));
	output.push_back(static_cast<std::uint8_t>(size >> 24));
	output.insert(output.end(), payload.begin(), payload.end());
	if ((payload.size() & 1u) != 0) output.push_back(0);
}

std::vector<std::uint8_t> AddWebpExifOrientation(
	const std::vector<std::uint8_t>& encoded, int width, int height, int orientation) {
	Expect(encoded.size() >= 20 && encoded[0] == 'R' && encoded[1] == 'I' &&
		encoded[2] == 'F' && encoded[3] == 'F' && encoded[8] == 'W' &&
		encoded[9] == 'E' && encoded[10] == 'B' && encoded[11] == 'P',
		"orientation fixture source has no WebP RIFF header");
	std::vector<std::uint8_t> result(encoded.begin(), encoded.begin() + 12);
	std::vector<std::uint8_t> extendedHeader = {0x08, 0, 0, 0};
	for (int shift : {0, 8, 16}) {
		extendedHeader.push_back(static_cast<std::uint8_t>((width - 1) >> shift));
	}
	for (int shift : {0, 8, 16}) {
		extendedHeader.push_back(static_cast<std::uint8_t>((height - 1) >> shift));
	}
	AppendTestWebpChunk(result, "VP8X", extendedHeader);
	result.insert(result.end(), encoded.begin() + 12, encoded.end());
	const std::vector<std::uint8_t> tiff = {
		'I', 'I', 42, 0, 8, 0, 0, 0, 1, 0,
		0x12, 0x01, 3, 0, 1, 0, 0, 0,
		static_cast<std::uint8_t>(orientation), 0, 0, 0, 0, 0, 0, 0};
	AppendTestWebpChunk(result, "EXIF", tiff);
	const std::uint32_t riffSize = static_cast<std::uint32_t>(result.size() - 8);
	for (int byte = 0; byte < 4; ++byte) {
		result[4 + byte] = static_cast<std::uint8_t>(riffSize >> (byte * 8));
	}
	return result;
}

void TestPhotoSizedLossyVp8WebPDecode() {
	TemporaryDirectory temporary;
	constexpr int width = 1920;
	constexpr int height = 1280;
	std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
	for (int y = 0; y < height; ++y) {
		for (int x = 0; x < width; ++x) {
			const std::size_t offset = (static_cast<std::size_t>(y) * width + x) * 4;
			pixels[offset] = static_cast<std::uint8_t>(x * 255 / (width - 1));
			pixels[offset + 1] = static_cast<std::uint8_t>(y * 255 / (height - 1));
			pixels[offset + 2] = static_cast<std::uint8_t>((x + y) * 255 /
				(width + height - 2));
			pixels[offset + 3] = 255;
		}
	}
	ImageWriteOptions options;
	options.webpQuality = 82;
	const fs::path webpFilename = temporary.path() / "photo-sized-vp8.webp";
	std::string error;
	Expect(jpegview_linux::WriteImage(webpFilename, pixels.data(), width, height, options, error),
		"cannot write lossy VP8 WebP fixture: " + error);

	const std::vector<std::uint8_t> encoded = ReadBytes(webpFilename);
	Expect(encoded.size() >= 20 &&
		std::equal(encoded.begin(), encoded.begin() + 4, "RIFF") &&
		std::equal(encoded.begin() + 8, encoded.begin() + 12, "WEBP"),
		"lossy VP8 fixture did not contain a WebP RIFF container");
	bool hasVp8Chunk = false;
	for (std::size_t offset = 12; offset + 8 <= encoded.size();) {
		const std::uint32_t chunkSize = static_cast<std::uint32_t>(encoded[offset + 4]) |
			(static_cast<std::uint32_t>(encoded[offset + 5]) << 8) |
			(static_cast<std::uint32_t>(encoded[offset + 6]) << 16) |
			(static_cast<std::uint32_t>(encoded[offset + 7]) << 24);
		if (std::equal(encoded.begin() + static_cast<std::ptrdiff_t>(offset),
			encoded.begin() + static_cast<std::ptrdiff_t>(offset + 4), "VP8 ")) {
			hasVp8Chunk = true;
			break;
		}
		const std::size_t chunkBytes = static_cast<std::size_t>(chunkSize) + (chunkSize & 1u);
		if (chunkBytes > encoded.size() - offset - 8) break;
		offset += 8 + chunkBytes;
	}
	Expect(hasVp8Chunk, "photo-sized WebP fixture was not lossy VP8 encoding");

	const fs::path mislabeledFilename = temporary.path() / "photo-sized-vp8.jpg";
	fs::rename(webpFilename, mislabeledFilename);
	int jpegWidth = 0;
	int jpegHeight = 0;
	error.clear();
	Expect(!jpegview_linux::ReadJpegDimensions(mislabeledFilename, jpegWidth,
		jpegHeight, error) && jpegWidth == 0 && jpegHeight == 0,
		"WebP RIFF content was incorrectly accepted as a JPEG header");
	Expect(jpegview_linux::IsJpegPath(mislabeledFilename),
		"mislabeled fixture no longer exercises the JPEG-selected decode path");
	const fs::path unknownSuffixFilename = temporary.path() / "photo-sized-vp8.image-data";
	fs::copy_file(mislabeledFilename, unknownSuffixFilename);
	Expect(!jpegview_linux::IsSupportedImagePath(unknownSuffixFilename) &&
		jpegview_linux::ReadImageContentFormat(unknownSuffixFilename) ==
			jpegview_linux::ImageContentFormat::WebP,
		"content probing did not identify WebP independently of the file suffix");

	DecodedImage decoded;
	error.clear();
	Expect(jpegview_linux::DecodeImage(mislabeledFilename, decoded, error),
		"cannot decode lossy VP8 WebP stored in a JPEG-named file: " + error);
	Expect(decoded.frames.size() == 1 && decoded.frames.front().width == width &&
		decoded.frames.front().height == height &&
		decoded.frames.front().bgra.size() == pixels.size() &&
		!decoded.frames.front().hasTransparency && !decoded.animation,
		"photo-sized lossy VP8 WebP decoded with the wrong frame geometry or alpha state");
	int webpCancellationChecks = 0;
	const jpegview_linux::WorkContext webpCancellationContext =
		jpegview_linux::MakePathWorkContext(mislabeledFilename,
			jpegview_linux::SourceWorkPriority::Foreground, [&] {
				return ++webpCancellationChecks < 16;
			});
	DecodedImage cancelledWebp;
	Expect(!jpegview_linux::decoder_detail::DecodeWebP(mislabeledFilename,
		cancelledWebp, error, webpCancellationContext) &&
		error == "source work was cancelled" && webpCancellationChecks == 16 &&
		cancelledWebp.frames.empty(),
		"WebP row conversion ignored cancellation or published a partial frame");
	DecodedImage unknownSuffixDecoded;
	error.clear();
	Expect(jpegview_linux::DecodeImage(unknownSuffixFilename, unknownSuffixDecoded, error),
		"cannot decode WebP explicitly opened with an unknown suffix: " + error);
	Expect(unknownSuffixDecoded.frames.size() == 1 &&
		unknownSuffixDecoded.frames.front().width == width &&
		unknownSuffixDecoded.frames.front().height == height,
		"unknown-suffix WebP was decoded with the wrong dimensions");
	const jpegview_linux::DecodedFrame& frame = decoded.frames.front();
	const std::size_t sample = (static_cast<std::size_t>(height / 2) * width + width / 2) * 4;
	for (std::size_t channel = 0; channel < 3; ++channel) {
		Expect(std::abs(static_cast<int>(frame.bgra[sample + channel]) - 127) <= 20,
			"photo-sized lossy VP8 WebP decoded an incorrect center color sample");
	}
	Expect(frame.bgra[sample + 3] == 255,
		"opaque lossy VP8 WebP unexpectedly decoded a transparent center pixel");

	const fs::path orientedPath = temporary.path() / "oriented-vp8.webp";
	WriteBytes(orientedPath,
		AddWebpExifOrientation(ReadBytes(unknownSuffixFilename), width, height, 6));
	DecodedImage oriented;
	error.clear();
	Expect(jpegview_linux::DecodeImage(orientedPath, oriented, error) &&
		oriented.frames.size() == 1 && oriented.frames.front().width == height &&
		oriented.frames.front().height == width,
		"WebP decoder did not apply axis-swapping EXIF orientation: " + error);
	for (const std::pair<int, int>& point : {std::make_pair(17, 33),
		std::make_pair(500, 700)}) {
		const std::size_t sourceOffset =
			(static_cast<std::size_t>(point.second) * width + point.first) * 4;
		const std::size_t targetOffset =
			(static_cast<std::size_t>(point.first) * height +
			(height - 1 - point.second)) * 4;
		Expect(std::equal(frame.bgra.begin() + sourceOffset,
			frame.bgra.begin() + sourceOffset + 4,
			oriented.frames.front().bgra.begin() + targetOffset),
			"WebP EXIF orientation changed pixel colors or mapped them incorrectly");
	}

	DecodedImage displayDecoded;
	int sourceWidth = 0;
	int sourceHeight = 0;
	error.clear();
	Expect(jpegview_linux::DecodeJpegForDisplay(mislabeledFilename, 640, 480,
		displayDecoded, sourceWidth, sourceHeight, error),
		"JPEG display decode did not fall back to the RIFF/WEBP signature: " + error);
	Expect(sourceWidth == width && sourceHeight == height &&
		displayDecoded.frames.size() == 1 &&
		displayDecoded.frames.front().width == width &&
		displayDecoded.frames.front().height == height,
		"WebP display fallback lost the source dimensions or frame");
}
#else
void TestJpegNamedWebPReportsUnavailableCodec() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "webp-content.jpg";
	WriteBytes(filename, {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P'});
	DecodedImage decoded;
	std::string error;
	Expect(!jpegview_linux::DecodeImage(filename, decoded, error) &&
		error.find("WebP content detected") != std::string::npos &&
		error.find("not available") != std::string::npos,
		"JPEG-named WebP content did not report the missing optional WebP decoder");
}
#endif

void TestJpegWriterErrorRecovery() {
	TemporaryDirectory temporary;
	constexpr int dimension = 256;
	std::vector<std::uint8_t> pixels(static_cast<std::size_t>(dimension) * dimension * 4);
	std::uint32_t randomState = 31;
	for (std::uint8_t& value : pixels) {
		randomState = randomState * 1664525u + 1013904223u;
		value = static_cast<std::uint8_t>(randomState >> 24);
	}
	ImageWriteOptions options;
	options.jpegQuality = 95;
	std::string error;
	// Noise makes the JPEG larger than stdio's buffer, forcing libjpeg's own
	// write-error/longjmp path rather than a failure only at the final fclose.
	for (int attempt = 0; attempt < 2; ++attempt) {
		error.clear();
		Expect(!jpegview_linux::WriteImageWithFormat("/dev/full", ".jpg", pixels.data(),
			dimension, dimension, options, error) &&
			error.find("Output file write error") != std::string::npos,
			"JPEG output exhaustion did not return the libjpeg write failure");
	}
	const fs::path recovered = temporary.path() / "after-write-failure.jpg";
	error.clear();
	Expect(jpegview_linux::WriteImage(recovered, pixels.data(), dimension, dimension,
		options, error), "JPEG writing did not recover after output exhaustion: " + error);
	DecodedImage decoded;
	Expect(jpegview_linux::DecodeImage(recovered, decoded, error) &&
		decoded.frames.size() == 1 && decoded.frames.front().width == dimension &&
		decoded.frames.front().height == dimension,
		"JPEG written after output exhaustion was not a valid image: " + error);
}

void TestImageWritersRejectBufferedWriteFailure() {
	const std::vector<std::uint8_t> pixels = TestPixels();
	const ImageWriteOptions options;
	const std::vector<std::string> formats = {
		".bmp", ".tga", ".ppm", ".pgm", ".pbm", ".pam", ".qoi", ".psd",
#if JPEGVIEW_HAVE_WEBP
		".webp",
#endif
#if JPEGVIEW_HAVE_AVIF
		".avif",
#endif
#if JPEGVIEW_HAVE_JXL
		".jxl",
#endif
	};
	for (const std::string& format : formats) {
		std::string error;
		Expect(!jpegview_linux::WriteImageWithFormat("/dev/full", format,
			pixels.data(), 2, 2, options, error) && !error.empty(),
			"buffered " + format + " writer reported success after output exhaustion");
	}
}

#if JPEGVIEW_HAVE_TIFF
void TestTiffWriterRejectsFinalizationFailure() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "limited-output.tiff";
	const std::vector<std::uint8_t> pixels = TestPixels();
	const pid_t child = ::fork();
	Expect(child >= 0, "cannot start isolated TIFF output-limit test");
	if (child == 0) {
		std::signal(SIGXFSZ, SIG_IGN);
		const rlimit limit{8, 8};
		if (::setrlimit(RLIMIT_FSIZE, &limit) != 0) ::_exit(2);
		std::string error;
		const bool success = jpegview_linux::WriteImage(filename, pixels.data(),
			2, 2, {}, error);
		::_exit(success ? 3 : error.empty() ? 4 : 0);
	}
	int status = 0;
	pid_t waited = -1;
	do {
		waited = ::waitpid(child, &status, 0);
	} while (waited < 0 && errno == EINTR);
	Expect(waited == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
		"TIFF writer reported success or no error after its final strip/directory write failed");
	Expect(fs::file_size(filename) == 8,
		"TIFF finalization fixture did not permit just its initial eight-byte header");
}
#endif

void ExpectStaticFrame(const fs::path& filename, int width, int height,
	const std::vector<std::uint8_t>& expectedPixels) {
	DecodedImage decoded;
	std::string error;
	Expect(jpegview_linux::DecodeImage(filename, decoded, error),
		"cannot decode PNM fixture " + filename.filename().string() + ": " + error);
	Expect(!decoded.animation && decoded.frames.size() == 1, "PNM fixture was not decoded as a static image");
	Expect(decoded.frames.front().width == width && decoded.frames.front().height == height,
		"PNM fixture dimensions are incorrect for " + filename.filename().string());
	if (decoded.frames.front().bgra != expectedPixels) {
		std::ostringstream actual;
		for (std::uint8_t value : decoded.frames.front().bgra) actual << static_cast<int>(value) << ',';
		throw TestFailure("PNM fixture pixels are incorrect for " + filename.filename().string() +
			" (actual=" + actual.str() + ")");
	}
}

void TestPnmVariants() {
	TemporaryDirectory temporary;
	std::string error;
	WriteText(temporary.path() / "ascii.pgm", "P2\n# grayscale comment\n2 1\n255\n0 255\n");
	ExpectStaticFrame(temporary.path() / "ascii.pgm", 2, 1,
		{0, 0, 0, 255, 255, 255, 255, 255});
	WriteText(temporary.path() / "ascii.pbm", "P1\n2 1\n0 1\n");
	ExpectStaticFrame(temporary.path() / "ascii.pbm", 2, 1,
		{255, 255, 255, 255, 0, 0, 0, 255});

	WriteBytes(temporary.path() / "binary.pgm", {
		'P', '5', '\n', '2', ' ', '1', '\n', '6', '5', '5', '3', '5', '\n',
		0x00, 0x00, 0xff, 0xff});
	ExpectStaticFrame(temporary.path() / "binary.pgm", 2, 1,
		{0, 0, 0, 255, 255, 255, 255, 255});

	WriteBytes(temporary.path() / "bitmap.pbm", {
		'P', '4', '\n', '8', ' ', '1', '\n', 0xaa});
	std::vector<std::uint8_t> pbmExpected;
	for (int bit = 0; bit < 8; ++bit) {
		const std::uint8_t value = (bit % 2 == 0) ? 0 : 255;
		pbmExpected.insert(pbmExpected.end(), {value, value, value, 255});
	}
	ExpectStaticFrame(temporary.path() / "bitmap.pbm", 8, 1, pbmExpected);

	WriteText(temporary.path() / "ascii.ppm", "P3\n2 1\n255\n255 0 0   0 255 0\n");
	ExpectStaticFrame(temporary.path() / "ascii.ppm", 2, 1,
		{0, 0, 255, 255, 0, 255, 0, 255});

	WriteText(temporary.path() / "alpha.pam",
		"P7\nWIDTH 2\nHEIGHT 1\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n");
	std::ofstream alpha(temporary.path() / "alpha.pam", std::ios::binary | std::ios::app);
	alpha.write("\xff\x00\x00\xff\x00\xff\x00\x80", 8);
	alpha.close();
	ExpectStaticFrame(temporary.path() / "alpha.pam", 2, 1,
		{0, 0, 255, 255, 0, 255, 0, 128});
	const fs::path excessiveDepthPam = temporary.path() / "excessive-depth.pam";
	WriteText(excessiveDepthPam,
		"P7\nWIDTH 1\nHEIGHT 1\nDEPTH 2147483647\nMAXVAL 255\nENDHDR\n");
	DecodedImage invalidPam;
	Expect(!jpegview_linux::DecodeImage(excessiveDepthPam, invalidPam, error) &&
		error == "invalid PAM header" && invalidPam.frames.empty(),
		"PAM depth beyond the decoder's supported channel count was not rejected before sample sizing");

	constexpr std::size_t cancellationPixels = 8192;
	std::vector<std::uint8_t> largePgm = {
		'P', '5', '\n', '8', '1', '9', '2', ' ', '1', '\n', '2', '5', '5', '\n'};
	largePgm.resize(largePgm.size() + cancellationPixels, 0);
	const fs::path cancellablePgm = temporary.path() / "cancellable.pgm";
	WriteBytes(cancellablePgm, largePgm);
	int pgmChecks = 0;
	const jpegview_linux::WorkContext pgmContext = jpegview_linux::MakePathWorkContext(
		cancellablePgm, jpegview_linux::SourceWorkPriority::Foreground, [&] {
			return ++pgmChecks < 4;
		});
	DecodedImage cancelledPnm;
	Expect(!jpegview_linux::decoder_detail::DecodePnm(cancellablePgm,
		cancelledPnm, error, pgmContext) && error == "source work was cancelled" &&
		pgmChecks == 4 && cancelledPnm.frames.empty(),
		"PNM pixel conversion did not stop after cancellation at a bounded pixel batch");

	std::vector<std::uint8_t> largeQoi = {
		'q', 'o', 'i', 'f', 0, 0, 0x20, 0, 0, 0, 0, 1, 4, 0};
	largeQoi.insert(largeQoi.end(), 132, 0xfd); // 132 runs of 62 pixels.
	largeQoi.push_back(0xc7); // The final eight pixels.
	largeQoi.insert(largeQoi.end(), {0, 0, 0, 0, 0, 0, 0, 1});
	const fs::path cancellableQoi = temporary.path() / "cancellable.qoi";
	WriteBytes(cancellableQoi, largeQoi);
	int qoiChecks = 0;
	const jpegview_linux::WorkContext qoiContext = jpegview_linux::MakePathWorkContext(
		cancellableQoi, jpegview_linux::SourceWorkPriority::Foreground, [&] {
			return ++qoiChecks < 4;
		});
	DecodedImage cancelledQoi;
	Expect(!jpegview_linux::decoder_detail::DecodeQoi(cancellableQoi,
		cancelledQoi, error, qoiContext) && error == "source work was cancelled" &&
		qoiChecks == 4 && cancelledQoi.frames.empty(),
		"QOI pixel expansion did not stop after cancellation at a bounded pixel batch");

	int appendChecks = 0;
	jpegview_linux::WorkContext appendContext;
	appendContext.shouldContinue = [&] { return ++appendChecks < 2; };
	DecodedImage cancelledAppend;
	jpegview_linux::decoder_detail::AnimationFrameBudget appendBudget(cancelledAppend);
	const std::uint8_t rgba[] = {0, 0, 0, 255, 255, 255, 255, 255};
	Expect(!jpegview_linux::decoder_detail::AppendRGBA(cancelledAppend, 2, 1,
		rgba, 0, error, true, appendContext, appendBudget) &&
		error == "source work was cancelled" && cancelledAppend.frames.empty(),
		"RGBA append conversion did not stop when its owner was cancelled");
}

void TestDirectCodecSourceReadAttribution() {
	TemporaryDirectory temporary;
	const fs::path bitmap = temporary.path() / "tracked-bitmap.bmp";
	const std::vector<std::uint8_t> pixels = {
		10, 20, 30, 255, 40, 50, 60, 255,
		70, 80, 90, 255, 100, 110, 120, 255};
	ImageWriteOptions options;
	std::string error;
	Expect(jpegview_linux::WriteImage(bitmap, pixels.data(), 2, 2, options, error),
		"cannot create direct-reader BMP fixture: " + error);
	std::error_code sizeError;
	const std::uint64_t bitmapSize = fs::file_size(bitmap, sizeError);
	Expect(!sizeError && bitmapSize > 0, "cannot determine direct-reader BMP fixture size");
	DecodedImage decoded;
	bool decodedSuccessfully = false;
	std::thread worker([&] {
		jpegview_linux::PerfContextScope attribution(
			jpegview_linux::PerfWorkClass::FocusedPreview,
			jpegview_linux::PerfExecution::WorkerThread);
		decodedSuccessfully = jpegview_linux::DecodeImage(bitmap, decoded, error);
	});
	worker.join();
	Expect(decodedSuccessfully && decoded.frames.size() == 1 &&
		decoded.frames.front().width == 2 && decoded.frames.front().height == 2,
		"cannot decode direct-reader BMP fixture: " + error);
	// stb's header probe and decode can each refill their initial 128-byte
	// callback buffer. Keep the bound tight enough to rule out whole-file copies.
	Expect(HasCodecSourceReadTrace("stb", bitmapSize + 128),
		"stb direct-read trace did not report timed bytes under the focused-preview worker class");
}

#if JPEGVIEW_HAVE_JXR
void TestJxrFrameConversionPreservesDistinctRows() {
	const fs::path fixture = fs::path(__FILE__).parent_path() / "fixtures" /
		"jxr-row-height.jxr";
	DecodedImage decoded;
	std::string error;
	Expect(jpegview_linux::DecodeImage(fixture, decoded, error),
		"cannot decode JPEG XR row-geometry fixture: " + error);
	const std::vector<std::uint8_t> expected = {
		0, 0, 255, 255, 0, 255, 0, 255, 255, 0, 0, 255,
		0, 255, 255, 255, 255, 255, 0, 255, 255, 0, 255, 255,
		0, 0, 0, 255, 255, 255, 255, 255, 128, 128, 128, 255};
	Expect(decoded.frames.size() == 1 && decoded.frames.front().width == 3 &&
		decoded.frames.front().height == 3 && decoded.frames.front().bgra == expected,
		"JPEG XR frame conversion did not preserve distinct source rows");
}
#endif

void TestAnimationFrameBudgetBoundsSharedAppendPaths() {
	using namespace jpegview_linux::decoder_detail;
	const std::uint8_t pixel[] = {10, 20, 30, 255};
	const jpegview_linux::WorkContext context;
	const auto append = [&](int kind, DecodedImage& image, AnimationFrameBudget& budget,
		const jpegview_linux::WorkContext& work, std::string& error) {
		if (kind == 0) return AppendBGRA(image, 1, 1, pixel, 0, error, true, work, budget);
		if (kind == 1) return AppendRGBA(image, 1, 1, pixel, 0, error, true, work, budget);
		std::vector<std::uint8_t> pixels(std::begin(pixel), std::end(pixel));
		if (kind == 2) return AppendBGRA(image, 1, 1, std::move(pixels), 0,
			error, true, work, budget);
		return AppendRGBA(image, 1, 1, std::move(pixels), 0, error, true, work, budget);
	};
	for (int kind = 0; kind < 4; ++kind) {
		DecodedImage decoded;
		AnimationFrameBudget budget(decoded);
		std::string error;
		// Exercise the exact byte boundary without allocating a half-gigabyte fixture.
		Expect(budget.CanAppend(kMaxAnimationBytes - 8, error),
			"animation budget rejected an in-range initial charge");
		budget.RecordAppend(kMaxAnimationBytes - 8);
		Expect(append(kind, decoded, budget, context, error),
			"shared append rejected a frame inside the animation byte budget");
		jpegview_linux::WorkContext cancelled;
		cancelled.shouldContinue = [] { return false; };
		Expect(!append(kind, decoded, budget, cancelled, error) &&
			error == "source work was cancelled" && decoded.frames.size() == 1,
			"cancelled frame was published or lost its cancellation error");
		Expect(append(kind, decoded, budget, context, error) && decoded.frames.size() == 2,
			"cancelled append consumed byte budget or the exact byte limit was rejected");
		Expect(!append(kind, decoded, budget, context, error) &&
			error == "animation is too large" && decoded.frames.size() == 2,
			"shared append exceeded the animation byte limit");
	}

	DecodedImage manyFrames;
	AnimationFrameBudget budget(manyFrames);
	std::string error;
	for (std::size_t frame = 0; frame < kMaxAnimationFrames; ++frame) {
		Expect(append(static_cast<int>(frame % 4), manyFrames, budget, context, error),
			"shared animation frame budget rejected a supported tiny frame");
	}
	Expect(!append(0, manyFrames, budget, context, error) &&
		error == "animation has too many frames" && manyFrames.frames.size() == kMaxAnimationFrames,
		"tiny frames bypassed the animation frame-count limit");
	AnimationFrameBudget existingBudget(manyFrames);
	Expect(!existingBudget.CanAppend(4, error),
		"constructing a budget for existing frames reset its frame-count limit");
	DecodedImage existing;
	existing.frames.push_back({1, 1, std::vector<std::uint8_t>(4, 255)});
	AnimationFrameBudget existingBytes(existing);
	Expect(existingBytes.CanAppend(kMaxAnimationBytes - 4, error) &&
		!existingBytes.CanAppend(kMaxAnimationBytes - 3, error),
		"animation budget ignored pixels already present at decode entry");
}

void TestApngFrameCountIsRejectedBeforeFrameMetadata() {
	using namespace jpegview_linux::decoder_detail;
	TemporaryDirectory temporary;
	std::vector<std::uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
	AppendPngChunk(png, "IHDR", {0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0});
	const auto appendControl = [&](std::uint32_t frames) {
		AppendPngChunk(png, "acTL", {static_cast<std::uint8_t>(frames >> 24),
			static_cast<std::uint8_t>(frames >> 16), static_cast<std::uint8_t>(frames >> 8),
			static_cast<std::uint8_t>(frames), 0, 0, 0, 0});
	};
	appendControl(static_cast<std::uint32_t>(kMaxAnimationFrames + 1));
	// An early count rejection must win over parsing this malformed later frame chunk.
	png.insert(png.end(), {0, 0, 0, 26, 'f', 'c', 'T', 'L', 0, 0, 0, 0});
	const fs::path filename = temporary.path() / "excessive-frames.apng";
	WriteBytes(filename, png);
	DecodedImage decoded;
	std::string error;
	Expect(!DecodeApng(filename, decoded, error) && decoded.frames.empty() &&
		error == "APNG has too many frames",
		"APNG parsed frame metadata before rejecting an excessive acTL frame count");

	png.resize(8 + 12 + 13);
	appendControl(1); // A false declaration must not bypass the actual metadata bound.
	const std::vector<std::uint8_t> frameControl = {
		0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0,
		0, 0, 0, 0, 0, 1, 0, 10, 0, 0};
	for (std::size_t frame = 0; frame <= kMaxAnimationFrames; ++frame) {
		AppendPngChunk(png, "fcTL", frameControl);
	}
	AppendPngChunk(png, "IEND", {});
	WriteBytes(filename, png);
	Expect(!DecodeApng(filename, decoded, error) && decoded.frames.empty() &&
		error == "APNG has too many frames",
		"APNG accepted excessive frame metadata with a small declared frame count");
}

void TestApngSourceOverTransparency() {
	TemporaryDirectory temporary;
	const fs::path first = temporary.path() / "base.png";
	const fs::path second = temporary.path() / "overlay.png";
	const fs::path animation = temporary.path() / "blend.apng";
	const std::vector<std::uint8_t> base = {
		255, 255, 255, 128, 255, 0, 0, 128,
		10, 20, 30, 64, 0, 0, 0, 0};
	const std::vector<std::uint8_t> overlay = {
		255, 255, 255, 1, 0, 0, 255, 128,
		255, 255, 255, 0, 10, 20, 30, 64};
	const std::vector<std::uint8_t> expected = {
		255, 255, 255, 128, 85, 0, 170, 192,
		10, 20, 30, 64, 10, 20, 30, 64};
	std::string error;
	Expect(jpegview_linux::WriteImage(first, base.data(), 2, 2, {}, error) &&
		jpegview_linux::WriteImage(second, overlay.data(), 2, 2, {}, error),
		"could not write translucent APNG test frames");
	WriteBytes(animation, MakeApng(ReadBytes(first), ReadBytes(second), true));
	DecodedImage decoded;
	Expect(jpegview_linux::DecodeImage(animation, decoded, error) &&
		decoded.frames.size() == 2 && decoded.frames[0].bgra == base &&
		decoded.frames[1].bgra == expected,
		"APNG source-over blending changed translucent frame colors");
}

void TestAnimatedImageDecoders() {
	TemporaryDirectory temporary;
	ImageWriteOptions options;
	const std::vector<std::uint8_t> red = {
		0, 0, 255, 255, 0, 0, 255, 255,
		0, 0, 255, 255, 0, 0, 255, 255};
	const std::vector<std::uint8_t> blue = {
		255, 0, 0, 255, 255, 0, 0, 255,
		255, 0, 0, 255, 255, 0, 0, 255};
	std::string error;
	const fs::path firstPng = temporary.path() / "first.png";
	const fs::path secondPng = temporary.path() / "second.png";
	Expect(jpegview_linux::WriteImage(firstPng, red.data(), 2, 2, options, error), "cannot write APNG first frame");
	Expect(jpegview_linux::WriteImage(secondPng, blue.data(), 2, 2, options, error), "cannot write APNG second frame");
	const fs::path apng = temporary.path() / "animated.apng";
	const std::vector<std::uint8_t> apngBytes = MakeApng(
		ReadBytes(firstPng), ReadBytes(secondPng));
	WriteBytes(apng, apngBytes);
	DecodedImage decoded;
	Expect(jpegview_linux::DecodeImage(apng, decoded, error), "cannot decode APNG: " + error);
	Expect(decoded.animation && decoded.frames.size() == 2 && decoded.loopCount == 1,
		"APNG animation metadata is incorrect");
	Expect(decoded.frames[0].delayMs == 70 && decoded.frames[1].delayMs == 70,
		"APNG frame delay is incorrect");
	Expect(decoded.frames[0].bgra != decoded.frames[1].bgra, "APNG frames were not composited independently");
	int completeApngChecks = 0;
	const jpegview_linux::WorkContext completeApngContext =
		jpegview_linux::MakePathWorkContext(apng,
			jpegview_linux::SourceWorkPriority::Foreground, [&] {
				++completeApngChecks;
				return true;
			});
	DecodedImage checkpointedApng;
	Expect(jpegview_linux::decoder_detail::DecodeApng(apng, checkpointedApng,
		error, completeApngContext) && completeApngChecks > 20,
		"APNG decoder did not exercise frame and row cancellation checkpoints: " + error);
	const int cancelApngAt = completeApngChecks - 2;
	int cancelledApngChecks = 0;
	const jpegview_linux::WorkContext cancelledApngContext =
		jpegview_linux::MakePathWorkContext(apng,
			jpegview_linux::SourceWorkPriority::Foreground, [&] {
				return ++cancelledApngChecks < cancelApngAt;
			});
	DecodedImage cancelledApng;
	Expect(!jpegview_linux::decoder_detail::DecodeApng(apng, cancelledApng,
		error, cancelledApngContext) && error == "source work was cancelled" &&
		cancelledApngChecks == cancelApngAt && cancelledApng.frames.empty(),
		"APNG cancellation published partial frames or ignored its request");

	std::vector<std::uint8_t> delayedApng = apngBytes;
	const std::size_t afterIhdr = 8 + 12 + 13;
	delayedApng.resize(afterIhdr);
	AppendPngChunk(delayedApng, "teSt", std::vector<std::uint8_t>(256 * 1024, 'x'));
	delayedApng.insert(delayedApng.end(), apngBytes.begin() +
		static_cast<std::ptrdiff_t>(afterIhdr), apngBytes.end());
	const fs::path delayedAnimation = temporary.path() / "large-metadata.apng";
	WriteBytes(delayedAnimation, delayedApng);
	Expect(jpegview_linux::ReadImageContentFormat(delayedAnimation) ==
		jpegview_linux::ImageContentFormat::Unknown,
		"bounded PNG probing guessed static PNG before reaching its animation marker");
	DecodedImage delayedDecoded;
	Expect(jpegview_linux::DecodeImage(delayedAnimation, delayedDecoded, error),
		"suffix fallback did not decode APNG beyond the signature-probe bound: " + error);
	Expect(delayedDecoded.animation && delayedDecoded.frames.size() == 2,
		"bounded content probing replaced APNG extension fallback with static PNG decoding");

	const std::vector<std::uint8_t> gif = {
		0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x02, 0x00, 0x02, 0x00, 0xf0, 0x00,
		0x00, 0xff, 0x00, 0x00, 0xff, 0xff, 0xff, 0x21, 0xff, 0x0b, 0x4e, 0x45,
		0x54, 0x53, 0x43, 0x41, 0x50, 0x45, 0x32, 0x2e, 0x30, 0x03, 0x01, 0x01,
		0x00, 0x00, 0x21, 0xf9, 0x04, 0x00, 0x07, 0x00, 0x00, 0x00, 0x21, 0xff,
		0x0b, 0x49, 0x6d, 0x61, 0x67, 0x65, 0x4d, 0x61, 0x67, 0x69, 0x63, 0x6b,
		0x0e, 0x67, 0x61, 0x6d, 0x6d, 0x61, 0x3d, 0x30, 0x2e, 0x34, 0x35, 0x34,
		0x35, 0x34, 0x35, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02,
		0x00, 0x00, 0x02, 0x02, 0x84, 0x51, 0x00, 0x21, 0xf9, 0x04, 0x00, 0x02,
		0x00, 0x00, 0x00, 0x21, 0xff, 0x0b, 0x49, 0x6d, 0x61, 0x67, 0x65, 0x4d,
		0x61, 0x67, 0x69, 0x63, 0x6b, 0x0e, 0x67, 0x61, 0x6d, 0x6d, 0x61, 0x3d,
		0x30, 0x2e, 0x34, 0x35, 0x34, 0x35, 0x34, 0x35, 0x00, 0x2c, 0x00, 0x00,
		0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x80, 0x00, 0x00, 0xff, 0xff, 0xff,
		0xff, 0x02, 0x02, 0x84, 0x51, 0x00, 0x3b};
	const fs::path gifFile = temporary.path() / "animated.gif";
	WriteBytes(gifFile, gif);
	error.clear();
	decoded = {};
#if JPEGVIEW_HAVE_GIF
	bool decodedGif = false;
	std::thread gifWorker([&] {
		jpegview_linux::PerfContextScope attribution(
			jpegview_linux::PerfWorkClass::FocusedPreview,
			jpegview_linux::PerfExecution::WorkerThread);
		decodedGif = jpegview_linux::DecodeImage(gifFile, decoded, error);
	});
	gifWorker.join();
	Expect(decodedGif, "cannot decode GIF: " + error);
	Expect(HasCodecSourceReadTrace("giflib", gif.size()),
		"giflib direct-read trace did not report timed bytes under the focused-preview worker class");
	Expect(decoded.animation && decoded.isGif && decoded.frames.size() == 2 && decoded.loopCount == 2,
		"GIF animation metadata is incorrect");
	Expect(decoded.frames[0].delayMs == 70 && decoded.frames[1].delayMs == 20,
		"GIF frame delays did not preserve their encoded centisecond values");
	int completeChecks = 0;
	const jpegview_linux::WorkContext completeContext = jpegview_linux::MakePathWorkContext(
		gifFile, jpegview_linux::SourceWorkPriority::Foreground, [&] {
			++completeChecks;
			return true;
		});
	DecodedImage sequentialGif;
	Expect(jpegview_linux::decoder_detail::DecodeGif(gifFile, sequentialGif, error,
		completeContext) && completeChecks > 8,
		"GIF sequential decoder did not exercise its cancellation checkpoints: " + error);
	const int cancelAt = std::max(1, completeChecks - 5);
	int cancelledChecks = 0;
	const jpegview_linux::WorkContext cancelledContext = jpegview_linux::MakePathWorkContext(
		gifFile, jpegview_linux::SourceWorkPriority::Foreground, [&] {
			return ++cancelledChecks < cancelAt;
		});
	DecodedImage cancelledGif;
	Expect(!jpegview_linux::decoder_detail::DecodeGif(gifFile, cancelledGif, error,
		cancelledContext) && error == "source work was cancelled" &&
		cancelledGif.frames.empty() && cancelledChecks >= cancelAt &&
		cancelledChecks <= cancelAt + 2,
		"GIF cancellation did not stop sequential decode before publishing its partial frames");
	const std::vector<std::uint8_t> loopExtension = {
		0x21, 0xff, 0x0b, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0',
		0x03, 0x01, 0x01, 0x00, 0x00};
	const auto loopStart = std::search(gif.begin(), gif.end(),
		loopExtension.begin(), loopExtension.end());
	Expect(loopStart != gif.end(), "GIF fixture has no looping extension");
	const std::size_t loopOffset = static_cast<std::size_t>(loopStart - gif.begin());
	const auto checkLoops = [&](const std::vector<std::uint8_t>& bytes,
		int expectedPasses, const char* label) {
		const fs::path filename = temporary.path() / (std::string(label) + ".gif");
		WriteBytes(filename, bytes);
		DecodedImage result;
		Expect(jpegview_linux::DecodeImage(filename, result, error),
			std::string("cannot decode GIF loop fixture: ") + label + ": " + error);
		Expect(result.loopCount == expectedPasses,
			std::string("incorrect total GIF passes: ") + label);
		jpegview_linux::PlaybackScheduler scheduler;
		scheduler.ConfigureImage({result.frames[0].delayMs, result.frames[1].delayMs},
			result.loopCount, result.animation, 0, jpegview_linux::kMaximumGifFrameDelayMs);
		for (int pass = 1; pass <= 2; ++pass) {
			Expect(scheduler.Tick(scheduler.NextTick()).type ==
				jpegview_linux::PlaybackActionType::ShowFrame && scheduler.FrameIndex() == 1,
				std::string("GIF did not advance to the last frame: ") + label);
			const auto action = scheduler.Tick(scheduler.NextTick());
			const bool shouldStop = expectedPasses > 0 && pass == expectedPasses;
			Expect(scheduler.AnimationPlaying() != shouldStop &&
				action.type == (shouldStop ? jpegview_linux::PlaybackActionType::None :
					jpegview_linux::PlaybackActionType::ShowFrame),
				std::string("GIF playback used incorrect repeat semantics: ") + label);
			if (shouldStop) break;
		}
	};
	checkLoops(gif, 2, "one-repeat");
	std::vector<std::uint8_t> noLoopGif = gif;
	noLoopGif.erase(noLoopGif.begin() + static_cast<std::ptrdiff_t>(loopOffset),
		noLoopGif.begin() + static_cast<std::ptrdiff_t>(loopOffset + loopExtension.size()));
	checkLoops(noLoopGif, 1, "no-loop-extension");
	std::vector<std::uint8_t> infiniteGif = gif;
	infiniteGif[loopOffset + 16] = 0;
	checkLoops(infiniteGif, 0, "infinite-repeat");
	std::vector<std::uint8_t> maximumRepeatGif = gif;
	maximumRepeatGif[loopOffset + 16] = 0xff;
	maximumRepeatGif[loopOffset + 17] = 0xff;
	checkLoops(maximumRepeatGif, 65536, "maximum-repeat");
	const auto gifDelayOffset = [](const std::vector<std::uint8_t>& bytes,
		std::size_t requested) {
		std::size_t found = 0;
		for (std::size_t index = 0; index + 7 < bytes.size(); ++index) {
			if (bytes[index] == 0x21 && bytes[index + 1] == 0xf9 &&
				bytes[index + 2] == 0x04 && found++ == requested) {
				return index + 4;
			}
		}
		return bytes.size();
	};
	std::vector<std::uint8_t> zeroAndShortDelayGif = gif;
	const std::size_t firstDelayOffset = gifDelayOffset(zeroAndShortDelayGif, 0);
	const std::size_t secondDelayOffset = gifDelayOffset(zeroAndShortDelayGif, 1);
	Expect(firstDelayOffset < zeroAndShortDelayGif.size() &&
		secondDelayOffset < zeroAndShortDelayGif.size(),
		"GIF fixture did not contain both frame delay controls");
	zeroAndShortDelayGif[firstDelayOffset] = 0;
	zeroAndShortDelayGif[secondDelayOffset] = 1;
	const fs::path zeroAndShortGifFile = temporary.path() / "zero-and-short.gif";
	WriteBytes(zeroAndShortGifFile, zeroAndShortDelayGif);
	DecodedImage normalizedGif;
	Expect(jpegview_linux::DecodeImage(zeroAndShortGifFile, normalizedGif, error),
		"cannot decode zero and short-delay GIF: " + error);
	Expect(normalizedGif.frames.size() == 2 &&
		normalizedGif.frames[0].delayMs == 100 &&
		normalizedGif.frames[1].delayMs == 20,
		"GIF zero and sub-20ms delays were not normalized to 100ms and 20ms");
	std::vector<std::uint8_t> missingDelayGif = gif;
	const std::size_t missingDelayOffset = gifDelayOffset(missingDelayGif, 0);
	Expect(missingDelayOffset < missingDelayGif.size(),
		"GIF fixture did not contain a removable frame delay control");
	missingDelayGif.erase(missingDelayGif.begin() +
		static_cast<std::ptrdiff_t>(missingDelayOffset - 4),
		missingDelayGif.begin() + static_cast<std::ptrdiff_t>(missingDelayOffset + 4));
	const fs::path missingDelayGifFile = temporary.path() / "missing-delay.gif";
	WriteBytes(missingDelayGifFile, missingDelayGif);
	DecodedImage defaultDelayGif;
	Expect(jpegview_linux::DecodeImage(missingDelayGifFile, defaultDelayGif, error),
		"cannot decode GIF without frame delay metadata: " + error);
	Expect(defaultDelayGif.frames.size() == 2 &&
		defaultDelayGif.frames[0].delayMs == 100,
		"GIF frame without delay metadata did not use the 100ms default");
#else
	Expect(jpegview_linux::DecodeImage(gifFile, decoded, error),
		"stb fallback could not decode the first GIF frame: " + error);
	Expect(!decoded.animation && decoded.frames.size() == 1,
		"stb fallback did not preserve its documented first-frame GIF behavior");
#endif
}

#if JPEGVIEW_HAVE_GIF
void TestGifOversizedCanvasIsRejectedBeforeFrameDecode() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "oversized-screen.gif";
	const std::vector<std::uint8_t> header = {
		'G', 'I', 'F', '8', '9', 'a', 0xff, 0xff, 0xff, 0xff, 0xf0, 0, 0,
		0, 0, 0, 255, 255, 255};
	WriteBytes(filename, header);
	DecodedImage decoded;
	std::string error;
	Expect(!jpegview_linux::DecodeImage(filename, decoded, error) &&
		error == "image is too large" && decoded.frames.empty(),
		"GIF decoder read frame data before rejecting an oversized logical screen");
}

void TestGifFrameCountLimitBoundsRetainedMetadata() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "too-many-frames.gif";
	std::vector<std::uint8_t> gif = {
		'G', 'I', 'F', '8', '9', 'a', 1, 0, 1, 0, 0xf0, 0, 0,
		0, 0, 0, 255, 255, 255};
	const std::vector<std::uint8_t> onePixelFrame = {
		0x2c, 0, 0, 0, 0, 1, 0, 1, 0, 0,
		0x02, 0x02, 0x44, 0x01, 0x00};
	for (std::size_t frame = 0; frame < 16385; ++frame) {
		gif.insert(gif.end(), onePixelFrame.begin(), onePixelFrame.end());
	}
	gif.push_back(0x3b);
	WriteBytes(filename, gif);
	DecodedImage decoded;
	std::string error;
	Expect(!jpegview_linux::DecodeImage(filename, decoded, error) &&
		error == "GIF has too many frames" && decoded.frames.empty(),
		"GIF decoder exceeded its frame metadata cap or published a partial animation");
}
#endif

void TestDecoderFailures() {
	TemporaryDirectory temporary;
	const fs::path invalid = temporary.path() / "invalid.png";
	WriteBytes(invalid, {0x89, 0x50, 0x4e, 0x47, 0x00});
	DecodedImage decoded;
	decoded.animation = true;
	decoded.frames.resize(1);
	std::string error;
	Expect(!jpegview_linux::DecodeImage(invalid, decoded, error), "truncated PNG was accepted");
	Expect(decoded.frames.empty() && !decoded.animation, "decoder did not reset output on failure");
	Expect(!error.empty(), "truncated PNG did not produce an error message");

	error.clear();
	Expect(!jpegview_linux::DecodeImage(temporary.path() / "missing.jpg", decoded, error),
		"missing image was accepted");
	Expect(error == "cannot open file" || !error.empty(), "missing image did not produce an error message");

	const fs::path truncatedJpeg = temporary.path() / "truncated.jpg";
	WriteBytes(truncatedJpeg, {0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 'J', 'F', 'I', 'F'});
	error.clear();
	Expect(!jpegview_linux::DecodeImage(truncatedJpeg, decoded, error) && !error.empty(),
		"truncated native JPEG decode did not fail cleanly");
}

bool RejectPsdOutputAllocationForTesting(std::size_t, void* context) {
	++*static_cast<int*>(context);
	return false;
}

void TestPsdTruncatedHighChannelCountDoesNotAllocatePlanes() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "truncated-many-channel.psd";
	std::vector<std::uint8_t> psd(40, 0);
	std::copy_n(reinterpret_cast<const std::uint8_t*>("8BPS"), 4, psd.begin());
	const auto put16 = [&psd](std::size_t offset, std::uint16_t value) {
		psd[offset] = static_cast<std::uint8_t>(value >> 8);
		psd[offset + 1] = static_cast<std::uint8_t>(value);
	};
	const auto put32 = [&psd](std::size_t offset, std::uint32_t value) {
		psd[offset] = static_cast<std::uint8_t>(value >> 24);
		psd[offset + 1] = static_cast<std::uint8_t>(value >> 16);
		psd[offset + 2] = static_cast<std::uint8_t>(value >> 8);
		psd[offset + 3] = static_cast<std::uint8_t>(value);
	};
	put16(4, 1);
	put16(12, 56);
	put32(14, 10240);
	put32(18, 10240);
	put16(22, 16);
	put16(24, 3);
	WriteBytes(filename, psd);
	int outputAllocationAttempts = 0;
	jpegview_linux::decoder_detail::SetPsdOutputAllocationTestHookForTesting(
		RejectPsdOutputAllocationForTesting, &outputAllocationAttempts);
	DecodedImage decoded;
	std::string error;
	const bool success = jpegview_linux::decoder_detail::DecodePsd(filename, decoded, error);
	jpegview_linux::decoder_detail::SetPsdOutputAllocationTestHookForTesting(nullptr, nullptr);
	Expect(!success && error == "truncated PSD image data" && outputAllocationAttempts == 0,
		"PSD allocated output before rejecting a truncated high-channel image");
}

void TestPsdCmykChannelsConvertToCorrectDisplayColors() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "cmyk-colors.psd";
	std::vector<std::uint8_t> psd = {'8', 'B', 'P', 'S', 0, 1};
	psd.insert(psd.end(), 6, 0);
	const auto append16 = [&psd](std::uint16_t value) {
		psd.push_back(static_cast<std::uint8_t>(value >> 8));
		psd.push_back(static_cast<std::uint8_t>(value));
	};
	const auto append32 = [&psd](std::uint32_t value) {
		psd.push_back(static_cast<std::uint8_t>(value >> 24));
		psd.push_back(static_cast<std::uint8_t>(value >> 16));
		psd.push_back(static_cast<std::uint8_t>(value >> 8));
		psd.push_back(static_cast<std::uint8_t>(value));
	};
	append16(4);
	append32(1);
	append32(3);
	append16(8);
	append16(4);
	append32(0); // Color mode data
	append32(0); // Image resources
	append32(0); // Layer and mask information
	append16(0); // Raw planar channel data
	psd.insert(psd.end(), {255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255});
	WriteBytes(filename, psd);
	DecodedImage decoded;
	std::string error;
	Expect(jpegview_linux::DecodeImage(filename, decoded, error),
		"CMYK PSD fixture could not be decoded: " + error);
	Expect(decoded.frames.size() == 1 && decoded.frames.front().bgra == std::vector<std::uint8_t>({
		0, 0, 255, 255, 0, 255, 0, 255, 255, 0, 0, 255}),
		"inverted PSD CMYK samples did not produce the expected red, green, and blue pixels");
}

void WriteCmykJpeg(const fs::path& filename, bool ycck, bool adobeMarker) {
	std::FILE* file = std::fopen(filename.c_str(), "wb");
	Expect(file != nullptr, "cannot create CMYK JPEG fixture");
	jpeg_compress_struct encoder{};
	jpeg_error_mgr error{};
	encoder.err = jpeg_std_error(&error);
	jpeg_create_compress(&encoder);
	jpeg_stdio_dest(&encoder, file);
	encoder.image_width = 8;
	encoder.image_height = 8;
	encoder.input_components = 4;
	encoder.in_color_space = JCS_CMYK;
	jpeg_set_defaults(&encoder);
	if (ycck) jpeg_set_colorspace(&encoder, JCS_YCCK);
	encoder.write_Adobe_marker = adobeMarker ? TRUE : FALSE;
	jpeg_set_quality(&encoder, 100, TRUE);
	jpeg_start_compress(&encoder, TRUE);
	const std::array<JSAMPLE, 4> red = adobeMarker ?
		std::array<JSAMPLE, 4>{255, 0, 0, 255} :
		std::array<JSAMPLE, 4>{0, 255, 255, 0};
	std::array<JSAMPLE, 8 * 4> row{};
	for (std::size_t pixel = 0; pixel < row.size() / 4; ++pixel) {
		std::copy(red.begin(), red.end(), row.begin() + static_cast<std::ptrdiff_t>(pixel * 4));
	}
	while (encoder.next_scanline < encoder.image_height) {
		JSAMPROW rows[] = {row.data()};
		Expect(jpeg_write_scanlines(&encoder, rows, 1) == 1,
			"cannot write CMYK JPEG fixture row");
	}
	jpeg_finish_compress(&encoder);
	jpeg_destroy_compress(&encoder);
	Expect(std::fclose(file) == 0, "cannot close CMYK JPEG fixture");
}

void TestCmykAndYcckJpegDecodeToRgb() {
	TemporaryDirectory temporary;
	const std::array<std::pair<bool, bool>, 3> cases = {{{false, false},
		{false, true}, {true, true}}};
	for (std::size_t index = 0; index < cases.size(); ++index) {
		const fs::path filename = temporary.path() /
			("cmyk-" + std::to_string(index) + ".jpg");
		WriteCmykJpeg(filename, cases[index].first, cases[index].second);
		DecodedImage decoded;
		std::string error;
		Expect(jpegview_linux::DecodeImage(filename, decoded, error),
			"CMYK/YCCK JPEG could not be decoded: " + error);
		Expect(decoded.frames.size() == 1 && decoded.frames.front().width == 8 &&
			decoded.frames.front().height == 8,
			"CMYK/YCCK JPEG returned incorrect frame geometry");
		const std::uint8_t* center = decoded.frames.front().bgra.data() + (4 * 8 + 4) * 4;
		Expect(center[2] > 230 && center[1] < 25 && center[0] < 25 && center[3] == 255,
			"CMYK/YCCK JPEG polarity produced incorrect red pixels");
	}
}

void TestPsdDecodeStopsOnRowCancellation() {
	TemporaryDirectory temporary;
	constexpr std::uint16_t width = 8;
	constexpr std::uint32_t height = 4;
	const fs::path filename = temporary.path() / "cancelled.psd";
	std::vector<std::uint8_t> psd(40 + 3 * width * height, 0);
	std::copy_n(reinterpret_cast<const std::uint8_t*>("8BPS"), 4, psd.begin());
	const auto put16 = [&psd](std::size_t offset, std::uint16_t value) {
		psd[offset] = static_cast<std::uint8_t>(value >> 8);
		psd[offset + 1] = static_cast<std::uint8_t>(value);
	};
	const auto put32 = [&psd](std::size_t offset, std::uint32_t value) {
		psd[offset] = static_cast<std::uint8_t>(value >> 24);
		psd[offset + 1] = static_cast<std::uint8_t>(value >> 16);
		psd[offset + 2] = static_cast<std::uint8_t>(value >> 8);
		psd[offset + 3] = static_cast<std::uint8_t>(value);
	};
	put16(4, 1);
	put16(12, 3);
	put32(14, height);
	put32(18, width);
	put16(22, 8);
	put16(24, 3);
	for (std::size_t index = 40; index < psd.size(); ++index) {
		psd[index] = static_cast<std::uint8_t>(index);
	}
	WriteBytes(filename, psd);
	int continuationChecks = 0;
	const jpegview_linux::WorkContext context = jpegview_linux::MakePathWorkContext(
		filename, jpegview_linux::SourceWorkPriority::Foreground, [&] {
			return ++continuationChecks < 7;
		});
	DecodedImage decoded;
	std::string error;
	Expect(!jpegview_linux::decoder_detail::DecodePsd(filename, decoded, error, context) &&
		error == "source work was cancelled" && decoded.frames.empty() &&
		continuationChecks == 7,
		"PSD decoding did not stop between bounded row operations when cancelled");
}

std::vector<std::uint8_t> AddJpegExifOrientation(
	const std::vector<std::uint8_t>& jpeg, int orientation) {
	const std::vector<std::uint8_t> payload = {
		'E', 'x', 'i', 'f', 0, 0,
		'I', 'I', 42, 0, 8, 0, 0, 0,
		1, 0,
		0x12, 0x01, 3, 0, 1, 0, 0, 0,
		static_cast<std::uint8_t>(orientation), 0, 0, 0,
		0, 0, 0, 0};
	Expect(jpeg.size() >= 2 && jpeg[0] == 0xff && jpeg[1] == 0xd8,
		"orientation fixture source has no JPEG start marker");
	const std::size_t segmentLength = payload.size() + 2;
	std::vector<std::uint8_t> output;
	output.reserve(jpeg.size() + payload.size() + 4);
	output.insert(output.end(), jpeg.begin(), jpeg.begin() + 2);
	output.insert(output.end(), {0xff, 0xe1,
		static_cast<std::uint8_t>(segmentLength >> 8),
		static_cast<std::uint8_t>(segmentLength)});
	output.insert(output.end(), payload.begin(), payload.end());
	output.insert(output.end(), jpeg.begin() + 2, jpeg.end());
	return output;
}

void TestLosslessJpegCropUsesDisplayedSelectionForAllExifOrientations() {
	using namespace jpegview_linux;
	TemporaryDirectory temporary;
	constexpr int width = 96;
	constexpr int height = 64;
	std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
	for (int y = 0; y < height; ++y) {
		for (int x = 0; x < width; ++x) {
			const std::size_t offset = (static_cast<std::size_t>(y) * width + x) * 4;
			pixels[offset] = static_cast<std::uint8_t>((x * 7 + y * 3) & 255);
			pixels[offset + 1] = static_cast<std::uint8_t>((x * 2 + y * 11) & 255);
			pixels[offset + 2] = static_cast<std::uint8_t>((x * 5 + y * 13) & 255);
			pixels[offset + 3] = 255;
		}
	}
	const fs::path source = temporary.path() / "oriented-source.jpg";
	ImageWriteOptions options;
	options.jpegQuality = 100;
	std::string error;
	Expect(jpegview_linux::WriteImage(source, pixels.data(), width, height, options, error),
		"cannot write EXIF lossless-crop fixture: " + error);
	const std::vector<std::uint8_t> jpeg = ReadBytes(source);
	struct CropCase {
		int orientation;
		SelectionRect displayed;
	};
	const std::vector<CropCase> cases = {
		{1, {16, 16, 48, 32}}, {2, {48, 16, 80, 32}},
		{3, {48, 32, 80, 48}}, {4, {16, 32, 48, 48}},
		{5, {16, 16, 32, 48}}, {6, {32, 16, 48, 48}},
		{7, {32, 48, 48, 80}}, {8, {16, 48, 32, 80}},
	};
	for (const CropCase& cropCase : cases) {
		const fs::path orientedPath = temporary.path() /
			("orientation-" + std::to_string(cropCase.orientation) + ".jpg");
		WriteBytes(orientedPath, AddJpegExifOrientation(jpeg, cropCase.orientation));
		JpegCropMetadata metadata;
		Expect(jpegview_linux::ReadJpegCropMetadata(orientedPath, metadata, error) &&
			metadata.storedWidth == width && metadata.storedHeight == height &&
			metadata.exifOrientation == cropCase.orientation &&
			metadata.mcuWidth == 16 && metadata.mcuHeight == 16,
			"lossless crop did not read the raw geometry for EXIF orientation " +
			std::to_string(cropCase.orientation) + ": " + error);
		const SelectionRect raw = CropSelectionModel::ToRawJpegMcuRect(
			cropCase.displayed, metadata.storedWidth, metadata.storedHeight,
			metadata.exifOrientation, metadata.mcuWidth, metadata.mcuHeight);
		Expect(raw.left == 16 && raw.top == 16 && raw.right == 48 && raw.bottom == 32,
			"displayed selection mapped to the wrong raw JPEG rectangle");

		const fs::path croppedPath = temporary.path() /
			("crop-" + std::to_string(cropCase.orientation) + ".jpg");
		Expect(jpegview_linux::RunExternalCommand(
			jpegview_linux::LosslessJpegCropCommand(orientedPath, croppedPath,
				raw.left, raw.top, raw.Width(), raw.Height()), error),
			"jpegtran failed for EXIF-oriented crop: " + error);
		DecodedImage original;
		DecodedImage cropped;
		Expect(jpegview_linux::DecodeImage(orientedPath, original, error) &&
			original.frames.size() == 1,
			"cannot decode the selected EXIF-oriented image: " + error);
		Expect(jpegview_linux::DecodeImage(croppedPath, cropped, error) &&
			cropped.frames.size() == 1,
			"cannot decode the lossless EXIF-oriented crop: " + error);
		Expect(cropped.frames.front().width == cropCase.displayed.Width() &&
			cropped.frames.front().height == cropCase.displayed.Height(),
			"lossless crop output dimensions do not match the displayed selection");
		// Chroma upsampling can differ at the cropped outer edge because the
		// neighboring MCU is no longer available to the decoder.
		for (int y = 2; y < cropCase.displayed.Height() - 2; ++y) {
			for (int x = 2; x < cropCase.displayed.Width() - 2; ++x) {
				const std::size_t sourceOffset =
					(static_cast<std::size_t>(cropCase.displayed.top + y) *
						original.frames.front().width + cropCase.displayed.left + x) * 4;
				const std::size_t cropOffset =
					(static_cast<std::size_t>(y) * cropped.frames.front().width + x) * 4;
				Expect(std::equal(original.frames.front().bgra.begin() +
						static_cast<std::ptrdiff_t>(sourceOffset),
						original.frames.front().bgra.begin() +
						static_cast<std::ptrdiff_t>(sourceOffset + 4),
						cropped.frames.front().bgra.begin() +
						static_cast<std::ptrdiff_t>(cropOffset)),
					"lossless crop selected different interior pixels at EXIF orientation " +
						std::to_string(cropCase.orientation));
			}
		}
	}
}

void TestJpegDisplayDecodeScaling() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "large-preview.jpg";
	constexpr int width = 64;
	constexpr int height = 48;
	std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
	for (int y = 0; y < height; ++y) {
		for (int x = 0; x < width; ++x) {
			const std::size_t offset = (static_cast<std::size_t>(y) * width + x) * 4;
			pixels[offset] = static_cast<std::uint8_t>(x * 3);
			pixels[offset + 1] = static_cast<std::uint8_t>(y * 4);
			pixels[offset + 2] = static_cast<std::uint8_t>(x + y);
			pixels[offset + 3] = 255;
		}
	}
	ImageWriteOptions options;
	options.jpegQuality = 95;
	std::string error;
	Expect(jpegview_linux::WriteImage(filename, pixels.data(), width, height, options, error),
		"cannot create scaled JPEG fixture: " + error);
	Expect(jpegview_linux::IsJpegPath(filename) &&
		jpegview_linux::IsJpegPath(temporary.path() / "PHOTO.JPEG") &&
		!jpegview_linux::IsJpegPath(temporary.path() / "photo.png"),
		"JPEG display-path extension policy is incorrect");

	int headerWidth = 0;
	int headerHeight = 0;
	Expect(jpegview_linux::ReadJpegDimensions(filename, headerWidth, headerHeight, error) &&
		headerWidth == width && headerHeight == height,
		"JPEG header probe returned incorrect source dimensions");
	DecodedImage storedPixels;
	Expect(jpegview_linux::DecodeImage(filename, storedPixels, error) &&
		storedPixels.frames.size() == 1 && storedPixels.frames.front().width == width &&
		storedPixels.frames.front().height == height,
		"cannot decode the un-oriented JPEG pixel reference: " + error);
	const std::vector<std::uint8_t> encodedJpeg = ReadBytes(filename);
	for (int orientation = 1; orientation <= 8; ++orientation) {
		const fs::path orientedPath = temporary.path() /
			("orientation-" + std::to_string(orientation) + ".jpg");
		WriteBytes(orientedPath, AddJpegExifOrientation(encodedJpeg, orientation));
		jpegview_linux::JpegCropMetadata cropMetadata;
		Expect(jpegview_linux::ReadJpegCropMetadata(orientedPath, cropMetadata, error) &&
			cropMetadata.storedWidth == width && cropMetadata.storedHeight == height &&
			cropMetadata.exifOrientation == orientation &&
			cropMetadata.mcuWidth > 0 && cropMetadata.mcuHeight > 0,
			"JPEG lossless-crop metadata lost stored dimensions, MCU size, or EXIF orientation");
		int orientedSourceWidth = 0;
		int orientedSourceHeight = 0;
		Expect(jpegview_linux::ReadJpegDimensions(orientedPath, orientedSourceWidth,
			orientedSourceHeight, error),
			"EXIF-oriented JPEG dimensions could not be read: " + error);
		const bool swapsAxes = orientation >= 5;
		Expect(orientedSourceWidth == (swapsAxes ? height : width) &&
			orientedSourceHeight == (swapsAxes ? width : height),
			"EXIF orientation did not affect JPEG source dimensions");
		DecodedImage orientedPixels;
		Expect(jpegview_linux::DecodeImage(orientedPath, orientedPixels, error) &&
			orientedPixels.frames.size() == 1 &&
			orientedPixels.frames.front().width == orientedSourceWidth &&
			orientedPixels.frames.front().height == orientedSourceHeight,
			"JPEG decode did not apply EXIF orientation " +
			std::to_string(orientation) + ": " + error);
		const auto mapped = [orientation, width, height](int x, int y) {
			switch (orientation) {
			case 2: return std::pair<int, int>{width - 1 - x, y};
			case 3: return std::pair<int, int>{width - 1 - x, height - 1 - y};
			case 4: return std::pair<int, int>{x, height - 1 - y};
			case 5: return std::pair<int, int>{y, x};
			case 6: return std::pair<int, int>{height - 1 - y, x};
			case 7: return std::pair<int, int>{height - 1 - y, width - 1 - x};
			case 8: return std::pair<int, int>{y, width - 1 - x};
			default: return std::pair<int, int>{x, y};
			}
		};
		for (const std::pair<int, int>& point : {std::make_pair(7, 13),
			std::make_pair(44, 35)}) {
			const std::size_t sourceOffset =
				(static_cast<std::size_t>(point.second) * width + point.first) * 4;
			const auto target = mapped(point.first, point.second);
			const std::size_t targetOffset =
				(static_cast<std::size_t>(target.second) * orientedSourceWidth +
				target.first) * 4;
			Expect(std::equal(storedPixels.frames.front().bgra.begin() + sourceOffset,
				storedPixels.frames.front().bgra.begin() + sourceOffset + 4,
				orientedPixels.frames.front().bgra.begin() + targetOffset),
				"EXIF orientation changed source pixel colors or mapped them incorrectly");
		}
	}
	const fs::path portraitJpeg = temporary.path() / "orientation-6.jpg";
	int portraitWidth = 0;
	int portraitHeight = 0;
	DecodedImage portraitPreview;
	int portraitSourceWidth = 0;
	int portraitSourceHeight = 0;
	Expect(jpegview_linux::ReadJpegDimensions(portraitJpeg, portraitWidth,
		portraitHeight, error) && portraitWidth == height && portraitHeight == width &&
		jpegview_linux::DecodeJpegForDisplay(portraitJpeg, 9, 7, portraitPreview,
			portraitSourceWidth, portraitSourceHeight, error) &&
		portraitSourceWidth == height && portraitSourceHeight == width &&
		portraitPreview.frames.front().width >= 9 &&
		portraitPreview.frames.front().height >= 7,
		"portrait JPEG display dimensions or reduced decode ignored EXIF orientation: " + error);
	const jpegview_linux::SourceDescriptor cropSource =
		jpegview_linux::DescribeImageSource(filename);
	const jpegview_linux::WorkContext cropWork = jpegview_linux::MakeWorkContext(
		cropSource, jpegview_linux::SourceWorkPriority::Foreground);
	auto& coordinator = jpegview_linux::SourceWorkCoordinator::Global();
	coordinator.SetForegroundPending(true);
	int mcuWidth = 0;
	int mcuHeight = 0;
	std::string mcuError;
	auto mcuRead = std::async(std::launch::async, [&] {
		return jpegview_linux::ReadJpegMcuSize(filename, mcuWidth, mcuHeight,
			mcuError, cropWork);
	});
	const bool mcuReadWhileForegroundPending =
		mcuRead.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
	if (!mcuReadWhileForegroundPending) coordinator.SetForegroundPending(false);
	const bool mcuReadCompleted = mcuRead.wait_for(std::chrono::seconds(2)) ==
		std::future_status::ready;
	const bool mcuReadSucceeded = mcuReadCompleted && mcuRead.get();
	coordinator.SetForegroundPending(false);
	Expect(mcuReadWhileForegroundPending && mcuReadSucceeded &&
		mcuWidth > 0 && mcuHeight > 0,
		"foreground JPEG crop metadata waited behind its own pending foreground gate: " +
		mcuError);
	DecodedImage scaled;
	int sourceWidth = 0;
	int sourceHeight = 0;
	Expect(jpegview_linux::DecodeJpegForDisplay(filename, 9, 7, scaled,
		sourceWidth, sourceHeight, error),
		"scaled JPEG display decode failed: " + error);
	Expect(sourceWidth == width && sourceHeight == height && scaled.frames.size() == 1,
		"scaled JPEG decode lost its full source dimensions");
	Expect(scaled.frames[0].width >= 9 && scaled.frames[0].height >= 7 &&
		scaled.frames[0].width < width && scaled.frames[0].height < height,
		"JPEG display decode did not select a reduced DCT size above the target");

	const fs::path cancellableJpeg = temporary.path() / "cancellable-scanlines.jpg";
	constexpr int cancellableHeight = 512;
	std::vector<std::uint8_t> tallPixels(
		static_cast<std::size_t>(width) * cancellableHeight * 4, 127);
	Expect(jpegview_linux::WriteImage(cancellableJpeg, tallPixels.data(), width,
		cancellableHeight, options, error),
		"cannot create tall JPEG cancellation fixture: " + error);
	int continuationChecks = 0;
	const jpegview_linux::WorkContext cancelDuringScanlines =
		jpegview_linux::MakePathWorkContext(cancellableJpeg,
			jpegview_linux::SourceWorkPriority::Foreground, [&continuationChecks] {
				return ++continuationChecks < 11;
			});
	DecodedImage canceledDecode;
	error.clear();
	Expect(!jpegview_linux::DecodeImage(cancellableJpeg, canceledDecode, error,
		cancelDuringScanlines) && canceledDecode.frames.empty() &&
		continuationChecks >= 11 && error.find("cancel") != std::string::npos,
		"JPEG decode did not cancel at a scanline batch boundary and clean its pixels");

	const jpegview_linux::DisplayImageRequest request =
		jpegview_linux::MakeJpegDisplayImageRequest(filename, width, height,
			10, 8, false, 1);
	Expect(request.Valid() && !request.decoded,
		"file-backed JPEG display request was not valid without full decoded pixels");
	jpegview_linux::DisplayImageCache display(4096, 1);
	const jpegview_linux::DisplayImageCache::ImagePtr prepared =
		display.RequestAndWait(request);
	Expect(prepared && prepared->filename == filename &&
		prepared->width == 10 && prepared->height == 8 &&
		prepared->bgra.size() == 10u * 8u * 4u,
		"file-backed JPEG preparation did not produce exact display-size pixels");
	const jpegview_linux::SourceMetadata& preparedMetadata = prepared->source.Metadata();
	Expect(preparedMetadata.hasDimensions && preparedMetadata.width == width &&
		preparedMetadata.height == height,
		"reduced-DCT JPEG preparation replaced source metadata dimensions with decoded dimensions");
	const jpegview_linux::DisplayImageRequest rotatedRequest =
		jpegview_linux::MakeJpegDisplayImageRequest(filename, width, height,
			8, 10, false, 1, {}, 1);
	const jpegview_linux::DisplayImageRequest sameSizeUnrotatedRequest =
		jpegview_linux::MakeJpegDisplayImageRequest(filename, width, height,
			8, 10, false, 1);
	Expect(rotatedRequest.Valid() && sameSizeUnrotatedRequest.Valid() &&
		rotatedRequest.key != sameSizeUnrotatedRequest.key,
		"rotated JPEG display request was invalid or reused the unrotated cache key");
	const jpegview_linux::DisplayImageCache::ImagePtr rotatedPrepared =
		display.RequestAndWait(rotatedRequest);
	Expect(rotatedPrepared && rotatedPrepared->width == 8 &&
		rotatedPrepared->height == 10 && rotatedPrepared->rotationQuarterTurns == 1 &&
		rotatedPrepared->bgra.size() == 8u * 10u * 4u,
		"reduced-DCT JPEG preparation did not rotate before producing the final slot size");
}

void TruncateJpegAfterInputOpen(const fs::path& filename, void*) {
	if (::truncate(filename.c_str(), 0) != 0) std::_Exit(10);
}

bool RunJpegTruncationProbe(const std::string& executable, const fs::path& filename) {
	std::string executableArgument = executable;
	std::string modeArgument = "--jpeg-truncation-after-input-open";
	std::string filenameArgument = filename.string();
	char* arguments[] = {executableArgument.data(), modeArgument.data(),
		filenameArgument.data(), nullptr};
	std::vector<char*> childEnvironment;
	constexpr char traceEnvironment[] = "JPEGVIEW_PERF_TRACE=";
	for (char** entry = ::environ; entry != nullptr && *entry != nullptr; ++entry) {
		// The probe is a separate test process; opening the parent's trace path in
		// "w" mode would truncate the file while its writer still holds it open.
		if (std::strncmp(*entry, traceEnvironment, sizeof(traceEnvironment) - 1) == 0) continue;
		childEnvironment.push_back(*entry);
	}
	childEnvironment.push_back(nullptr);
	pid_t child = 0;
	if (::posix_spawnp(&child, executableArgument.c_str(), nullptr, nullptr,
		arguments, childEnvironment.data()) != 0) return false;
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	int status = 0;
	while (std::chrono::steady_clock::now() < deadline) {
		const pid_t waited = ::waitpid(child, &status, WNOHANG);
		if (waited == child) return WIFEXITED(status) && WEXITSTATUS(status) == 0;
		if (waited < 0 && errno != EINTR) return false;
		std::this_thread::yield();
	}
	(void)::kill(child, SIGKILL);
	while (::waitpid(child, &status, 0) < 0 && errno == EINTR) {}
	return false;
}

void TestJpegDecodeSurvivesInPlaceSourceTruncation() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "source.jpg";
	const std::vector<std::uint8_t> pixels = TestPixels();
	std::string error;
	Expect(jpegview_linux::WriteImage(filename, pixels.data(), 2, 2,
		ImageWriteOptions(), error), "cannot create JPEG truncation fixture: " + error);
	Expect(RunJpegTruncationProbe(gTestExecutablePath, filename),
		"JPEG source truncation crashed the decoder or was not reported as a decode failure");
}

#if JPEGVIEW_HAVE_TIFF
void TestTiffExifOrientation() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "portrait-exif.tif";
	TIFF* tiff = TIFFOpen(filename.string().c_str(), "w");
	Expect(tiff != nullptr, "cannot create oriented TIFF fixture");
	const bool tagsSet =
		TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, 2u) == 1 &&
		TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, 3u) == 1 &&
		TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 3) == 1 &&
		TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 8) == 1 &&
		TIFFSetField(tiff, TIFFTAG_ORIENTATION, ORIENTATION_RIGHTTOP) == 1 &&
		TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1 &&
		TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB) == 1 &&
		TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_NONE) == 1 &&
		TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, 3u) == 1;
	bool rowsWritten = tagsSet;
	for (std::uint32_t y = 0; rowsWritten && y < 3; ++y) {
		std::array<std::uint8_t, 6> row{};
		for (std::uint32_t x = 0; x < 2; ++x) {
			const std::uint8_t value = static_cast<std::uint8_t>((y * 2 + x + 1) * 30);
			row[x * 3] = value;
			row[x * 3 + 1] = value;
			row[x * 3 + 2] = value;
		}
		rowsWritten = TIFFWriteScanline(tiff, row.data(), y, 0) >= 0;
	}
	TIFFClose(tiff);
	Expect(tagsSet && rowsWritten, "cannot write oriented TIFF fixture data");

	jpegview_linux::DecodedImage decoded;
	std::string error;
	Expect(jpegview_linux::DecodeImage(filename, decoded, error) &&
		decoded.frames.size() == 1 && decoded.frames.front().width == 3 &&
		decoded.frames.front().height == 2,
		"TIFF decoder did not apply its EXIF orientation: " + error);
	const std::array<std::uint8_t, 6> expected = {150, 90, 30, 180, 120, 60};
	for (std::size_t pixel = 0; pixel < expected.size(); ++pixel) {
		Expect(decoded.frames.front().bgra[pixel * 4] == expected[pixel] &&
			decoded.frames.front().bgra[pixel * 4 + 1] == expected[pixel] &&
			decoded.frames.front().bgra[pixel * 4 + 2] == expected[pixel],
			"TIFF EXIF orientation mapped a stored pixel to the wrong location");
	}
	jpegview_linux::ExifInfo metadata;
	Expect(jpegview_linux::ReadImageMetadata(filename, metadata, error) &&
		metadata.imageOrientation == 6,
		"TIFF metadata reader did not expose the IFD0 orientation tag");
}

void TestTiffAlphaDecodesToStraightBgra() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "transparent.tif";
	TIFF* tiff = TIFFOpen(filename.string().c_str(), "w");
	Expect(tiff != nullptr, "cannot create transparent TIFF fixture");
	std::uint16_t extraSample = EXTRASAMPLE_UNASSALPHA;
	const bool tagsSet =
		TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, 2u) == 1 &&
		TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, 1u) == 1 &&
		TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 4) == 1 &&
		TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 8) == 1 &&
		TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1 &&
		TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB) == 1 &&
		TIFFSetField(tiff, TIFFTAG_EXTRASAMPLES, 1, &extraSample) == 1 &&
		TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_NONE) == 1 &&
		TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, 1u) == 1;
	std::array<std::uint8_t, 8> row = {200, 150, 100, 128, 255, 80, 20, 0};
	const bool rowWritten = tagsSet && TIFFWriteScanline(tiff, row.data(), 0, 0) >= 0;
	TIFFClose(tiff);
	Expect(tagsSet && rowWritten, "cannot write transparent TIFF fixture pixels");

	jpegview_linux::DecodedImage decoded;
	std::string error;
	Expect(jpegview_linux::DecodeImage(filename, decoded, error) &&
		decoded.frames.size() == 1 && decoded.frames.front().width == 2 &&
		decoded.frames.front().height == 1,
		"transparent TIFF could not be decoded: " + error);
	const std::vector<std::uint8_t>& pixels = decoded.frames.front().bgra;
	const auto near = [](std::uint8_t actual, int expected) {
		return std::abs(static_cast<int>(actual) - expected) <= 1;
	};
	Expect(near(pixels[0], 100) && near(pixels[1], 150) && near(pixels[2], 200) &&
		pixels[3] == 128,
		"TIFF alpha conversion left its RGB channels premultiplied");
	Expect(pixels[4] == 0 && pixels[5] == 0 && pixels[6] == 0 && pixels[7] == 0,
		"fully transparent TIFF pixels retained hidden premultiplied color");
}
#endif


void TestPerfContextAndPendingInputDiagnostics() {
	using jpegview_linux::PerfExecution;
	using jpegview_linux::PerfWorkClass;
	const std::array<PerfWorkClass, 5> workClasses = {{
		PerfWorkClass::ActiveImageSpread,
		PerfWorkClass::FocusedPreview,
		PerfWorkClass::VisibleThumbnail,
		PerfWorkClass::NearestNavigationNeighbor,
		PerfWorkClass::DistantSpeculation,
	}};
	const std::array<const char*, 5> workClassNames = {{
		"active_image_spread", "focused_preview", "visible_thumbnail",
		"nearest_navigation_neighbor", "distant_speculation",
	}};
	for (std::size_t index = 0; index < workClasses.size(); ++index) {
		Expect(std::string(jpegview_linux::PerfWorkClassName(workClasses[index])) ==
			workClassNames[index], "performance trace used an unexpected work-class label");
	}
	Expect(std::string(jpegview_linux::PerfExecutionName(PerfExecution::EventThread)) ==
		"event_thread" && std::string(jpegview_linux::PerfExecutionName(PerfExecution::WorkerThread)) ==
		"worker_thread", "performance trace did not distinguish event and worker execution");

	{
		jpegview_linux::PerfContextScope active(PerfWorkClass::ActiveImageSpread,
			PerfExecution::EventThread);
		const jpegview_linux::PerfContext eventContext = jpegview_linux::CurrentPerfContext();
		Expect(eventContext.workClass == PerfWorkClass::ActiveImageSpread &&
			eventContext.execution == PerfExecution::EventThread,
			"event-thread active-image context was not installed");
		{
			jpegview_linux::PerfContextScope thumbnail(PerfWorkClass::VisibleThumbnail,
				PerfExecution::WorkerThread);
			const jpegview_linux::PerfContext workerContext =
				jpegview_linux::CurrentPerfContext();
			Expect(workerContext.workClass == PerfWorkClass::VisibleThumbnail &&
				workerContext.execution == PerfExecution::WorkerThread,
				"worker thumbnail context did not distinguish its execution thread");
		}
		const jpegview_linux::PerfContext restored = jpegview_linux::CurrentPerfContext();
		Expect(restored.workClass == PerfWorkClass::ActiveImageSpread &&
			restored.execution == PerfExecution::EventThread,
			"nested performance context did not restore its caller's work attribution");
	}
	const jpegview_linux::PerfContext cleared = jpegview_linux::CurrentPerfContext();
	Expect(cleared.workClass == PerfWorkClass::Unspecified &&
		cleared.execution == PerfExecution::Unspecified,
		"performance context leaked past its stack scope");

	jpegview_linux::PendingInputPresentation pending;
	Expect(pending.PendingSince() == 0 && pending.TakeLatency(900) == 0,
		"input-to-presentation diagnostics produced a latency without a pending input");
	pending.Mark(1000);
	pending.Mark(1500);
	Expect(pending.PendingSince() == 1000 && pending.TakeLatency(1650) == 650 &&
		pending.PendingSince() == 0,
		"a later queued input replaced the oldest unpresented dispatch latency");
	pending.Mark(2000);
	Expect(pending.TakeLatency(1900) == 0 && pending.PendingSince() == 0,
		"input-to-presentation diagnostics retained a consumed or out-of-order timestamp");
}

void TestDecodedPrefetchWorkClassAttribution() {
	TemporaryDirectory temporary;
	std::vector<fs::path> files;
	for (int index = 0; index < 5; ++index) {
		const fs::path filename = temporary.path() /
			("work-class-" + std::to_string(index) + ".ppm");
		WriteText(filename, "P3\n1 1\n255\n10 20 30\n");
		files.push_back(filename);
	}
	std::mutex contextsMutex;
	std::vector<jpegview_linux::PerfContext> contexts;
	jpegview_linux::DecodedImageCache cache(256,
		[&](const fs::path& filename, DecodedImage& image, std::string& error) {
			{
				std::lock_guard<std::mutex> lock(contextsMutex);
				contexts.push_back(jpegview_linux::CurrentPerfContext());
			}
			return jpegview_linux::DecodeImage(filename, image, error);
		});
	cache.Prefetch(files, 2, 1, 4, {}, {}, 1);
	Expect(cache.WaitUntilIdle(std::chrono::seconds(2)),
		"decoded work-class fixtures did not finish before their bounded deadline");
	std::size_t nearest = 0;
	std::size_t distant = 0;
	{
		std::lock_guard<std::mutex> lock(contextsMutex);
		for (const jpegview_linux::PerfContext& context : contexts) {
			Expect(context.execution == jpegview_linux::PerfExecution::WorkerThread,
				"decoded speculative work was not attributed to its worker thread");
			if (context.workClass == jpegview_linux::PerfWorkClass::NearestNavigationNeighbor) {
				++nearest;
			} else if (context.workClass == jpegview_linux::PerfWorkClass::DistantSpeculation) {
				++distant;
			}
		}
	}
	Expect(nearest == 1 && distant == 3,
		"decoded prefetch did not separate nearest navigation work from distant speculation");
}

void TestDisplayPrefetchPlannerWorkerSnapshotsAndCancellation() {
	TemporaryDirectory temporary;
	std::vector<jpegview_linux::DisplayPrefetchCandidate> candidates;
	for (int index = 0; index < 4; ++index) {
		const fs::path filename = temporary.path() /
			("planner-" + std::to_string(index) + (index == 0 ? ".svg" : ".jpg"));
		WriteText(filename, "captured source descriptor");
		const auto source = jpegview_linux::DescribeImageSource(filename);
		candidates.push_back({filename, source, static_cast<std::size_t>(index),
			static_cast<std::size_t>(index + 1), {}, false, index != 0});
	}
	std::atomic<int> dimensionReads{0};
	jpegview_linux::DisplayPrefetchPlannerWorker planner(
		[&dimensionReads](const jpegview_linux::SourceDescriptor&, int& width, int& height,
			std::string&, const jpegview_linux::DisplayPrefetchPlannerWorker::Continue& keepGoing) {
			if (!keepGoing()) return false;
			++dimensionReads;
			width = 800;
			height = 600;
			return keepGoing();
		});
	jpegview_linux::DisplayPrefetchPlannerRequest request;
	request.catalogRevision = 17;
	request.descriptorRevision = 23;
	request.viewportRevision = 31;
	request.currentIndex = 1;
	request.pageCount = 4;
	request.preferredDirection = 1;
	request.imageAreaWidth = 640;
	request.imageAreaHeight = 480;
	request.includeSpectrum = true;
	request.maximumCount = 2;
	request.neighbors = {candidates[2], candidates[0], candidates[3]};
	const std::uint64_t generation = planner.Request(request);
	Expect(planner.WaitUntilIdle(std::chrono::seconds(2)),
		"captured JPEG neighbor planning did not finish before its deadline");
	auto ready = planner.TakeReady();
	Expect(ready.size() == 1 && ready.front().generation == generation &&
		ready.front().catalogRevision == request.catalogRevision &&
		ready.front().descriptorRevision == request.descriptorRevision &&
		ready.front().viewportRevision == request.viewportRevision &&
		ready.front().currentIndex == request.currentIndex &&
		ready.front().preferredDirection == request.preferredDirection &&
		ready.front().imageAreaWidth == request.imageAreaWidth &&
		ready.front().imageAreaHeight == request.imageAreaHeight &&
		ready.front().dimensions.size() == 2 && ready.front().requests.size() == 2 &&
		dimensionReads.load() == 2,
		"JPEG planner did not honor the captured revisions or bounded neighbor window");
	const auto& result = ready.front();
	Expect(result.requests[1].fileBackedFormat ==
		jpegview_linux::FileBackedDisplayFormat::Svg &&
		result.requests[1].cacheKey.renderVectorAtTarget && !result.requests[1].decoded &&
		result.includeSpectrum && result.requests[0].includeSpectrum &&
		result.requests[1].includeSpectrum &&
		result.requests[0].cacheKey.includeSpectrum &&
		result.requests[1].cacheKey.includeSpectrum,
		"SVG neighbor planning lost its file-backed vector identity");
	bool fittedRequestsMatchPlanner = true;
	for (const jpegview_linux::DisplayImageRequest& planned : result.requests) {
		const auto candidate = std::find_if(request.neighbors.begin(), request.neighbors.end(),
			[&planned](const jpegview_linux::DisplayPrefetchCandidate& item) {
				return item.source.Key() == planned.source.Key();
			});
		const auto dimensions = std::find_if(result.dimensions.begin(), result.dimensions.end(),
			[&planned](const jpegview_linux::DisplayPrefetchPlannedDimensions& item) {
				return item.source == planned.source.Key();
			});
		if (candidate == request.neighbors.end() || dimensions == result.dimensions.end()) {
			fittedRequestsMatchPlanner = false;
			break;
		}
		const auto rebuilt = jpegview_linux::MakeFittedDisplayPrefetchRequest(*candidate,
			request, dimensions->width, dimensions->height);
		if (!rebuilt.has_value() || rebuilt->cacheKey != planned.cacheKey) {
			fittedRequestsMatchPlanner = false;
			break;
		}
	}
	Expect(fittedRequestsMatchPlanner,
		"provisional neighbor protection computed a different fitted request than planning");
	Expect(jpegview_linux::MatchesDisplayPrefetchSnapshot(result, generation,
		request.catalogRevision, request.descriptorRevision, request.viewportRevision,
		request.currentIndex, request.preferredDirection, request.viewport,
		request.imageAreaWidth, request.imageAreaHeight, true),
		"current planner response did not match its captured catalog and viewport");
	Expect(!jpegview_linux::MatchesDisplayPrefetchSnapshot(result, generation,
		request.catalogRevision + 1, request.descriptorRevision,
		request.viewportRevision, request.currentIndex, request.preferredDirection,
		request.viewport, request.imageAreaWidth, request.imageAreaHeight, true) &&
		!jpegview_linux::MatchesDisplayPrefetchSnapshot(result, generation,
		request.catalogRevision, request.descriptorRevision,
		request.viewportRevision + 1, request.currentIndex, request.preferredDirection,
		request.viewport, request.imageAreaWidth, request.imageAreaHeight, true) &&
		!jpegview_linux::MatchesDisplayPrefetchSnapshot(result, generation,
		request.catalogRevision, request.descriptorRevision,
		request.viewportRevision, request.currentIndex, request.preferredDirection,
		request.viewport, request.imageAreaWidth, request.imageAreaHeight, false),
		"stale catalog, viewport, or histogram planner output remained eligible for application");

	jpegview_linux::DisplayPrefetchPlannerRequest cachedDimensionsRequest = request;
	for (jpegview_linux::DisplayPrefetchCandidate& candidate : cachedDimensionsRequest.neighbors) {
		for (const jpegview_linux::DisplayPrefetchPlannedDimensions& dimensions : result.dimensions) {
			if (candidate.index == dimensions.index && candidate.source.Key() == dimensions.source) {
				candidate.source = candidate.source.WithImageProperties(
					dimensions.width, dimensions.height, false);
				break;
			}
		}
	}
	const std::uint64_t cachedGeneration = planner.Request(cachedDimensionsRequest);
	Expect(planner.WaitUntilIdle(std::chrono::seconds(2)),
		"cached-dimension neighbor plan did not finish before its deadline");
	ready = planner.TakeReady();
	Expect(ready.size() == 1 && ready.front().generation == cachedGeneration &&
		ready.front().dimensions.size() == 2 && dimensionReads.load() == 2,
		"the next neighbor plan reprobed dimensions already returned to the viewer cache");

	std::mutex blockerMutex;
	std::condition_variable blockerChanged;
	bool firstReadStarted = false;
	bool releaseFirstRead = false;
	const std::string blockedPath = candidates[0].filename.string();
	jpegview_linux::DisplayPrefetchPlannerWorker cancellable(
		[&](const jpegview_linux::SourceDescriptor& source, int& width, int& height,
			std::string&, const jpegview_linux::DisplayPrefetchPlannerWorker::Continue& keepGoing) {
			if (source.LogicalPath().string() == blockedPath) {
				std::unique_lock<std::mutex> lock(blockerMutex);
				firstReadStarted = true;
				blockerChanged.notify_all();
				if (!blockerChanged.wait_for(lock, std::chrono::seconds(2),
					[&] { return releaseFirstRead; })) return false;
			}
			if (!keepGoing()) return false;
			width = 320;
			height = 240;
			return true;
		});
	jpegview_linux::DisplayPrefetchPlannerRequest obsolete = request;
	obsolete.maximumCount = 1;
	obsolete.neighbors = {candidates[0]};
	const std::uint64_t obsoleteGeneration = cancellable.Request(obsolete);
	{
		std::unique_lock<std::mutex> lock(blockerMutex);
		Expect(blockerChanged.wait_for(lock, std::chrono::seconds(2),
			[&] { return firstReadStarted; }),
			"cancellable planner did not enter its injected header read");
	}
	jpegview_linux::DisplayPrefetchPlannerRequest replacement = obsolete;
	replacement.catalogRevision++;
	replacement.viewportRevision++;
	replacement.neighbors = {candidates[1]};
	const std::uint64_t replacementGeneration = cancellable.Request(replacement);
	{
		std::lock_guard<std::mutex> lock(blockerMutex);
		releaseFirstRead = true;
	}
	blockerChanged.notify_all();
	Expect(cancellable.WaitUntilIdle(std::chrono::seconds(2)),
		"replacement planner request did not finish after the old read was released");
	ready = cancellable.TakeReady();
	Expect(ready.size() == 1 && ready.front().generation == replacementGeneration &&
		ready.front().catalogRevision == replacement.catalogRevision &&
		ready.front().dimensions.size() == 1 &&
		ready.front().dimensions.front().source == candidates[1].source.Key() &&
		obsoleteGeneration != replacementGeneration,
		"canceled planner work published dimensions from the obsolete catalog snapshot");

	auto& coordinator = jpegview_linux::SourceWorkCoordinator::Global();
	std::atomic<int> admissionDimensionReads{0};
	jpegview_linux::DisplayPrefetchPlannerWorker admissionPlanner(
		[&admissionDimensionReads](const jpegview_linux::SourceDescriptor&, int& width,
			int& height, std::string&, const jpegview_linux::DisplayPrefetchPlannerWorker::Continue& keepGoing) {
		++admissionDimensionReads;
		if (!keepGoing()) return false;
		width = 400;
		height = 300;
		return true;
	});
	jpegview_linux::DisplayPrefetchPlannerRequest admissionRequest = obsolete;
	SourceWorkFailureInjection admissionInjection{
		jpegview_linux::detail::SourceWorkTestHookPoint::ActiveCpuRegistration};
	coordinator.SetTestHookForTesting(ThrowAtSourceWorkHook, &admissionInjection);
	const std::uint64_t failedAdmissionGeneration = admissionPlanner.Request(admissionRequest);
	const bool failedAdmissionIdle = admissionPlanner.WaitUntilIdle(std::chrono::seconds(3));
	coordinator.SetTestHookForTesting(nullptr, nullptr);
	const auto failedAdmissionResults = admissionPlanner.TakeReady();
	const std::uint64_t retriedAdmissionGeneration = admissionPlanner.Request(admissionRequest);
	const bool retriedAdmissionIdle = admissionPlanner.WaitUntilIdle(std::chrono::seconds(3));
	const auto retriedAdmissionResults = admissionPlanner.TakeReady();
	Expect(admissionInjection.fired.load() && failedAdmissionIdle &&
		failedAdmissionResults.size() == 1 &&
		failedAdmissionResults.front().generation == failedAdmissionGeneration &&
		failedAdmissionResults.front().failure.kind ==
			jpegview_linux::WorkerFailureKind::Exception &&
		failedAdmissionResults.front().dimensions.empty() &&
		retriedAdmissionIdle && retriedAdmissionResults.size() == 1 &&
		retriedAdmissionResults.front().generation == retriedAdmissionGeneration &&
		!retriedAdmissionResults.front().failure.Failed() &&
		retriedAdmissionResults.front().dimensions.size() == 1 &&
		admissionDimensionReads.load() == 1,
		"planner admission exception escaped its worker or prevented a valid retry");
}

void TestDisplayPrefetchPlannerNearestContinuation() {
	TemporaryDirectory temporary;
	std::vector<jpegview_linux::DisplayPrefetchCandidate> candidates;
	for (int index = 1; index <= 4; ++index) {
		const fs::path filename = temporary.path() /
			("phase-" + std::to_string(index) + ".jpg");
		WriteText(filename, "captured source descriptor");
		const auto source = jpegview_linux::DescribeImageSource(filename)
			.WithImageProperties(800, 600, false);
		candidates.push_back({filename, source, static_cast<std::size_t>(index - 1),
			static_cast<std::size_t>(index), {}, false, true});
	}
	jpegview_linux::DisplayPrefetchPlannerRequest fullRequest;
	fullRequest.catalogRevision = 7;
	fullRequest.descriptorRevision = 9;
	fullRequest.viewportRevision = 11;
	fullRequest.currentIndex = 0;
	fullRequest.pageCount = candidates.size() + 1;
	fullRequest.imageAreaWidth = 640;
	fullRequest.imageAreaHeight = 480;
	fullRequest.maximumCount = candidates.size();
	fullRequest.maximumPreparedBytes = 8u * 1024u * 1024u;
	fullRequest.neighbors = candidates;
	const auto phases = jpegview_linux::SplitDisplayPrefetchPlannerRequest(fullRequest);
	Expect(phases.nearest.neighbors.size() == 1 &&
		phases.nearest.maximumCount == 1 && phases.distant.has_value() &&
		phases.secondary.neighbors.size() == 1 &&
		phases.secondary.maximumCount == 1 &&
		phases.distant->neighbors.size() == 2 &&
		phases.distant->maximumCount == 2 &&
		phases.nearest.neighbors[0].priority == 1 &&
		phases.secondary.neighbors[0].priority == 2 &&
		phases.distant->neighbors[0].priority == 3 &&
		phases.distant->neighbors[1].priority == 4 &&
		phases.distant->catalogRevision == fullRequest.catalogRevision &&
		phases.distant->viewportRevision == fullRequest.viewportRevision,
		"neighbor planning did not prioritize the direction-selected immediate file");

	const auto firstRequest = jpegview_linux::MakeJpegDisplayImageRequest(
		candidates[0].source, 800, 600, 640, 480, false, 1, {}, 0, false);
	const auto secondaryRequest = jpegview_linux::MakeJpegDisplayImageRequest(
		candidates[1].source, 800, 600, 640, 480, false, 2, {}, 0, false);
	std::size_t firstRequestBytes = 0;
	std::size_t secondaryRequestBytes = 0;
	Expect(jpegview_linux::EstimateDisplayImageBytes(firstRequest, firstRequestBytes),
		"nearest display request did not produce a bounded byte estimate");
	Expect(jpegview_linux::EstimateDisplayImageBytes(secondaryRequest, secondaryRequestBytes),
		"secondary display request did not produce a bounded byte estimate");
	const std::size_t initialBudget = firstRequestBytes + secondaryRequestBytes + 4096;
	jpegview_linux::DisplayPrefetchContinuation continuation(
		{candidates[0].source.Key()}, {candidates[1].source.Key()},
		phases.secondary, phases.distant,
		initialBudget, true, true);
	continuation.TrackNearestRequest(firstRequest);
	continuation.MarkNearestPlannerFinished();
	Expect(!continuation.TakeNextPhaseIfReady().has_value(),
		"secondary planning started before the preferred neighbor was terminal");
	continuation.ResolveNearestRequest(firstRequest.key, true);
	const auto secondary = continuation.TakeNextPhaseIfReady();
	Expect(secondary.has_value() && secondary->priority == 2 &&
		secondary->plannerRequest.has_value() &&
		secondary->plannerRequest->maximumPreparedBytes == initialBudget - firstRequestBytes &&
		secondary->plannerRequest->neighbors.front().priority == 2,
		"preferred-neighbor readiness did not start the opposite neighbor with remaining budget");
	continuation.TrackNearestRequest(secondaryRequest);
	continuation.MarkNearestPlannerFinished();
	Expect(!continuation.TakeNextPhaseIfReady().has_value(),
		"farther planning started before the opposite immediate neighbor was terminal");
	continuation.ResolveNearestRequest(secondaryRequest.key, true);
	const auto distant = continuation.TakeNextPhaseIfReady();
	Expect(distant.has_value() && distant->priority == 3 &&
		distant->plannerRequest.has_value() &&
		distant->plannerRequest->maximumPreparedBytes == initialBudget -
			firstRequestBytes - secondaryRequestBytes &&
		distant->plannerRequest->neighbors.size() == 2 &&
		distant->plannerRequest->neighbors.front().priority == 3,
		"opposite-neighbor readiness did not release farther planning with remaining budget");

	const std::size_t duplicateBudget = firstRequestBytes * 2;
	jpegview_linux::DisplayPrefetchContinuation duplicateContinuation(
		{candidates[0].source.Key()}, {}, phases.secondary, phases.distant,
		duplicateBudget, false, true);
	duplicateContinuation.TrackNearestRequest(firstRequest);
	const auto whileDuplicateUploadSurvives = duplicateContinuation.TakeNextPhaseIfReady();
	Expect(!whileDuplicateUploadSurvives.has_value(),
		"merging duplicate upload payloads released the surviving nearest request early");
	duplicateContinuation.ResolveNearestRequest(firstRequest.key, true);
	const auto afterSurvivingUpload = duplicateContinuation.TakeNextPhaseIfReady();
	Expect(afterSurvivingUpload.has_value() && afterSurvivingUpload->priority == 2 &&
		afterSurvivingUpload->plannerRequest.has_value() &&
		afterSurvivingUpload->plannerRequest->maximumPreparedBytes == duplicateBudget - firstRequestBytes,
		"surviving duplicate upload did not keep its neighbor reservation through publication");

	jpegview_linux::DisplayPrefetchContinuation pendingReuseContinuation(
		{candidates[0].source.Key()}, {candidates[1].source.Key()},
		phases.secondary, phases.distant, initialBudget, false, true);
	pendingReuseContinuation.TrackNearestRequest(firstRequest, "compatible-pending-key");
	pendingReuseContinuation.MarkNearestPlannerFinished();
	Expect(!pendingReuseContinuation.TakeNextPhaseIfReady().has_value(),
		"a reusable but still-uploading nearest texture released the next planner phase");
	pendingReuseContinuation.ResolveNearestRequest("obsolete-pending-key", true);
	Expect(!pendingReuseContinuation.TakeNextPhaseIfReady().has_value(),
		"a stale upload with a different cache key released the nearest planner phase");
	pendingReuseContinuation.ResolveNearestRequest("compatible-pending-key", true);
	const auto afterPendingTexturePublished =
		pendingReuseContinuation.TakeNextPhaseIfReady();
	Expect(afterPendingTexturePublished.has_value() &&
		afterPendingTexturePublished->priority == 2 &&
		afterPendingTexturePublished->plannerRequest.has_value(),
		"texture publication did not release the phase waiting on a reusable pending upload");

	jpegview_linux::DisplayPrefetchContinuation failedContinuation(
		{candidates[0].source.Key()}, {candidates[1].source.Key()},
		phases.secondary, phases.distant, initialBudget, false, true);
	failedContinuation.TrackNearestRequest(firstRequest);
	failedContinuation.ResolveNearestRequest(firstRequest.key, false);
	const auto afterFailure = failedContinuation.TakeNextPhaseIfReady();
	Expect(afterFailure.has_value() && afterFailure->priority == 2 &&
		afterFailure->plannerRequest.has_value() &&
		afterFailure->plannerRequest->maximumPreparedBytes == initialBudget,
		"failed nearest work kept its unused display budget reserved from secondary planning");

	jpegview_linux::DisplayPrefetchContinuation canceledContinuation(
		{candidates[0].source.Key()}, {candidates[1].source.Key()},
		phases.secondary, phases.distant, initialBudget, false, true);
	canceledContinuation.Cancel();
	Expect(!canceledContinuation.TakeNextPhaseIfReady().has_value(),
		"canceled neighbor phase revived its deferred distant plan");

	jpegview_linux::DisplayPrefetchContinuation rasterContinuation(
		{candidates[0].source.Key()}, {candidates[1].source.Key()},
		std::nullopt, std::nullopt, initialBudget, false, true);
	rasterContinuation.ResolveNearestSource(candidates[0].source.Key());
	const auto rasterSecondary = rasterContinuation.TakeNextPhaseIfReady();
	Expect(rasterSecondary.has_value() && rasterSecondary->priority == 2 &&
		!rasterSecondary->plannerRequest.has_value(),
		"generic raster opposite neighbor did not receive an independent second phase");
	rasterContinuation.MarkNearestPlannerFinished();
	Expect(!rasterContinuation.TakeNextPhaseIfReady().has_value(),
		"farther generic work started before the opposite raster was prepared");
	rasterContinuation.ResolveNearestSource(candidates[1].source.Key());
	const auto rasterDistant = rasterContinuation.TakeNextPhaseIfReady();
	Expect(rasterDistant.has_value() && rasterDistant->priority == 3 &&
		!rasterDistant->plannerRequest.has_value(),
		"distant raster prefetch required a JPEG/SVG planner request");
}

void TestDisplayPrefetchPlanningUsesConfiguredCapacity() {
	jpegview_linux::CacheBudgetSnapshot budget;
	budget.capacityBytes = 128u * 1024u * 1024u;
	budget.retainedBytes = 48u * 1024u * 1024u;
	budget.activeWorkingBytes = 256u * 1024u * 1024u;
	budget.uploadStagingBytes = 8u * 1024u * 1024u;
	budget.retainedBytes = budget.capacityBytes;
	Expect(jpegview_linux::DisplayPrefetchPlanningBudgetBytes(budget) ==
		budget.capacityBytes,
		"a full cache of evictable entries incorrectly suppressed nearest-neighbor planning");
	budget.capacityBytes = 0;
	Expect(jpegview_linux::DisplayPrefetchPlanningBudgetBytes(budget) == 0,
		"zero configured cache capacity admitted speculative planning");
}

void TestPendingDisplayUploadNavigationRetention() {
	TemporaryDirectory temporary;
	std::vector<jpegview_linux::SourceKey> sources;
	for (int index = 0; index < 5; ++index) {
		const fs::path filename = temporary.path() /
			("pending-upload-" + std::to_string(index) + ".png");
		WriteText(filename, "stable source identity");
		sources.push_back(jpegview_linux::DescribeImageSource(filename).Key());
	}
	const std::vector<jpegview_linux::SourceKey> neighbors{sources[3], sources[1]};
	Expect(jpegview_linux::ShouldRetainPendingDisplayUpload(
			sources[2], sources[2], neighbors) &&
		jpegview_linux::ShouldRetainPendingDisplayUpload(
			sources[3], sources[2], neighbors) &&
		jpegview_linux::ShouldRetainPendingDisplayUpload(
			sources[1], sources[2], neighbors),
		"navigation did not retain selected and immediate-neighbor staged images");
	Expect(!jpegview_linux::ShouldRetainPendingDisplayUpload(
			sources[0], sources[2], neighbors) &&
		!jpegview_linux::ShouldRetainPendingDisplayUpload(
			jpegview_linux::SourceKey{}, sources[2], neighbors),
		"navigation retained an unrelated or identity-less staged image");
}

void TestSvgNeighborPrefetchUsesTargetRendering() {
	TemporaryDirectory temporary;
	const fs::path large = temporary.path() / "large.svg";
	const fs::path compressed = temporary.path() / "small.svgz";
	const fs::path unknown = temporary.path() / "explicit.data";
	const fs::path malformed = temporary.path() / "malformed.svg";
	const std::string smallDocument =
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"4\" height=\"2\">"
		"<rect width=\"4\" height=\"2\" fill=\"red\"/></svg>";
	WriteText(large,
		"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"9000\" height=\"10000\">"
		"<rect width=\"9000\" height=\"10000\" fill=\"green\"/></svg>");
	WriteBytes(compressed, MakeSvgz(smallDocument));
	WriteText(unknown, smallDocument);
	WriteText(malformed, "<svg broken");
	const fs::path archive = temporary.path() / "vectors.zip";
	WriteZipArchive(archive, {{"small.svg", unknown}});
	const fs::path member = archive / "small.svg";
	jpegview_linux::DisplayPrefetchPlannerRequest plan;
	plan.currentIndex = 0;
	plan.pageCount = 6;
	plan.maximumCount = 5;
	plan.imageAreaWidth = 320;
	plan.imageAreaHeight = 400;
	plan.viewport.noEnlarge = false;
	plan.maximumPreparedBytes = 1024u * 1024u;
	for (const fs::path& filename : {large, compressed, member, unknown, malformed}) {
		const std::size_t position = plan.neighbors.size() + 1;
		plan.neighbors.push_back({filename, jpegview_linux::DescribeImageSource(filename),
			position, position, {}, false, false});
	}
	jpegview_linux::DisplayPrefetchPlannerWorker planner;
	const std::uint64_t generation = planner.Request(plan);
	Expect(planner.WaitUntilIdle(std::chrono::seconds(3)),
		"SVG neighbor dimensions planning did not finish before its deadline");
	const auto results = planner.TakeReady();
	Expect(results.size() == 1 && results.front().generation == generation &&
		!results.front().failure.Failed(), "SVG neighbor planner did not publish its current generation");
#if JPEGVIEW_HAVE_SVG
	const auto& result = results.front();
	Expect(result.requests.size() == 3 && result.dimensions.size() == 3,
		"SVG/SVGZ and archive neighbors were omitted or unknown/malformed sources were admitted");
	jpegview_linux::DisplayImageCache display(plan.maximumPreparedBytes, 1);
	for (const auto& request : result.requests) {
		Expect(request.Valid() && !request.decoded && request.cacheKey.renderVectorAtTarget &&
			request.fileBackedFormat == jpegview_linux::FileBackedDisplayFormat::Svg,
			"SVG neighbor prefetch retained an intrinsic raster instead of its vector source");
		const auto selected = jpegview_linux::MakeSvgDisplayImageRequest(request.source,
			request.sourceWidth, request.sourceHeight, request.targetWidth,
			request.targetHeight, false);
		const auto prepared = display.RequestAndWait(request);
		Expect(prepared && prepared->width <= 320 && prepared->height <= 400 &&
			prepared->bgra.size() <= plan.maximumPreparedBytes &&
			selected.key == request.key && display.Find(selected) == prepared,
			"bounded SVG neighbor pixels were unavailable to the selected display request");
	}
	Expect(result.requests[0].sourceWidth == 9000 && result.requests[0].sourceHeight == 10000 &&
		result.requests[1].targetWidth == 128 && result.requests[1].targetHeight == 64 &&
		result.requests[2].source.Key().backingIdentity ==
			jpegview_linux::DescribeImageSource(archive).Key().backingIdentity,
		"SVG neighbor rendering lost intrinsic geometry, vector upscaling, or archive backing identity");
	plan.maximumPreparedBytes = 0;
	for (std::size_t index = 0; index < 2; ++index) {
		plan.retainedTextures.push_back({result.requests[index].key, result.requests[index].cacheKey});
	}
	planner.Request(plan);
	Expect(planner.WaitUntilIdle(std::chrono::seconds(3)),
		"retained SVG neighbor planning did not finish before its deadline");
	const auto retained = planner.TakeReady();
	Expect(retained.size() == 1 && retained.front().requests.empty() &&
		retained.front().reusableRequests.size() == 2 &&
		retained.front().protectedTextureKeys.size() == 2,
		"SVG neighbor residency was not returned for renderer-thread revalidation");
#else
	Expect(results.front().requests.empty() && results.front().dimensions.empty(),
		"neighbor planning admitted SVG sources without the optional decoder");
#endif
}



void TestFailedDisplayRequestResolutionRecovery() {
	jpegview_linux::DisplayImageRequest failedRequest;
	failedRequest.key = "failed-large-display-request";
	failedRequest.targetWidth = 1200;
	failedRequest.targetHeight = 800;
	const jpegview_linux::DisplayImageTarget unchangedResolution =
		jpegview_linux::ClampDisplayImageTarget(1200, 800, 2400, 1600);
	const jpegview_linux::DisplayImageTarget smallerResolution =
		jpegview_linux::ClampDisplayImageTarget(1200, 800, 600, 400);

	Expect(!jpegview_linux::FailedDisplayRequestNeedsNewResolution(
		failedRequest, failedRequest.key, unchangedResolution),
		"unchanged canonical dimensions stopped suppressing a failed request");
	Expect(jpegview_linux::FailedDisplayRequestNeedsNewResolution(
		failedRequest, failedRequest.key, smallerResolution),
		"a smaller canonical target did not invalidate its failed larger request");
	Expect(!jpegview_linux::FailedDisplayRequestNeedsNewResolution(
		failedRequest, "another-failed-request", smallerResolution),
		"a different failed request key invalidated the current display request");
}

void TestDisplayResolutionRequestCanonicalization() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "resolution-planner.jpg";
	WriteText(filename, "captured source descriptor");
	const jpegview_linux::SourceDescriptor source =
		jpegview_linux::DescribeImageSource(filename).WithImageProperties(400, 250, false);
	Expect(source.Valid(), "resolution planner fixture has no source descriptor");

	const auto sourceResolution = jpegview_linux::MakeJpegDisplayImageRequest(source,
		400, 250, 400, 250, false);
	const jpegview_linux::DisplayImageTarget enlargedTarget =
		jpegview_linux::ClampDisplayImageTarget(400, 250, 800, 500);
	const auto enlarged = jpegview_linux::MakeJpegDisplayImageRequest(source,
		400, 250, enlargedTarget.width, enlargedTarget.height, false);
	Expect(sourceResolution.Valid() && enlarged.Valid() &&
		sourceResolution.key == enlarged.key && enlarged.targetWidth == 400 &&
		enlarged.targetHeight == 250,
		"enlargement above source resolution created a duplicate display request");

	const auto rotatedSourceResolution = jpegview_linux::MakeJpegDisplayImageRequest(
		source, 400, 250, 250, 400, false, 0, {}, 1);
	const jpegview_linux::DisplayImageTarget rotatedTarget =
		jpegview_linux::ClampDisplayImageTarget(400, 250, 500, 800, 1);
	const auto rotatedEnlarged = jpegview_linux::MakeJpegDisplayImageRequest(
		source, 400, 250, rotatedTarget.width, rotatedTarget.height, false, 0, {}, 1);
	Expect(rotatedSourceResolution.Valid() && rotatedEnlarged.Valid() &&
		rotatedSourceResolution.key == rotatedEnlarged.key &&
		rotatedEnlarged.targetWidth == 250 && rotatedEnlarged.targetHeight == 400,
		"rotated spread enlargement did not reuse its source-resolution request");
	const auto histogramRequest = jpegview_linux::MakeJpegDisplayImageRequest(
		source, 400, 250, 400, 250, false, 0, {}, 0, true);
	std::size_t estimatedHistogramBytes = 0;
	Expect(jpegview_linux::EstimateDisplayImageBytes(histogramRequest,
		estimatedHistogramBytes) &&
		estimatedHistogramBytes == 400u * 250u * 4u +
			sizeof(jpegview_linux::GrayscaleSpectrum),
		"prepared-frame estimate omitted retained histogram data");
	const auto fittedRequest = jpegview_linux::MakeJpegDisplayImageRequest(
		source, 400, 250, 100, 63, false);
	const auto processingChangedRequest = jpegview_linux::MakeJpegDisplayImageRequest(
		source, 400, 250, 400, 250, false, 0,
		jpegview_linux::ImageProcessingParams{0.1});
	Expect(jpegview_linux::CanReuseDisplayImageRepresentation(
		fittedRequest.cacheKey, sourceResolution.cacheKey) &&
		!jpegview_linux::CanReuseDisplayImageRepresentation(
			sourceResolution.cacheKey, fittedRequest.cacheKey) &&
		!jpegview_linux::CanReuseDisplayImageRepresentation(
			fittedRequest.cacheKey, processingChangedRequest.cacheKey) &&
		!jpegview_linux::CanReuseDisplayImageRepresentation(
			fittedRequest.cacheKey, histogramRequest.cacheKey) &&
		!jpegview_linux::CanReuseDisplayImageRepresentation(
			fittedRequest.cacheKey, rotatedSourceResolution.cacheKey),
		"larger representation reuse ignored required detail, processing, histogram, or orientation");
}

void TestStaticRasterFileBackedDisplayRequest() {
	TemporaryDirectory temporary;
	const fs::path staticPath = temporary.path() / "static-raster.png";
	const std::vector<std::uint8_t> pixels = {
		0, 0, 255, 0, 0, 255, 0, 255,
		255, 0, 0, 255, 20, 40, 60, 255};
	jpegview_linux::ImageWriteOptions options;
	std::string error;
	Expect(jpegview_linux::WriteImage(staticPath, pixels.data(), 2, 2, options, error),
		"cannot write static raster display fixture: " + error);
	const jpegview_linux::SourceDescriptor source =
		jpegview_linux::DescribeImageSource(staticPath);
	jpegview_linux::DecodedImage decodedValue;
	Expect(jpegview_linux::DecodeImage(staticPath, decodedValue, error) &&
		decodedValue.frames.size() == 1 && !decodedValue.animation,
		"cannot decode static raster display fixture: " + error);
	const auto decoded = std::make_shared<const jpegview_linux::DecodedImage>(
		std::move(decodedValue));
	const auto fileBacked = jpegview_linux::MakeRasterDisplayImageRequest(
		source, 2, 2, 1, 1, false);
	const auto decodedRequest = jpegview_linux::MakeDisplayImageRequest(
		source, decoded, 0, 1, 1, false);
	const auto resizedFileBacked = jpegview_linux::RebuildDisplayImageRequestAtTarget(
		fileBacked, 2, 2);
	const auto resizedDecoded = jpegview_linux::MakeDisplayImageRequest(
		source, decoded, 0, 2, 2, false);
	Expect(fileBacked.Valid() &&
		fileBacked.fileBackedFormat == jpegview_linux::FileBackedDisplayFormat::Raster &&
		fileBacked.cacheKey == decodedRequest.cacheKey &&
		fileBacked.key == decodedRequest.key &&
		resizedFileBacked.fileBackedFormat ==
			jpegview_linux::FileBackedDisplayFormat::Raster &&
		resizedFileBacked.key == resizedDecoded.key,
		"generic file-backed display request changed decoded raster pixel identity");

	jpegview_linux::DisplayImageCache cache(1024 * 1024, 1);
	cache.Request(fileBacked);
	Expect(cache.WaitUntilIdle(std::chrono::seconds(2)),
		"static file-backed raster preparation did not finish on its worker");
	const auto completed = cache.TakeCompleted(1);
	Expect(completed.size() == 1 && completed.front()->sourceIsStatic &&
		completed.front()->source.Metadata().hasDimensions &&
		completed.front()->source.Metadata().width == 2 &&
		completed.front()->source.Metadata().height == 2 &&
		completed.front()->source.Metadata().transparencyKnown &&
		completed.front()->source.Metadata().hasTransparency,
		"static raster preparation did not retain proven source presentation metadata");
	cache.Request(resizedFileBacked);
	Expect(cache.WaitUntilIdle(std::chrono::seconds(2)),
		"static raster replacement target did not finish on its worker");
	const auto resizedCompleted = cache.TakeCompleted(1);
	Expect(resizedCompleted.size() == 1 && resizedCompleted.front()->sourceIsStatic &&
		resizedCompleted.front()->width == 2 && resizedCompleted.front()->height == 2,
		"static raster replacement target was not prepared after its small cached representation");

	const fs::path firstPath = temporary.path() / "animation-first.png";
	const fs::path secondPath = temporary.path() / "animation-second.png";
	const std::vector<std::uint8_t> red = {
		0, 0, 255, 255, 0, 0, 255, 255,
		0, 0, 255, 255, 0, 0, 255, 255};
	const std::vector<std::uint8_t> blue = {
		255, 0, 0, 255, 255, 0, 0, 255,
		255, 0, 0, 255, 255, 0, 0, 255};
	Expect(jpegview_linux::WriteImage(firstPath, red.data(), 2, 2, options, error) &&
		jpegview_linux::WriteImage(secondPath, blue.data(), 2, 2, options, error),
		"cannot write animated raster safety fixtures: " + error);
	const fs::path animationPath = temporary.path() / "animated-raster.png";
	WriteBytes(animationPath, MakeApng(ReadBytes(firstPath), ReadBytes(secondPath)));
	const jpegview_linux::SourceDescriptor animationSource =
		jpegview_linux::DescribeImageSource(animationPath);
	auto animationRequest = jpegview_linux::MakeRasterDisplayImageRequest(
		animationSource, 2, 2, 2, 2, false);
	animationRequest.selectionGeneration = 91;
	jpegview_linux::DisplayImageCache animationCache(1024 * 1024, 1);
	animationCache.Request(animationRequest);
	Expect(animationCache.WaitUntilIdle(std::chrono::seconds(2)),
		"generic raster animation safety check did not finish on its worker");
	const auto animationFailures = animationCache.TakeFailedCompletions();
	Expect(animationCache.TakeCompleted(1).empty() && animationFailures.size() == 1 &&
		animationFailures.front().selectionGeneration == 91,
		"generic raster request incorrectly published an animated source as a static image");
}


void TestDisplayPrefetchUsesFittedResolution() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "fitted-prefetch.jpg";
	const fs::path secondFilename = temporary.path() / "fitted-prefetch-second.jpg";
	WriteText(filename, "captured source descriptor");
	WriteText(secondFilename, "captured source descriptor");
	const jpegview_linux::SourceDescriptor source =
		jpegview_linux::DescribeImageSource(filename).WithImageProperties(400, 250, false);
	const jpegview_linux::SourceDescriptor secondSource =
		jpegview_linux::DescribeImageSource(secondFilename).WithImageProperties(400, 250, false);
	jpegview_linux::DisplayPrefetchCandidate candidate{filename, source, 1, 1,
		{}, false, true};
	jpegview_linux::DisplayPrefetchCandidate secondCandidate{secondFilename,
		secondSource, 2, 2, {}, false, true};
	jpegview_linux::DisplayPrefetchPlannerRequest plan;
	plan.currentIndex = 0;
	plan.pageCount = 3;
	plan.maximumCount = 2;
	plan.imageAreaWidth = 100;
	plan.imageAreaHeight = 80;
	plan.maximumPreparedBytes = 100u * 63u * 4u;
	jpegview_linux::Viewport navigationViewport;
	navigationViewport.SetFitRelativeZoomMode(true);
	navigationViewport.Fit(400, 250, 100, 80);
	navigationViewport.ZoomAt(2.0, 50, 40, 400, 250, 100, 80);
	Expect(!navigationViewport.NavigationSnapshot().fitToWindow &&
		navigationViewport.PrefetchSnapshot().fitToWindow,
		"fit-relative navigation zoom was lost or leaked into the prefetch fit snapshot");
	jpegview_linux::Viewport pendingFitViewport;
	pendingFitViewport.Fit(400, 250, 100, 80);
	pendingFitViewport.Fit(0, 0, 100, 80, true, false);
	const jpegview_linux::ViewportSnapshot pendingFit =
		pendingFitViewport.PrefetchSnapshot();
	Expect(pendingFit.fitToWindow && pendingFit.fillWithCrop && !pendingFit.noEnlarge,
		"fit settings changed before dimensions arrived were omitted from neighbor planning");
	plan.viewport = navigationViewport.NavigationSnapshot();
	plan.neighbors = {candidate, secondCandidate};
	jpegview_linux::DisplayPrefetchPlannerWorker planner(
		[](const jpegview_linux::SourceDescriptor&, int&, int&, std::string&,
			const jpegview_linux::DisplayPrefetchPlannerWorker::Continue&) {
			return false;
		});
	const std::uint64_t generation = planner.Request(plan);
	Expect(planner.WaitUntilIdle(std::chrono::seconds(2)),
		"fitted neighbor planning did not finish before its deadline");
	const auto results = planner.TakeReady();
	Expect(results.size() == 1 && results.front().generation == generation &&
		results.front().requests.size() == 1,
		"neighbor planner did not enforce its estimated prepared-frame byte budget");
	const jpegview_linux::DisplayImageRequest& neighbor = results.front().requests.front();
	Expect(neighbor.targetWidth == 100 && neighbor.targetHeight == 63,
		"neighbor prefetch inherited the selected image's magnified viewport");
	std::size_t estimatedBytes = 0;
	Expect(jpegview_linux::EstimateDisplayImageBytes(neighbor, estimatedBytes) &&
		estimatedBytes == plan.maximumPreparedBytes &&
		neighbor.filename == filename && results.front().protectedTextureKeys.size() == 1,
		"neighbor admission did not use its actual fitted-frame byte estimate");
	const auto secondRetained = jpegview_linux::MakeJpegDisplayImageRequest(
		secondSource, 400, 250, neighbor.targetWidth, neighbor.targetHeight, false, 2);
	plan.retainedTextures = {{secondRetained.key, secondRetained.cacheKey}};
	const std::uint64_t fullBudgetGeneration = planner.Request(plan);
	Expect(planner.WaitUntilIdle(std::chrono::seconds(2)),
		"full-budget nearest-neighbor planning did not finish before its deadline");
	const auto fullBudgetResults = planner.TakeReady();
	Expect(fullBudgetResults.size() == 1 &&
		fullBudgetResults.front().generation == fullBudgetGeneration &&
		fullBudgetResults.front().requests.size() == 1 &&
		fullBudgetResults.front().requests.front().key == neighbor.key &&
		fullBudgetResults.front().reusableRequests.size() == 1 &&
		fullBudgetResults.front().protectedTextureKeys.size() == 2 &&
		std::find(fullBudgetResults.front().protectedTextureKeys.begin(),
			fullBudgetResults.front().protectedTextureKeys.end(), secondRetained.key) !=
			fullBudgetResults.front().protectedTextureKeys.end() &&
		fullBudgetResults.front().protectedTextureCacheKeys.size() == 2 &&
		std::find(fullBudgetResults.front().protectedTextureCacheKeys.begin(),
			fullBudgetResults.front().protectedTextureCacheKeys.end(),
			secondRetained.cacheKey) !=
			fullBudgetResults.front().protectedTextureCacheKeys.end(),
		"budget exhaustion skipped protection for a retained second nearest texture");
	const auto retainedHigherResolution = jpegview_linux::MakeJpegDisplayImageRequest(
		source, 400, 250, 400, 250, false, 1);
	plan.maximumCount = 2;
	plan.neighbors = {candidate, secondCandidate};
	plan.maximumPreparedBytes = 2u * 100u * 63u * 4u;
	plan.retainedTextures = {{retainedHigherResolution.key,
		retainedHigherResolution.cacheKey}};
	const std::uint64_t higherResolutionGeneration = planner.Request(plan);
	Expect(planner.WaitUntilIdle(std::chrono::seconds(2)),
		"higher-resolution retained-neighbor planning did not finish before its deadline");
	const auto higherResolutionResults = planner.TakeReady();
	Expect(higherResolutionResults.size() == 1 &&
		higherResolutionResults.front().generation == higherResolutionGeneration &&
		higherResolutionResults.front().requests.size() == 1 &&
		higherResolutionResults.front().requests.front().filename == secondFilename &&
		higherResolutionResults.front().reusableRequests.size() == 1 &&
		higherResolutionResults.front().protectedTextureKeys.size() == 2 &&
		std::find(higherResolutionResults.front().protectedTextureKeys.begin(),
			higherResolutionResults.front().protectedTextureKeys.end(),
			retainedHigherResolution.key) !=
			higherResolutionResults.front().protectedTextureKeys.end() &&
		std::find(higherResolutionResults.front().protectedTextureCacheKeys.begin(),
			higherResolutionResults.front().protectedTextureCacheKeys.end(),
			retainedHigherResolution.cacheKey) !=
			higherResolutionResults.front().protectedTextureCacheKeys.end(),
		"fitted planning duplicated or failed to protect a retained source-resolution neighbor");
	plan.maximumPreparedBytes = 0;
	plan.retainedTextures = {{secondRetained.key, secondRetained.cacheKey}};
	const std::uint64_t zeroBudgetGeneration = planner.Request(plan);
	Expect(planner.WaitUntilIdle(std::chrono::seconds(2)),
		"zero-budget nearest-neighbor planning did not finish before its deadline");
	const auto zeroBudgetResults = planner.TakeReady();
	Expect(zeroBudgetResults.size() == 1 &&
		zeroBudgetResults.front().generation == zeroBudgetGeneration &&
		zeroBudgetResults.front().requests.empty() &&
		zeroBudgetResults.front().reusableRequests.size() == 1 &&
		zeroBudgetResults.front().protectedTextureKeys.size() == 1 &&
		zeroBudgetResults.front().protectedTextureKeys.front() == secondRetained.key,
		"zero prepared-byte budget skipped protection for a retained nearest texture");
	plan.maximumCount = 1;
	plan.neighbors.resize(1);
	plan.maximumPreparedBytes = 100u * 63u * 4u;
	plan.retainedTextures = {{neighbor.key, neighbor.cacheKey}};
	const std::uint64_t retainedGeneration = planner.Request(plan);
	Expect(planner.WaitUntilIdle(std::chrono::seconds(2)),
		"retained nearest-neighbor planning did not finish before its deadline");
	const auto retainedResults = planner.TakeReady();
	Expect(retainedResults.size() == 1 &&
		retainedResults.front().generation == retainedGeneration &&
		retainedResults.front().requests.empty() &&
		retainedResults.front().reusableRequests.size() == 1 &&
		retainedResults.front().protectedTextureKeys.size() == 1 &&
		retainedResults.front().protectedTextureKeys.front() == neighbor.key &&
		retainedResults.front().protectedTextureCacheKeys.size() == 1 &&
		retainedResults.front().protectedTextureCacheKeys.front() == neighbor.cacheKey,
		"retained nearest texture was not protected when its replacement request was skipped");

	const fs::path decodedNeighborPath = temporary.path() / "decoded-neighbor.png";
	WriteText(decodedNeighborPath, "decoded neighbor source descriptor");
	const jpegview_linux::SourceDescriptor decodedNeighborSource =
		jpegview_linux::DescribeImageSource(decodedNeighborPath).WithImageProperties(
			400, 250, false);
	auto decodedNeighbor = std::make_shared<jpegview_linux::DecodedImage>();
	decodedNeighbor->frames.push_back({400, 250, std::vector<std::uint8_t>(
		400u * 250u * 4u), false, 0});
	const auto decodedFitRequest = jpegview_linux::MakeDisplayImageRequest(
		decodedNeighborSource, decodedNeighbor, 0, 100, 63, false, 1);
	const auto decodedSourceResolution = jpegview_linux::MakeDisplayImageRequest(
		decodedNeighborSource, decodedNeighbor, 0, 400, 250, false, 1);
	const std::vector<jpegview_linux::RetainedDisplayTexture> decodedRetainedTextures = {
		{decodedSourceResolution.key, decodedSourceResolution.cacheKey}};
	const jpegview_linux::RetainedDisplayTexture* decodedReuse =
		jpegview_linux::FindReusableRetainedDisplayTexture(decodedFitRequest.cacheKey,
			decodedRetainedTextures);
	Expect(decodedFitRequest.Valid() && decodedSourceResolution.Valid() &&
		decodedNeighborPath.extension() == ".png" && decodedReuse != nullptr &&
		decodedReuse->key == decodedSourceResolution.key &&
		decodedReuse->cacheKey == decodedSourceResolution.cacheKey &&
		jpegview_linux::CanReuseDisplayImageRepresentation(decodedFitRequest.cacheKey,
			decodedReuse->cacheKey),
		"decoded non-JPEG neighbor did not reuse and protect its retained higher-resolution texture");
}

void TestCurrentDisplayPanAndZoomRequestReuse() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "pan-reuse.jpg";
	WriteText(filename, "captured source descriptor");
	const jpegview_linux::SourceDescriptor source =
		jpegview_linux::DescribeImageSource(filename).WithImageProperties(400, 250, false);
	jpegview_linux::Viewport viewport;
	viewport.SetFitRelativeZoomMode(false);
	viewport.Fit(400, 250, 100, 80);
	std::atomic<std::size_t> preparations{0};
	jpegview_linux::DisplayImageCache cache(1024 * 1024, 1,
		[&preparations](const jpegview_linux::DisplayImageRequest& request) {
			++preparations;
			return DisplayCachePreparedTestImage(request);
		});
	const auto prepareOnce = [&](const jpegview_linux::DisplayImageRequest& request) {
		if (cache.Find(request)) return;
		cache.Request(request);
		Expect(cache.WaitUntilIdle(std::chrono::seconds(2)),
			"display preparation did not finish before its deadline");
	};
	const auto requestForViewport = [&] {
		const auto destination = viewport.Destination(400, 250, 100, 80);
		const jpegview_linux::DisplayImageTarget resolution =
			jpegview_linux::ClampDisplayImageTarget(400, 250,
				destination.width, destination.height);
		return jpegview_linux::MakeJpegDisplayImageRequest(source, 400, 250,
			resolution.width, resolution.height, false);
	};
	const auto fit = requestForViewport();
	prepareOnce(fit);
	viewport.ActualSize();
	const auto actual = requestForViewport();
	prepareOnce(actual);
	viewport.ZoomAt(1.1, 50, 40, 400, 250, 100, 80);
	const auto zoomBurst = requestForViewport();
	viewport.ZoomAt(2.0, 50, 40, 400, 250, 100, 80);
	const auto enlarged = requestForViewport();
	prepareOnce(enlarged);
	viewport.Pan(12.0, -8.0);
	const auto panned = requestForViewport();
	prepareOnce(panned);
	viewport.Fit(400, 250, 100, 80);
	prepareOnce(requestForViewport());
	Expect(preparations.load() == 2,
		"fit, actual-size, enlargement, pan, or fit return repeated sufficient preparation");
	const auto changedProcessing = jpegview_linux::MakeJpegDisplayImageRequest(source,
		400, 250, 400, 250, false, 0,
		jpegview_linux::ImageProcessingParams{0.1});
	prepareOnce(changedProcessing);
	Expect(preparations.load() == 3,
		"changed processing did not request a distinct prepared frame");
	Expect(zoomBurst.key == actual.key && enlarged.key == actual.key &&
		panned.key == actual.key && cache.Find(changedProcessing),
		"zoom burst and pan did not reuse source pixels or preserve processing identity");
}

void TestRotatedSpreadPartnerResolutionAndAdmission() {
	TemporaryDirectory temporary;
	const fs::path anchorPath = temporary.path() / "spread-anchor.jpg";
	const fs::path partnerPath = temporary.path() / "spread-partner.jpg";
	WriteText(anchorPath, "captured anchor source descriptor");
	WriteText(partnerPath, "captured partner source descriptor");
	const jpegview_linux::SourceDescriptor anchorSource =
		jpegview_linux::DescribeImageSource(anchorPath).WithImageProperties(600, 900, false);
	const jpegview_linux::SourceDescriptor partnerSource =
		jpegview_linux::DescribeImageSource(partnerPath).WithImageProperties(600, 1200, false);
	const jpegview_linux::PageDimensions anchorDimensions{600, 900};
	const jpegview_linux::PageDimensions partnerDimensions{600, 1200};
	const auto spread = jpegview_linux::BuildDoublePageSpread(1, 3,
		anchorDimensions, partnerDimensions, {true, false}, true, 1);
	Expect(spread.has_value(), "rotated source-resolution fixture did not form a spread");

	jpegview_linux::Viewport viewport;
	viewport.Restore({false, false, true, 2.0, 2.0}, spread->canvasWidth,
		spread->canvasHeight, 2800, 3000);
	const jpegview_linux::ViewportRect canvas = viewport.Destination(
		spread->canvasWidth, spread->canvasHeight, 2800, 3000);
	const auto placementSize = [&](const jpegview_linux::SpreadPagePlacement& page) {
		const int left = static_cast<int>(std::lround(
			static_cast<double>(canvas.width) * page.x / spread->canvasWidth));
		const int top = static_cast<int>(std::lround(
			static_cast<double>(canvas.height) * page.y / spread->canvasHeight));
		const int right = static_cast<int>(std::lround(
			static_cast<double>(canvas.width) * (page.x + page.width) /
				spread->canvasWidth));
		const int bottom = static_cast<int>(std::lround(
			static_cast<double>(canvas.height) * (page.y + page.height) /
				spread->canvasHeight));
		return jpegview_linux::DisplayImageTarget{right - left, bottom - top};
	};
	const jpegview_linux::DisplayImageTarget enlargedPartner = placementSize(spread->nextPage);
	const jpegview_linux::DisplayImageTarget canonicalPartner =
		jpegview_linux::ClampDisplayImageTarget(partnerDimensions.width,
			partnerDimensions.height, enlargedPartner.width, enlargedPartner.height,
			spread->clockwiseQuarterTurns);
	Expect(enlargedPartner.width > partnerDimensions.height &&
		enlargedPartner.height > partnerDimensions.width &&
		canonicalPartner.width == partnerDimensions.height &&
		canonicalPartner.height == partnerDimensions.width,
		"zoomed rotated spread partner was not clamped to its oriented source resolution");
	const auto partnerAtZoom = jpegview_linux::MakeJpegDisplayImageRequest(
		partnerSource, partnerDimensions.width, partnerDimensions.height,
		canonicalPartner.width, canonicalPartner.height, false, 1, {},
		spread->clockwiseQuarterTurns);
	const jpegview_linux::DisplayImageTarget stillLargerPartner =
		jpegview_linux::ClampDisplayImageTarget(partnerDimensions.width,
			partnerDimensions.height, enlargedPartner.width * 2,
			enlargedPartner.height * 2, spread->clockwiseQuarterTurns);
	const auto partnerAtLargerZoom = jpegview_linux::MakeJpegDisplayImageRequest(
		partnerSource, partnerDimensions.width, partnerDimensions.height,
		stillLargerPartner.width, stillLargerPartner.height, false, 1, {},
		spread->clockwiseQuarterTurns);
	Expect(partnerAtZoom.Valid() && partnerAtLargerZoom.Valid() &&
		stillLargerPartner.width == canonicalPartner.width &&
		stillLargerPartner.height == canonicalPartner.height &&
		partnerAtZoom.key == partnerAtLargerZoom.key,
		"additional spread enlargement created another rotated partner request");

	const jpegview_linux::DisplayImageTarget enlargedAnchor = placementSize(spread->currentPage);
	const jpegview_linux::DisplayImageTarget canonicalAnchor =
		jpegview_linux::ClampDisplayImageTarget(anchorDimensions.width,
			anchorDimensions.height, enlargedAnchor.width, enlargedAnchor.height);
	const auto anchorRequest = jpegview_linux::MakeJpegDisplayImageRequest(anchorSource,
		anchorDimensions.width, anchorDimensions.height, canonicalAnchor.width,
		canonicalAnchor.height, false);
	std::size_t anchorBytes = 0;
	std::size_t partnerBytes = 0;
	Expect(jpegview_linux::EstimateDisplayImageBytes(anchorRequest, anchorBytes) &&
		jpegview_linux::EstimateDisplayImageBytes(partnerAtZoom, partnerBytes),
		"canonical spread frame sizes could not be estimated");
	const std::size_t canonicalPairBytes = anchorBytes + partnerBytes;
	const std::size_t rawPartnerBytes = static_cast<std::size_t>(enlargedPartner.width) *
		static_cast<std::size_t>(enlargedPartner.height) * 4;
	jpegview_linux::PresentationController presentation;
	const auto decision = presentation.PlanSpreadRequests({true, anchorBytes,
		partnerBytes, canonicalPairBytes, false});
	Expect(rawPartnerBytes > canonicalPairBytes &&
		decision.action == jpegview_linux::SpreadRequestAction::StartSpreadRequests,
		"spread admission rejected source-resolution textures based on enlarged destination bytes");

	const fs::path budgetPartnerPath = temporary.path() / "spread-budget-partner.jpg";
	WriteText(budgetPartnerPath, "captured budget partner source descriptor");
	const jpegview_linux::SourceDescriptor budgetPartnerSource =
		jpegview_linux::DescribeImageSource(budgetPartnerPath).WithImageProperties(
			600, 900, false);
	const auto actualSizeAnchor = jpegview_linux::MakeJpegDisplayImageRequest(
		anchorSource, 600, 900, 600, 900, false);
	const auto fittedAnchor = jpegview_linux::MakeJpegDisplayImageRequest(
		anchorSource, 600, 900, 400, 600, false);
	const auto fittedPartner = jpegview_linux::MakeJpegDisplayImageRequest(
		budgetPartnerSource, 600, 900, 400, 600, false);
	std::size_t actualSizeAnchorBytes = 0;
	std::size_t fittedAnchorBytes = 0;
	std::size_t fittedPartnerBytes = 0;
	Expect(jpegview_linux::EstimateDisplayImageBytes(actualSizeAnchor,
		actualSizeAnchorBytes) && jpegview_linux::EstimateDisplayImageBytes(
			fittedAnchor, fittedAnchorBytes) &&
		jpegview_linux::EstimateDisplayImageBytes(fittedPartner, fittedPartnerBytes),
		"actual-size to fitted spread fixture sizes could not be estimated");
	const std::size_t spreadBudget = 2500u * 1024u;
	const auto actualSizeSpread = presentation.PlanSpreadRequests({true,
		actualSizeAnchorBytes, fittedPartnerBytes, spreadBudget, false});
	const auto fittedSpread = presentation.PlanSpreadRequests({true,
		fittedAnchorBytes, fittedPartnerBytes, spreadBudget, false});
	Expect(actualSizeAnchorBytes + fittedPartnerBytes > spreadBudget &&
		fittedAnchorBytes + fittedPartnerBytes <= spreadBudget &&
		actualSizeSpread.action ==
			jpegview_linux::SpreadRequestAction::ReturnToSinglePage &&
		fittedSpread.action == jpegview_linux::SpreadRequestAction::StartSpreadRequests,
		"actual-size anchor admission did not permit retrying with a fitted anchor after returning to fit");
}

void TestDisplayPreparationControllerOwnsGenerationTaggedCompletions() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "controller-neighbor.jpg";
	WriteText(filename, "captured JPEG descriptor");
	const jpegview_linux::SourceDescriptor source =
		jpegview_linux::DescribeImageSource(filename);
	std::atomic<int> dimensionReads{0};
	jpegview_linux::DisplayPreparationController controller(
		[&dimensionReads](const jpegview_linux::SourceDescriptor&, int& width, int& height,
			std::string&, const jpegview_linux::DisplayPrefetchPlannerWorker::Continue& keepGoing) {
			if (!keepGoing()) return false;
			++dimensionReads;
			width = 640;
			height = 480;
			return keepGoing();
		});

	jpegview_linux::DisplayPrefetchPlannerRequest plan;
	plan.catalogRevision = 4;
	plan.descriptorRevision = 7;
	plan.viewportRevision = controller.AdvanceViewportRevision();
	plan.currentIndex = 0;
	plan.pageCount = 2;
	plan.imageAreaWidth = 800;
	plan.imageAreaHeight = 600;
	plan.maximumCount = 1;
	plan.neighbors.push_back({filename, source, 1, 1, {}, false, true});
	const std::uint64_t planGeneration = controller.RequestPlan(plan);
	Expect(planGeneration != 0 && controller.WaitUntilPlanIdle(std::chrono::seconds(2)),
		"display-preparation controller did not complete its captured plan");
	const auto planned = controller.TakePlanResults();
	Expect(planned.size() == 1 && planned.front().generation == planGeneration &&
		planned.front().dimensions.size() == 1 && dimensionReads.load() == 1,
		"display-preparation controller lost the planner generation or dimensions result");

	const std::uint64_t firstBatch = controller.BeginRequestBatch();
	const auto channel = controller.RequestChannel();
	jpegview_linux::DisplayImageRequest firstRequest;
	firstRequest.key = "first-generation-request";
	Expect(firstBatch != 0 && channel && channel->Publish(firstBatch, firstRequest),
		"active display batch rejected a generation-matched request completion");
	const auto firstReady = controller.TakeRequestBatch(firstBatch);
	Expect(firstReady.size() == 1 && firstReady.front().key == firstRequest.key,
		"event-thread drain did not transfer the owned request completion");

	const std::uint64_t replacementBatch = controller.BeginRequestBatch();
	jpegview_linux::DisplayImageRequest staleRequest;
	staleRequest.key = "stale-generation-request";
	jpegview_linux::DisplayImageRequest replacementRequest;
	replacementRequest.key = "replacement-generation-request";
	Expect(replacementBatch > firstBatch && !channel->Publish(firstBatch, staleRequest) &&
		channel->Publish(replacementBatch, replacementRequest),
		"replaced batch accepted stale work or rejected its current generation");
	controller.CancelRequestBatch(replacementBatch);
	Expect(controller.TakeRequestBatch(replacementBatch).empty() &&
		!channel->Publish(replacementBatch, replacementRequest),
		"canceled batch published or retained a late completion");
	const std::uint64_t boundedBatch = controller.BeginRequestBatch();
	bool acceptedAllBoundedRequests = boundedBatch != 0;
	for (std::size_t index = 0;
		index < jpegview_linux::kMaximumDisplayPreparationCompletions; ++index) {
		jpegview_linux::DisplayImageRequest request;
		request.key = "bounded-request-" + std::to_string(index);
		acceptedAllBoundedRequests = acceptedAllBoundedRequests &&
			channel->Publish(boundedBatch, std::move(request));
	}
	jpegview_linux::DisplayImageRequest overflowRequest;
	overflowRequest.key = "overflow-request";
	Expect(acceptedAllBoundedRequests &&
		!channel->Publish(boundedBatch, std::move(overflowRequest)) &&
		controller.TakeRequestBatch(boundedBatch).size() ==
			jpegview_linux::kMaximumDisplayPreparationCompletions,
		"display-preparation channel exceeded its explicit completion bound");
	controller.Shutdown();
	Expect(!channel->Publish(boundedBatch, replacementRequest),
		"a retained worker channel accepted work after explicit shutdown");
}

void TestViewportInvalidationRetainsCurrentActiveSpreadBatch() {
	jpegview_linux::WorkBatchGate activeSpreadGate;
	jpegview_linux::WorkBatchGate speculativePlannerGate;
	std::mutex activeMutex;
	std::condition_variable activeChanged;
	bool activeReaderStarted = false;
	bool releaseActiveReader = false;
	int activeDimensionsPublications = 0;
	int activeWidth = 0;
	int activeHeight = 0;
	std::uint64_t currentSpreadGeneration = 19;
	const std::uint64_t capturedSpreadGeneration = currentSpreadGeneration;
	std::thread blockedDimensionsReader([&] {
		{
			std::unique_lock<std::mutex> lock(activeMutex);
			activeReaderStarted = true;
			activeChanged.notify_all();
			activeChanged.wait(lock, [&] { return releaseActiveReader; });
		}
		(void)activeSpreadGate.Publish([&] {
			if (currentSpreadGeneration != capturedSpreadGeneration) return;
			activeWidth = 640;
			activeHeight = 480;
			++activeDimensionsPublications;
		});
	});

	std::mutex plannerMutex;
	std::condition_variable plannerChanged;
	bool plannerCompletionCopied = false;
	bool releasePlannerCompletion = false;
	int stalePlannerPublications = 0;
	std::uint64_t currentPlannerGeneration = 31;
	const std::uint64_t capturedPlannerGeneration = currentPlannerGeneration;
	std::thread blockedPlannerCompletion([&] {
		{
			std::unique_lock<std::mutex> lock(plannerMutex);
			plannerCompletionCopied = true;
			plannerChanged.notify_all();
			plannerChanged.wait(lock, [&] { return releasePlannerCompletion; });
		}
		(void)speculativePlannerGate.Publish([&] {
			if (currentPlannerGeneration == capturedPlannerGeneration) {
				++stalePlannerPublications;
			}
		});
	});

	bool activeReaderBlocked = false;
	{
		std::unique_lock<std::mutex> lock(activeMutex);
		activeReaderBlocked = activeChanged.wait_for(lock, std::chrono::seconds(2),
			[&] { return activeReaderStarted; });
	}
	bool plannerCompletionBlocked = false;
	{
		std::unique_lock<std::mutex> lock(plannerMutex);
		plannerCompletionBlocked = plannerChanged.wait_for(lock, std::chrono::seconds(2),
			[&] { return plannerCompletionCopied; });
	}
	for (int invalidation = 0; invalidation < 3; ++invalidation) {
		if (jpegview_linux::ShouldDeactivateDisplayPrefetchBatch(
			jpegview_linux::DisplayPrefetchBatchOwner::ActiveSpread,
			jpegview_linux::DisplayPrefetchBatchInvalidation::ViewportChanged,
			currentSpreadGeneration == capturedSpreadGeneration)) {
			activeSpreadGate.Deactivate();
		}
		if (jpegview_linux::ShouldDeactivateDisplayPrefetchBatch(
			jpegview_linux::DisplayPrefetchBatchOwner::NeighborPlanner,
			jpegview_linux::DisplayPrefetchBatchInvalidation::ViewportChanged, false)) {
			speculativePlannerGate.Deactivate();
		}
		++currentPlannerGeneration;
	}
	{
		std::lock_guard<std::mutex> lock(activeMutex);
		releaseActiveReader = true;
	}
	activeChanged.notify_all();
	{
		std::lock_guard<std::mutex> lock(plannerMutex);
		releasePlannerCompletion = true;
	}
	plannerChanged.notify_all();
	blockedDimensionsReader.join();
	blockedPlannerCompletion.join();
	Expect(activeReaderBlocked && plannerCompletionBlocked &&
		activeDimensionsPublications == 1 && activeWidth == 640 && activeHeight == 480 &&
		stalePlannerPublications == 0 &&
		currentPlannerGeneration != capturedPlannerGeneration,
		"viewport invalidation dropped current active-spread dimensions or admitted stale planner work");

	jpegview_linux::WorkBatchGate replacedSpreadGate;
	std::mutex replacementMutex;
	std::condition_variable replacementChanged;
	bool replacementReaderStarted = false;
	bool releaseReplacementReader = false;
	int replacedPublications = 0;
	currentSpreadGeneration = 44;
	const std::uint64_t replacedGeneration = currentSpreadGeneration;
	std::thread replacedDimensionsReader([&] {
		{
			std::unique_lock<std::mutex> lock(replacementMutex);
			replacementReaderStarted = true;
			replacementChanged.notify_all();
			replacementChanged.wait(lock, [&] { return releaseReplacementReader; });
		}
		(void)replacedSpreadGate.Publish([&] {
			if (currentSpreadGeneration == replacedGeneration) ++replacedPublications;
		});
	});
	bool replacementReaderBlocked = false;
	{
		std::unique_lock<std::mutex> lock(replacementMutex);
		replacementReaderBlocked = replacementChanged.wait_for(lock, std::chrono::seconds(2),
			[&] { return replacementReaderStarted; });
	}
	const bool deactivateReplacement = jpegview_linux::ShouldDeactivateDisplayPrefetchBatch(
		jpegview_linux::DisplayPrefetchBatchOwner::ActiveSpread,
		jpegview_linux::DisplayPrefetchBatchInvalidation::OwnerChanged, false);
	if (deactivateReplacement) replacedSpreadGate.Deactivate();
	++currentSpreadGeneration;
	{
		std::lock_guard<std::mutex> lock(replacementMutex);
		releaseReplacementReader = true;
	}
	replacementChanged.notify_all();
	replacedDimensionsReader.join();
	Expect(replacementReaderBlocked && deactivateReplacement && replacedPublications == 0,
		"source replacement allowed a blocked active-spread dimensions result to publish");
}

void TestDisplayPrefetchRequestMergeCompletionOrders() {
	const auto request = [](const std::string& key) {
		jpegview_linux::DisplayImageRequest value;
		value.key = key;
		return value;
	};
	const std::vector<jpegview_linux::DisplayImageRequest> jpegRequests{
		request("jpeg-forward"), request("jpeg-backward")};
	const std::vector<jpegview_linux::DisplayImageRequest> decodedRequests{
		request("decoded-forward"), request("decoded-backward")};
	const auto preservesBothSets = [](const std::vector<jpegview_linux::DisplayImageRequest>& merged) {
		std::set<std::string> keys;
		for (const auto& item : merged) keys.insert(item.key);
		return merged.size() == 4 && keys.size() == 4 &&
			keys.find("jpeg-forward") != keys.end() &&
			keys.find("jpeg-backward") != keys.end() &&
			keys.find("decoded-forward") != keys.end() &&
			keys.find("decoded-backward") != keys.end();
	};

	std::vector<jpegview_linux::DisplayImageRequest> merged;
	jpegview_linux::AppendDisplayPrefetchRequests(merged, jpegRequests);
	jpegview_linux::AppendDisplayPrefetchRequests(merged, decodedRequests);
	Expect(preservesBothSets(merged),
		"decoded neighbors arriving after JPEG planning replaced the JPEG request set");
	merged.clear();
	jpegview_linux::AppendDisplayPrefetchRequests(merged, decodedRequests);
	jpegview_linux::AppendDisplayPrefetchRequests(merged, jpegRequests);
	Expect(preservesBothSets(merged),
		"JPEG planning arriving after decoded neighbors replaced the decoded request set");
}

void TestExifMetadataWorkerReloadAndStaleResultRejection() {
	TemporaryDirectory temporary;
	const fs::path firstPath = temporary.path() / "metadata-first.jpg";
	const fs::path secondPath = temporary.path() / "metadata-second.jpg";
	WriteText(firstPath, "first JPEG source");
	WriteText(secondPath, "second JPEG source");
	const auto firstSource = jpegview_linux::DescribeImageSource(firstPath);
	const auto secondSource = jpegview_linux::DescribeImageSource(secondPath);
	std::mutex blockerMutex;
	std::condition_variable blockerChanged;
	bool firstReadStarted = false;
	bool releaseFirstRead = false;
	std::atomic<int> reads{0};
	jpegview_linux::ExifMetadataWorker worker(
		[&](const fs::path& filename, jpegview_linux::ExifInfo& info, std::string&) {
			const int read = ++reads;
			if (filename == firstPath) {
				std::unique_lock<std::mutex> lock(blockerMutex);
				firstReadStarted = true;
				blockerChanged.notify_all();
				if (!blockerChanged.wait_for(lock, std::chrono::seconds(2),
					[&] { return releaseFirstRead; })) return false;
			}
			info.hasExif = true;
			info.cameraModel = "metadata-read-" + std::to_string(read);
			if (filename == secondPath) info.dateTime = "2024:05:06 07:08:09";
			return true;
		});
	const std::uint64_t staleGeneration = worker.Request(firstSource);
	{
		std::unique_lock<std::mutex> lock(blockerMutex);
		Expect(blockerChanged.wait_for(lock, std::chrono::seconds(2),
			[&] { return firstReadStarted; }),
			"EXIF worker did not enter the injected slow metadata read");
	}
	const std::uint64_t currentGeneration = worker.Request(secondSource);
	jpegview_linux::DeferredExifDateAction deferredDateAction;
	deferredDateAction.Begin(secondPath, secondSource.Key(), currentGeneration);
	Expect(deferredDateAction.MustDeferFor(secondPath, secondSource.Key()) &&
		deferredDateAction.Defer(secondPath, secondSource.Key()),
		"EXIF-date action did not wait for the delayed matching metadata request");
	{
		std::lock_guard<std::mutex> lock(blockerMutex);
		releaseFirstRead = true;
	}
	blockerChanged.notify_all();
	Expect(worker.WaitUntilIdle(std::chrono::seconds(2)),
		"replacement EXIF read did not finish before its deadline");
	auto ready = worker.TakeReady();
	Expect(ready.size() == 1 && ready.front().source == secondSource.Key() &&
		ready.front().generation == currentGeneration &&
		jpegview_linux::IsCurrentExifMetadataResult(ready.front(),
			currentGeneration, secondSource.Key()) &&
		!jpegview_linux::IsCurrentExifMetadataResult(ready.front(),
			staleGeneration, firstSource.Key()),
		"late EXIF data from a previous image could replace the selected image metadata");
	Expect(reads.load() == 2,
		"obsolete EXIF result was allowed to replace the current worker request");
	Expect(ready.front().metadata.dateTime == "2024:05:06 07:08:09",
		"delayed EXIF result did not carry the usable date for the selected image");
	const auto metadataFirst = deferredDateAction.Complete(
		ready.front(), secondPath, secondSource.Key());
	Expect(metadataFirst.matchedPendingRead && !metadataFirst.runDeferredAction &&
		deferredDateAction.MustDeferFor(secondPath, secondSource.Key()),
		"EXIF date changed the source while a cold dimensions read could still be active");
	const auto committedAfterMetadata = deferredDateAction.MarkImageCommitted(
		secondPath, secondSource.Key());
	Expect(committedAfterMetadata.runDeferredAction,
		"valid deferred EXIF-date action did not resume after image commit");

	const std::uint64_t reloadGeneration = worker.Request(secondSource);
	Expect(worker.WaitUntilIdle(std::chrono::seconds(2)),
		"EXIF metadata reload did not finish before its deadline");
	ready = worker.TakeReady();
	Expect(ready.size() == 1 && ready.front().generation == reloadGeneration &&
		ready.front().metadata.cameraModel == "metadata-read-3" && reads.load() == 3,
		"reloading the same source did not refresh its EXIF metadata");

	std::mutex validationMutex;
	std::condition_variable validationChanged;
	bool finalValidationStarted = false;
	bool releaseFinalValidation = false;
	bool eventCallsCompleted = false;
	std::atomic<int> firstSourceValidations{0};
	jpegview_linux::ExifMetadataWorker validationWorker(
		[](const fs::path&, jpegview_linux::ExifInfo& info, std::string&) {
			info.cameraModel = "validated outside the worker lock";
			return true;
		}, [&](const jpegview_linux::SourceDescriptor& source) {
			if (source.Key() == firstSource.Key() && ++firstSourceValidations == 3) {
				std::unique_lock<std::mutex> lock(validationMutex);
				finalValidationStarted = true;
				validationChanged.notify_all();
				if (!validationChanged.wait_for(lock, std::chrono::seconds(2),
					[&] { return releaseFinalValidation; })) return false;
			}
			return true;
		});
	validationWorker.Request(firstSource);
	{
		std::unique_lock<std::mutex> lock(validationMutex);
		Expect(validationChanged.wait_for(lock, std::chrono::seconds(2),
			[&] { return finalValidationStarted; }),
			"EXIF worker did not enter its final source identity validation");
	}
	std::thread eventFacingCalls([&] {
		validationWorker.Cancel();
		validationWorker.Request(secondSource);
		(void)validationWorker.TakeReady();
		{
			std::lock_guard<std::mutex> lock(validationMutex);
			eventCallsCompleted = true;
		}
		validationChanged.notify_all();
	});
	bool eventCallsReturnedBeforeValidation = false;
	{
		std::unique_lock<std::mutex> lock(validationMutex);
		eventCallsReturnedBeforeValidation = validationChanged.wait_for(lock,
			std::chrono::milliseconds(750), [&] { return eventCallsCompleted; });
		releaseFinalValidation = true;
	}
	validationChanged.notify_all();
	eventFacingCalls.join();
	Expect(eventCallsReturnedBeforeValidation,
		"Request, Cancel, or TakeReady waited for final source identity I/O");
	Expect(validationWorker.WaitUntilIdle(std::chrono::seconds(2)),
		"replacement EXIF request did not finish after final validation was released");
	ready = validationWorker.TakeReady();
	Expect(ready.size() == 1 && ready.front().source == secondSource.Key() &&
		ready.front().metadata.cameraModel == "validated outside the worker lock",
		"slow final identity validation allowed canceled EXIF metadata to publish");

	std::mutex shutdownMutex;
	std::condition_variable shutdownChanged;
	bool shutdownReadStarted = false;
	bool releaseShutdownRead = false;
	jpegview_linux::ExifMetadataWorker shutdownWorker(
		[&](const fs::path&, jpegview_linux::ExifInfo& info, std::string&) {
			std::unique_lock<std::mutex> lock(shutdownMutex);
			shutdownReadStarted = true;
			shutdownChanged.notify_all();
			if (!shutdownChanged.wait_for(lock, std::chrono::seconds(2),
				[&] { return releaseShutdownRead; })) return false;
			info.cameraModel = "canceled-during-shutdown";
			return true;
		});
	shutdownWorker.Request(firstSource);
	{
		std::unique_lock<std::mutex> lock(shutdownMutex);
		Expect(shutdownChanged.wait_for(lock, std::chrono::seconds(2),
			[&] { return shutdownReadStarted; }),
			"EXIF shutdown fixture did not enter its reader before the deadline");
	}
	shutdownWorker.Cancel();
	{
		std::lock_guard<std::mutex> lock(shutdownMutex);
		releaseShutdownRead = true;
	}
	shutdownChanged.notify_all();
	shutdownWorker.Stop();
	Expect(shutdownWorker.WaitUntilIdle(std::chrono::seconds(2)) &&
		shutdownWorker.TakeReady().empty(),
		"EXIF worker shutdown waited on the event loop or published canceled metadata");
}

void TestExifArchiveForegroundYieldRetriesCurrentGeneration() {
	TemporaryDirectory temporary;
	const fs::path archive = temporary.path() / "metadata-foreground.zip";
	const fs::path payload = temporary.path() / "metadata-photo.jpg";
	const std::string archiveComment = "archive comment";
	std::vector<std::uint8_t> jpegBytes{
		0xff, 0xd8, 0xff, 0xfe, 0x00,
		static_cast<std::uint8_t>(archiveComment.size() + 2)};
	for (unsigned char byte : archiveComment) jpegBytes.push_back(byte);
	jpegBytes.insert(jpegBytes.end(), {0xff, 0xd9});
	WriteBytes(payload, jpegBytes);
	WriteZipArchive(archive, {{"photo.jpg", payload}});
	const fs::path member = archive / "photo.jpg";
	const jpegview_linux::SourceDescriptor source =
		jpegview_linux::DescribeImageSource(member);
	Expect(source.Valid() && source.Metadata().archiveMember,
		"EXIF foreground-yield fixture did not capture an archive-member descriptor");

	auto& coordinator = jpegview_linux::SourceWorkCoordinator::Global();
	coordinator.SetForegroundPending(false);
	const bool coordinatorInitiallyIdle = coordinator.WaitForSnapshot(
		[](const jpegview_linux::SourceWorkSnapshot& snapshot) {
			return snapshot.activeForeground == 0 && snapshot.activeSpeculative == 0 &&
				snapshot.waitingForeground == 0 && snapshot.waitingSpeculative == 0 &&
				snapshot.activeCpu == 0 && snapshot.waitingCpu == 0;
		}, std::chrono::seconds(2));
	Expect(coordinatorInitiallyIdle,
		"EXIF foreground-yield fixture started with unrelated source work active");

	std::mutex readerMutex;
	std::condition_variable readerChanged;
	bool foregroundRaisedByFirstRead = false;
	std::atomic<int> reads{0};
	jpegview_linux::ExifMetadataWorker worker(
		[&](const fs::path& filename, jpegview_linux::ExifInfo& info,
			std::string& comment) {
			const int read = ++reads;
			if (read == 1) {
				coordinator.SetForegroundPending(true);
				{
					std::lock_guard<std::mutex> lock(readerMutex);
					foregroundRaisedByFirstRead = true;
				}
				readerChanged.notify_all();
			}
			return jpegview_linux::ReadJpegMetadata(filename, info, comment);
		});
	struct ClearForegroundGateOnExit {
		jpegview_linux::SourceWorkCoordinator& coordinator;
		~ClearForegroundGateOnExit() { coordinator.SetForegroundPending(false); }
	} clearForegroundGate{coordinator};

	const std::uint64_t generation = worker.Request(source);
	{
		std::unique_lock<std::mutex> lock(readerMutex);
		Expect(readerChanged.wait_for(lock, std::chrono::seconds(2),
			[&] { return foregroundRaisedByFirstRead; }),
			"EXIF reader did not raise foreground demand before returning");
	}
	const bool admissionReleasedWhileForegroundPending = coordinator.WaitForSnapshot(
		[](const jpegview_linux::SourceWorkSnapshot& snapshot) {
			return snapshot.foregroundPending && snapshot.activeSpeculative == 0 &&
				snapshot.activeCpu == 0 &&
				snapshot.waitingSpeculative == 0 && snapshot.waitingCpu == 0;
		}, std::chrono::seconds(2));
	coordinator.SetForegroundPending(false);
	const bool completed = worker.WaitUntilIdle(std::chrono::seconds(3));
	const auto ready = worker.TakeReady();
	Expect(admissionReleasedWhileForegroundPending,
		"EXIF archive metadata retained paired admission while foreground work was pending");
	Expect(completed && ready.size() == 1 &&
		ready.front().generation == generation && ready.front().source == source.Key() &&
		ready.front().metadataAvailable &&
		ready.front().imageComment == archiveComment &&
		!ready.front().failure.Failed() && reads.load() == 2,
		"current archive EXIF request did not retry and publish after its foreground yield");
}

void TestExifArchiveForegroundYieldCanBeReplacedOrStopped() {
	TemporaryDirectory temporary;
	const fs::path archive = temporary.path() / "metadata-cancel.zip";
	const fs::path payload = temporary.path() / "metadata-cancel.jpg";
	const fs::path replacementPath = temporary.path() / "metadata-replacement.jpg";
	WriteText(payload, "archive metadata source");
	WriteText(replacementPath, "replacement metadata source");
	WriteZipArchive(archive, {{"photo.jpg", payload}});
	const fs::path member = archive / "photo.jpg";
	const auto archiveSource = jpegview_linux::DescribeImageSource(member);
	const auto replacementSource = jpegview_linux::DescribeImageSource(replacementPath);
	Expect(archiveSource.Valid() && archiveSource.Metadata().archiveMember &&
		replacementSource.Valid(),
		"EXIF cancellation fixture did not capture its archive and replacement sources");

	auto& coordinator = jpegview_linux::SourceWorkCoordinator::Global();
	coordinator.SetForegroundPending(false);
	const bool coordinatorInitiallyIdle = coordinator.WaitForSnapshot(
		[](const jpegview_linux::SourceWorkSnapshot& snapshot) {
			return snapshot.activeForeground == 0 && snapshot.activeSpeculative == 0 &&
				snapshot.waitingForeground == 0 && snapshot.waitingSpeculative == 0 &&
				snapshot.activeCpu == 0 && snapshot.waitingCpu == 0;
		}, std::chrono::seconds(2));
	Expect(coordinatorInitiallyIdle,
		"EXIF cancellation fixture started with unrelated source work active");

	struct ClearForegroundGateOnExit {
		jpegview_linux::SourceWorkCoordinator& coordinator;
		~ClearForegroundGateOnExit() { coordinator.SetForegroundPending(false); }
	} clearForegroundGate{coordinator};
	std::mutex readerMutex;
	std::condition_variable readerChanged;
	bool firstArchiveReaderStarted = false;
	bool releaseFirstArchiveReader = false;
	bool firstArchiveReadRaisedForeground = false;
	std::atomic<int> archiveReads{0};
	std::atomic<int> replacementReads{0};
	jpegview_linux::ExifMetadataWorker worker(
		[&](const fs::path& filename, jpegview_linux::ExifInfo& info, std::string&) {
			if (filename == member) {
				if (++archiveReads == 1) {
					{
						std::unique_lock<std::mutex> lock(readerMutex);
						firstArchiveReaderStarted = true;
						readerChanged.notify_all();
						if (!readerChanged.wait_for(lock, std::chrono::seconds(2),
							[&] { return releaseFirstArchiveReader; })) return false;
					}
					coordinator.SetForegroundPending(true);
					{
						std::lock_guard<std::mutex> lock(readerMutex);
						firstArchiveReadRaisedForeground = true;
					}
					readerChanged.notify_all();
				}
				info.cameraModel = "obsolete archive metadata";
			} else {
				++replacementReads;
				info.cameraModel = "replacement metadata";
			}
			info.hasExif = true;
			return true;
		});
	const std::uint64_t obsoleteGeneration = worker.Request(archiveSource);
	{
		std::unique_lock<std::mutex> lock(readerMutex);
		Expect(readerChanged.wait_for(lock, std::chrono::seconds(2),
			[&] { return firstArchiveReaderStarted; }),
			"EXIF reader did not start before foreground demand was raised");
		releaseFirstArchiveReader = true;
	}
	readerChanged.notify_all();
	{
		std::unique_lock<std::mutex> lock(readerMutex);
		Expect(readerChanged.wait_for(lock, std::chrono::seconds(2),
			[&] { return firstArchiveReadRaisedForeground; }),
			"EXIF worker did not reach the foreground-yield reader barrier");
	}
	const bool oldAdmissionReleased = coordinator.WaitForSnapshot(
		[](const jpegview_linux::SourceWorkSnapshot& snapshot) {
			return snapshot.foregroundPending && snapshot.activeSpeculative == 0 &&
				snapshot.activeCpu == 0 &&
				snapshot.waitingSpeculative == 0 && snapshot.waitingCpu == 0;
		}, std::chrono::seconds(2));
	const bool oldGenerationRemainedActiveWhileYielded =
		!worker.WaitUntilIdle(std::chrono::milliseconds(20));
	const std::uint64_t replacementGeneration = worker.Request(replacementSource);
	const bool replacementStayedPendingWhileForeground =
		!worker.WaitUntilIdle(std::chrono::milliseconds(20)) && replacementReads.load() == 0;
	coordinator.SetForegroundPending(false);
	const bool replacementCompleted = worker.WaitUntilIdle(std::chrono::seconds(3));
	const auto replacementReady = worker.TakeReady();
	Expect(oldAdmissionReleased && oldGenerationRemainedActiveWhileYielded &&
		replacementStayedPendingWhileForeground && replacementCompleted &&
		replacementReady.size() == 1 && replacementReady.front().generation ==
			replacementGeneration && replacementReady.front().source == replacementSource.Key() &&
		replacementReady.front().metadata.cameraModel == "replacement metadata" &&
		archiveReads.load() == 1 && replacementReads.load() == 1 &&
		obsoleteGeneration != replacementGeneration,
		"replacement did not cancel a yielded EXIF generation and publish only current metadata");

	std::mutex shutdownMutex;
	std::condition_variable shutdownChanged;
	bool shutdownReaderStarted = false;
	bool releaseShutdownReader = false;
	bool shutdownReaderRaisedForeground = false;
	jpegview_linux::ExifMetadataWorker shutdownWorker(
		[&](const fs::path&, jpegview_linux::ExifInfo& info, std::string&) {
			{
				std::unique_lock<std::mutex> lock(shutdownMutex);
				shutdownReaderStarted = true;
				shutdownChanged.notify_all();
				if (!shutdownChanged.wait_for(lock, std::chrono::seconds(2),
					[&] { return releaseShutdownReader; })) return false;
			}
			coordinator.SetForegroundPending(true);
			{
				std::lock_guard<std::mutex> lock(shutdownMutex);
				shutdownReaderRaisedForeground = true;
			}
			shutdownChanged.notify_all();
			info.hasExif = true;
			return true;
		});
	shutdownWorker.Request(archiveSource);
	{
		std::unique_lock<std::mutex> lock(shutdownMutex);
		Expect(shutdownChanged.wait_for(lock, std::chrono::seconds(2),
			[&] { return shutdownReaderStarted; }),
			"EXIF shutdown reader did not start before foreground demand was raised");
		releaseShutdownReader = true;
	}
	shutdownChanged.notify_all();
	{
		std::unique_lock<std::mutex> lock(shutdownMutex);
		Expect(shutdownChanged.wait_for(lock, std::chrono::seconds(2),
			[&] { return shutdownReaderRaisedForeground; }),
			"EXIF shutdown fixture did not raise foreground demand");
	}
	const bool shutdownAdmissionReleased = coordinator.WaitForSnapshot(
		[](const jpegview_linux::SourceWorkSnapshot& snapshot) {
			return snapshot.foregroundPending && snapshot.activeSpeculative == 0 &&
				snapshot.activeCpu == 0 &&
				snapshot.waitingSpeculative == 0 && snapshot.waitingCpu == 0;
		}, std::chrono::seconds(2));
	const bool shutdownWorkerRemainedActiveWhileYielded =
		!shutdownWorker.WaitUntilIdle(std::chrono::milliseconds(20));
	bool shutdownReturned = false;
	std::thread stopThread([&] {
		shutdownWorker.Stop();
		{
			std::lock_guard<std::mutex> lock(shutdownMutex);
			shutdownReturned = true;
		}
		shutdownChanged.notify_all();
	});
	bool shutdownCompletedWithoutGateRelease = false;
	{
		std::unique_lock<std::mutex> lock(shutdownMutex);
		shutdownCompletedWithoutGateRelease = shutdownChanged.wait_for(lock,
			std::chrono::seconds(2), [&] { return shutdownReturned; });
	}
	if (!shutdownCompletedWithoutGateRelease) coordinator.SetForegroundPending(false);
	stopThread.join();
	coordinator.SetForegroundPending(false);
	Expect(shutdownAdmissionReleased && shutdownWorkerRemainedActiveWhileYielded &&
		shutdownCompletedWithoutGateRelease && shutdownWorker.WaitUntilIdle(
			std::chrono::seconds(2)) && shutdownWorker.TakeReady().empty(),
		"EXIF worker shutdown did not wake and cancel a foreground-yielded generation");
}

void TestExifMetadataWorkerPublishesSourceUnavailable() {
	TemporaryDirectory temporary;
	const fs::path filename = temporary.path() / "vanishing-metadata.jpg";
	WriteText(filename, "source before removal");
	const auto source = jpegview_linux::DescribeImageSource(filename);
	fs::remove(filename);
	std::atomic<int> readerCalls{0};
	jpegview_linux::ExifMetadataWorker worker(
		[&](const fs::path&, jpegview_linux::ExifInfo& info, std::string&) {
			++readerCalls;
			info.hasExif = true;
			return true;
		});
	const std::uint64_t generation = worker.Request(source);
	const bool completed = worker.WaitUntilIdle(std::chrono::seconds(2));
	const auto ready = worker.TakeReady();
	Expect(completed && ready.size() == 1 && ready.front().generation == generation &&
		ready.front().source == source.Key() &&
		ready.front().failure.kind == jpegview_linux::WorkerFailureKind::SourceUnavailable &&
		!ready.front().metadataAvailable && readerCalls.load() == 0,
		"EXIF worker did not publish a terminal source-unavailable result");
}

void TestExifMetadataWorkerPublishesCurrentExceptions() {
	TemporaryDirectory temporary;
	const fs::path throwingPath = temporary.path() / "throwing-reader.jpg";
	const fs::path admissionPath = temporary.path() / "throwing-admission.jpg";
	WriteText(throwingPath, "reader exception source");
	WriteText(admissionPath, "admission exception source");
	const auto throwingSource = jpegview_linux::DescribeImageSource(throwingPath);
	const auto admissionSource = jpegview_linux::DescribeImageSource(admissionPath);
	std::atomic<int> readerCalls{0};
	jpegview_linux::ExifMetadataWorker readerWorker(
		[&](const fs::path& filename, jpegview_linux::ExifInfo& info,
			std::string& comment) {
			++readerCalls;
			if (filename == throwingPath) {
				info.hasExif = true;
				info.cameraModel = "partial metadata before exception";
				comment = "partial comment before exception";
				throw std::runtime_error("injected EXIF reader failure");
			}
			info.hasExif = true;
			info.cameraModel = "later request succeeded";
			return true;
		});
	const std::uint64_t throwingGeneration = readerWorker.Request(throwingSource);
	const bool readerFailureBecameIdle = readerWorker.WaitUntilIdle(std::chrono::seconds(2));
	auto readerFailure = readerWorker.TakeReady();
	const bool readerFailurePublished = readerFailure.size() == 1 &&
		readerFailure.front().generation == throwingGeneration &&
		readerFailure.front().source == throwingSource.Key() &&
		readerFailure.front().failure.kind == jpegview_linux::WorkerFailureKind::Exception &&
		!readerFailure.front().metadataAvailable &&
		!readerFailure.front().metadata.hasExif &&
		readerFailure.front().metadata.cameraModel.empty() &&
		readerFailure.front().imageComment.empty();
	const std::uint64_t readerRetryGeneration = readerWorker.Request(admissionSource);
	const bool readerRetryBecameIdle = readerWorker.WaitUntilIdle(std::chrono::seconds(2));
	auto readerRetry = readerWorker.TakeReady();
	const bool readerRetryPublished = readerRetry.size() == 1 &&
		readerRetry.front().generation == readerRetryGeneration &&
		readerRetry.front().source == admissionSource.Key() &&
		readerRetry.front().metadataAvailable &&
		readerRetry.front().metadata.cameraModel == "later request succeeded" &&
		!readerRetry.front().failure.Failed() && readerCalls.load() == 2;
	std::atomic<int> sourceValidationCalls{0};
	jpegview_linux::ExifMetadataWorker validatorWorker(
		[](const fs::path&, jpegview_linux::ExifInfo& info, std::string&) {
			info.hasExif = true;
			info.cameraModel = "metadata cleared after validator exception";
			return true;
		}, [&](const jpegview_linux::SourceDescriptor& source) {
			if (source.Key() == throwingSource.Key() && ++sourceValidationCalls == 3) {
				throw std::runtime_error("injected EXIF source validator failure");
			}
			return true;
		});
	const std::uint64_t validatorGeneration = validatorWorker.Request(throwingSource);
	const bool validatorFailureBecameIdle = validatorWorker.WaitUntilIdle(
		std::chrono::seconds(2));
	auto validatorFailure = validatorWorker.TakeReady();
	const bool validatorFailurePublished = validatorFailure.size() == 1 &&
		validatorFailure.front().generation == validatorGeneration &&
		validatorFailure.front().source == throwingSource.Key() &&
		validatorFailure.front().failure.kind == jpegview_linux::WorkerFailureKind::Exception &&
		!validatorFailure.front().metadataAvailable &&
		!validatorFailure.front().metadata.hasExif &&
		validatorFailure.front().metadata.cameraModel.empty() &&
		validatorFailure.front().imageComment.empty();
	const std::uint64_t validatorRetryGeneration = validatorWorker.Request(admissionSource);
	const bool validatorRetryBecameIdle = validatorWorker.WaitUntilIdle(
		std::chrono::seconds(2));
	auto validatorRetry = validatorWorker.TakeReady();
	const bool validatorRetryPublished = validatorRetry.size() == 1 &&
		validatorRetry.front().generation == validatorRetryGeneration &&
		validatorRetry.front().metadataAvailable &&
		validatorRetry.front().metadata.cameraModel ==
			"metadata cleared after validator exception";

	auto& coordinator = jpegview_linux::SourceWorkCoordinator::Global();
	coordinator.SetForegroundPending(false);
	const bool coordinatorInitiallyIdle = coordinator.WaitForSnapshot(
		[](const jpegview_linux::SourceWorkSnapshot& snapshot) {
			return snapshot.activeForeground == 0 && snapshot.activeSpeculative == 0 &&
				snapshot.waitingForeground == 0 && snapshot.waitingSpeculative == 0 &&
				snapshot.activeCpu == 0 && snapshot.waitingCpu == 0;
		}, std::chrono::seconds(2));
	SourceWorkFailureInjection injection{
		jpegview_linux::detail::SourceWorkTestHookPoint::InitialSourceQueueRegistration};
	coordinator.SetTestHookForTesting(ThrowAtSourceWorkHook, &injection);
	std::atomic<int> admissionReaderCalls{0};
	jpegview_linux::ExifMetadataWorker admissionWorker(
		[&](const fs::path&, jpegview_linux::ExifInfo& info, std::string&) {
			++admissionReaderCalls;
			info.hasExif = true;
			info.cameraModel = "admission retry succeeded";
			return true;
		});
	const std::uint64_t admissionGeneration = admissionWorker.Request(admissionSource);
	const bool admissionFailureBecameIdle = admissionWorker.WaitUntilIdle(
		std::chrono::seconds(2));
	auto admissionFailure = admissionWorker.TakeReady();
	const bool admissionFailurePublished = admissionFailure.size() == 1 &&
		admissionFailure.front().generation == admissionGeneration &&
		admissionFailure.front().source == admissionSource.Key() &&
		admissionFailure.front().failure.kind == jpegview_linux::WorkerFailureKind::Exception &&
		!admissionFailure.front().metadataAvailable &&
		!admissionFailure.front().metadata.hasExif &&
		admissionFailure.front().metadata.cameraModel.empty() &&
		admissionFailure.front().imageComment.empty() && admissionReaderCalls.load() == 0;
	coordinator.SetTestHookForTesting(nullptr, nullptr);
	const std::uint64_t admissionRetryGeneration = admissionWorker.Request(admissionSource);
	const bool admissionRetryBecameIdle = admissionWorker.WaitUntilIdle(
		std::chrono::seconds(2));
	auto admissionRetry = admissionWorker.TakeReady();
	const bool admissionRetryPublished = admissionRetry.size() == 1 &&
		admissionRetry.front().generation == admissionRetryGeneration &&
		admissionRetry.front().source == admissionSource.Key() &&
		admissionRetry.front().metadataAvailable &&
		admissionRetry.front().metadata.cameraModel == "admission retry succeeded" &&
		!admissionRetry.front().failure.Failed() && admissionReaderCalls.load() == 1;
	const auto finalSnapshot = coordinator.Snapshot();
	const bool admissionReleased = finalSnapshot.activeForeground == 0 &&
		finalSnapshot.activeSpeculative == 0 && finalSnapshot.activeCpu == 0 &&
		finalSnapshot.waitingForeground == 0 && finalSnapshot.waitingSpeculative == 0 &&
		finalSnapshot.waitingCpu == 0;
	std::ostringstream failure;
	failure << "current EXIF reader/admission exceptions did not publish clean terminal results or accept later work"
		<< " (readerIdle=" << readerFailureBecameIdle
		<< ", readerPublished=" << readerFailurePublished
		<< ", readerRetryIdle=" << readerRetryBecameIdle
		<< ", readerRetryPublished=" << readerRetryPublished
		<< ", validatorIdle=" << validatorFailureBecameIdle
		<< ", validatorPublished=" << validatorFailurePublished
		<< ", validatorRetryIdle=" << validatorRetryBecameIdle
		<< ", validatorRetryPublished=" << validatorRetryPublished
		<< ", coordinatorIdle=" << coordinatorInitiallyIdle
		<< ", admissionHook=" << injection.fired.load()
		<< ", admissionIdle=" << admissionFailureBecameIdle
		<< ", admissionPublished=" << admissionFailurePublished
		<< ", admissionRetryIdle=" << admissionRetryBecameIdle
		<< ", admissionRetryPublished=" << admissionRetryPublished
		<< ", admissionReleased=" << admissionReleased << ')';
	Expect(readerFailureBecameIdle && readerFailurePublished && readerRetryBecameIdle &&
		readerRetryPublished && validatorFailureBecameIdle && validatorFailurePublished &&
		validatorRetryBecameIdle && validatorRetryPublished && coordinatorInitiallyIdle &&
		injection.fired.load() &&
		admissionFailureBecameIdle && admissionFailurePublished &&
		admissionRetryBecameIdle && admissionRetryPublished && admissionReleased,
		failure.str());
}
const TestCase kTests[] = {
	{"open-with-mime-mappings-supported-formats", &TestOpenWithMimeMappingsForSupportedFormats},
	{"image-content-format-detection", &TestImageContentFormatDetection},
	{"svg-and-svgz-decoding", &TestSvgAndSvgzDecoding},
	{"image-writer-decoder-round-trips", &TestImageWriterDecoderRoundTrips},
	{"stb-rejects-oversized-headers-before-pixel-decode", &TestStbRejectsOversizedHeadersBeforePixelDecode},
	{"stb-decode-stops-when-source-is-cancelled", &TestStbDecodeStopsWhenItsSourceIsCancelled},
	{"content-dispatch-preserves-container-policy", &TestContentDispatchPreservesContainerPolicy},
#if JPEGVIEW_HAVE_WEBP
	{"photo-sized-lossy-vp8-webp-decode", &TestPhotoSizedLossyVp8WebPDecode},
#else
	{"jpeg-named-webp-reports-unavailable-codec", &TestJpegNamedWebPReportsUnavailableCodec},
#endif
	{"jpeg-writer-error-recovery", &TestJpegWriterErrorRecovery},
	{"image-writers-buffered-write-failure", &TestImageWritersRejectBufferedWriteFailure},
#if JPEGVIEW_HAVE_TIFF
	{"tiff-writer-finalization-failure", &TestTiffWriterRejectsFinalizationFailure},
#endif
	{"pnm-variants", &TestPnmVariants},
	{"animated-image-decoders", &TestAnimatedImageDecoders},
	{"apng-source-over-transparency", &TestApngSourceOverTransparency},
	{"animation-frame-budget-bounds-shared-append-paths", &TestAnimationFrameBudgetBoundsSharedAppendPaths},
	{"apng-frame-count-is-rejected-before-frame-metadata", &TestApngFrameCountIsRejectedBeforeFrameMetadata},
#if JPEGVIEW_HAVE_GIF
	{"gif-oversized-canvas-is-rejected-before-frame-decode", &TestGifOversizedCanvasIsRejectedBeforeFrameDecode},
	{"gif-frame-count-limit-bounds-retained-metadata", &TestGifFrameCountLimitBoundsRetainedMetadata},
#endif
	{"direct-codec-source-read-attribution", &TestDirectCodecSourceReadAttribution},
#if JPEGVIEW_HAVE_JXR
	{"jxr-frame-conversion-preserves-distinct-rows", &TestJxrFrameConversionPreservesDistinctRows},
#endif
	{"decoder-failures", &TestDecoderFailures},
	{"psd-truncated-high-channel-count-does-not-allocate-planes", &TestPsdTruncatedHighChannelCountDoesNotAllocatePlanes},
	{"psd-cmyk-channels-convert-to-correct-display-colors", &TestPsdCmykChannelsConvertToCorrectDisplayColors},
	{"cmyk-and-ycck-jpeg-decode-to-rgb", &TestCmykAndYcckJpegDecodeToRgb},
	{"psd-decode-stops-on-row-cancellation", &TestPsdDecodeStopsOnRowCancellation},
	{"jpeg-display-decode-scaling", &TestJpegDisplayDecodeScaling},
	{"lossless-jpeg-crop-exif-orientations", &TestLosslessJpegCropUsesDisplayedSelectionForAllExifOrientations},
	{"jpeg-decode-survives-in-place-source-truncation", &TestJpegDecodeSurvivesInPlaceSourceTruncation},
#if JPEGVIEW_HAVE_TIFF
	{"tiff-exif-orientation", &TestTiffExifOrientation},
	{"tiff-alpha-decodes-to-straight-bgra", &TestTiffAlphaDecodesToStraightBgra},
#endif
	{"perf-context-and-pending-input-diagnostics", &TestPerfContextAndPendingInputDiagnostics},
	{"decoded-prefetch-work-class-attribution", &TestDecodedPrefetchWorkClassAttribution},
	{"display-prefetch-planner-worker-snapshots-and-cancellation", &TestDisplayPrefetchPlannerWorkerSnapshotsAndCancellation},
	{"display-prefetch-planner-nearest-continuation", &TestDisplayPrefetchPlannerNearestContinuation},
	{"display-prefetch-planning-uses-configured-capacity", &TestDisplayPrefetchPlanningUsesConfiguredCapacity},
	{"pending-display-upload-navigation-retention", &TestPendingDisplayUploadNavigationRetention},
	{"svg-neighbor-prefetch-uses-target-rendering", &TestSvgNeighborPrefetchUsesTargetRendering},
	{"display-resolution-request-canonicalization", &TestDisplayResolutionRequestCanonicalization},
	{"static-raster-file-backed-display-request", &TestStaticRasterFileBackedDisplayRequest},
	{"failed-display-request-resolution-recovery", &TestFailedDisplayRequestResolutionRecovery},
	{"display-prefetch-uses-fitted-resolution", &TestDisplayPrefetchUsesFittedResolution},
	{"current-display-pan-and-zoom-request-reuse", &TestCurrentDisplayPanAndZoomRequestReuse},
	{"rotated-spread-partner-resolution-and-admission", &TestRotatedSpreadPartnerResolutionAndAdmission},
	{"display-preparation-controller-generation-channel", &TestDisplayPreparationControllerOwnsGenerationTaggedCompletions},
	{"viewport-invalidation-retains-current-active-spread-batch", &TestViewportInvalidationRetainsCurrentActiveSpreadBatch},
	{"display-prefetch-request-merge-completion-orders", &TestDisplayPrefetchRequestMergeCompletionOrders},
	{"exif-metadata-worker-reload-and-stale-result-rejection", &TestExifMetadataWorkerReloadAndStaleResultRejection},
	{"exif-archive-foreground-yield-retries-current-generation", &TestExifArchiveForegroundYieldRetriesCurrentGeneration},
	{"exif-archive-foreground-yield-can-be-replaced-or-stopped", &TestExifArchiveForegroundYieldCanBeReplacedOrStopped},
	{"exif-metadata-worker-publishes-source-unavailable", &TestExifMetadataWorkerPublishesSourceUnavailable},
	{"exif-metadata-worker-publishes-current-exceptions", &TestExifMetadataWorkerPublishesCurrentExceptions},
};

} // namespace

const TestSuite& GetCodecDisplaySuite() {
	static const TestSuite suite{"codec_display", kTests, sizeof(kTests) / sizeof(kTests[0])};
	return suite;
}

int RunJpegTruncationSpecialMode(const std::string& filename) {
#ifdef JPEGVIEW_CACHE_BUDGET_TEST_HOOKS
	const struct rlimit noCoreDump = {0, 0};
	(void)::setrlimit(RLIMIT_CORE, &noCoreDump);
	jpegview_linux::decoder_detail::SetJpegInputOpenedTestHookForTesting(
		TruncateJpegAfterInputOpen, nullptr);
#endif
	DecodedImage decoded;
	std::string error;
	const bool success = jpegview_linux::DecodeImage(filename, decoded, error);
#ifdef JPEGVIEW_CACHE_BUDGET_TEST_HOOKS
	jpegview_linux::decoder_detail::SetJpegInputOpenedTestHookForTesting(nullptr, nullptr);
#endif
	return !success && !error.empty() ? 0 : 1;
}
