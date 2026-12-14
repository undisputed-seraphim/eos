#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "stb_image.h"
#include "stb_image_write.h"

namespace {

struct Options {
	std::string actual;
	std::string golden;
	std::string diff;
	double maxRmse = 0.002;
	int maxDelta = 2;
	bool expectDifferent = false;
	bool hasMaskClear = false;
	int maskClear[3] = {0, 0, 0};
	int maskTolerance = 2;
	bool hasCrop = false;
	int crop[4] = {0, 0, 0, 0};
};

bool parseDouble(std::string_view text, double& out) {
	std::string copy(text);
	char* end = nullptr;
	const double value = std::strtod(copy.c_str(), &end);
	if (end == copy.c_str() || *end != '\0')
		return false;
	out = value;
	return true;
}

bool parseArgs(int argc, char** argv, Options& options) {
	if (argc < 3)
		return false;
	options.actual = argv[1];
	options.golden = argv[2];
	for (int i = 3; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg == "--rmse" && i + 1 < argc) {
			if (!parseDouble(argv[++i], options.maxRmse))
				return false;
		} else if (arg == "--max-delta" && i + 1 < argc) {
			options.maxDelta = std::atoi(argv[++i]);
		} else if (arg == "--diff" && i + 1 < argc) {
			options.diff = argv[++i];
		} else if (arg == "--mask-clear" && i + 1 < argc) {
			const std::string_view value = argv[++i];
			int parsed[3] = {};
			int count = 0;
			size_t start = 0;
			while (count < 3 && start <= value.size()) {
				const size_t comma = value.find(',', start);
				const std::string_view part =
					comma == std::string_view::npos ? value.substr(start) : value.substr(start, comma - start);
				parsed[count++] = std::atoi(std::string(part).c_str());
				if (comma == std::string_view::npos)
					break;
				start = comma + 1;
			}
			if (count != 3)
				return false;
			options.hasMaskClear = true;
			for (int channel = 0; channel < 3; ++channel)
				options.maskClear[channel] = parsed[channel];
		} else if (arg == "--mask-tolerance" && i + 1 < argc) {
			options.maskTolerance = std::atoi(argv[++i]);
		} else if (arg == "--crop" && i + 1 < argc) {
			const std::string_view value = argv[++i];
			int parsed[4] = {};
			int count = 0;
			size_t start = 0;
			while (count < 4 && start <= value.size()) {
				const size_t comma = value.find(',', start);
				const std::string_view part =
					comma == std::string_view::npos ? value.substr(start) : value.substr(start, comma - start);
				parsed[count++] = std::atoi(std::string(part).c_str());
				if (comma == std::string_view::npos)
					break;
				start = comma + 1;
			}
			if (count != 4)
				return false;
			options.hasCrop = true;
			for (int index = 0; index < 4; ++index)
				options.crop[index] = parsed[index];
		} else if (arg == "--expect-different") {
			options.expectDifferent = true;
		} else {
			std::fprintf(stderr, "unknown argument: %s\n", argv[i]);
			return false;
		}
	}
	return true;
}

} // namespace

int main(int argc, char** argv) {
	Options options;
	if (!parseArgs(argc, argv, options)) {
		std::fprintf(
			stderr,
			"usage: eos-imgdiff ACTUAL.png GOLDEN.png [--rmse R] "
			"[--max-delta D] [--expect-different] [--diff OUT.png] "
			"[--mask-clear R,G,B] [--mask-tolerance N] [--crop X,Y,W,H]\n");
		return 2;
	}

	int actualWidth = 0;
	int actualHeight = 0;
	int actualChannels = 0;
	unsigned char* actual = stbi_load(options.actual.c_str(), &actualWidth, &actualHeight, &actualChannels, 4);
	if (!actual) {
		std::fprintf(stderr, "could not load %s: %s\n", options.actual.c_str(), stbi_failure_reason());
		return 2;
	}

	int goldenWidth = 0;
	int goldenHeight = 0;
	int goldenChannels = 0;
	unsigned char* golden = stbi_load(options.golden.c_str(), &goldenWidth, &goldenHeight, &goldenChannels, 4);
	if (!golden) {
		std::fprintf(stderr, "could not load %s: %s\n", options.golden.c_str(), stbi_failure_reason());
		stbi_image_free(actual);
		return 2;
	}

	if (actualWidth != goldenWidth || actualHeight != goldenHeight) {
		std::fprintf(stderr, "size mismatch: %dx%d vs %dx%d\n", actualWidth, actualHeight, goldenWidth, goldenHeight);
		stbi_image_free(actual);
		stbi_image_free(golden);
		return 1;
	}

	const size_t pixelCount = static_cast<size_t>(actualWidth) * actualHeight;
	std::vector<unsigned char> diffImage;
	if (!options.diff.empty()) {
		diffImage.resize(pixelCount * 4);
	}

	const auto pixelInCrop = [&](int x, int y) {
		if (!options.hasCrop)
			return true;
		return x >= options.crop[0] && y >= options.crop[1] && x < options.crop[0] + options.crop[2] &&
			   y < options.crop[1] + options.crop[3];
	};
	const auto differsFromClear = [&](const unsigned char* pixel) {
		if (!options.hasMaskClear)
			return true;
		for (int channel = 0; channel < 3; ++channel) {
			if (std::abs(static_cast<int>(pixel[channel]) - options.maskClear[channel]) > options.maskTolerance)
				return true;
		}
		return false;
	};

	double sumSquares = 0.0;
	int maxDelta = 0;
	size_t maskedPixels = 0;
	for (size_t pixel = 0; pixel < pixelCount; ++pixel) {
		const size_t i = pixel * 4;
		const int x = static_cast<int>(pixel % static_cast<size_t>(actualWidth));
		const int y = static_cast<int>(pixel / static_cast<size_t>(actualWidth));
		const unsigned char* actualPixel = actual + i;
		const unsigned char* goldenPixel = golden + i;
		const bool inMask = pixelInCrop(x, y) &&
							(!options.hasMaskClear || differsFromClear(actualPixel) || differsFromClear(goldenPixel));
		if (inMask) {
			++maskedPixels;
			for (int channel = 0; channel < 4; ++channel) {
				const int delta =
					std::abs(static_cast<int>(actualPixel[channel]) - static_cast<int>(goldenPixel[channel]));
				sumSquares += static_cast<double>(delta) * delta;
				maxDelta = delta > maxDelta ? delta : maxDelta;
			}
		}
		if (!diffImage.empty()) {
			for (int channel = 0; channel < 4; ++channel) {
				const int delta =
					std::abs(static_cast<int>(actualPixel[channel]) - static_cast<int>(goldenPixel[channel]));
				const int amplified = delta * 8 > 255 ? 255 : delta * 8;
				diffImage[i + channel] = static_cast<unsigned char>(amplified);
				if (channel == 3)
					diffImage[i + channel] = 255;
			}
		}
	}

	if (maskedPixels == 0) {
		std::fprintf(stderr, "FAIL: mask selected no pixels\n");
		stbi_image_free(actual);
		stbi_image_free(golden);
		return 1;
	}
	const double rmse = std::sqrt(sumSquares / (maskedPixels * 4)) / 255.0;

	if (!diffImage.empty()) {
		if (stbi_write_png(options.diff.c_str(), actualWidth, actualHeight, 4, diffImage.data(), actualWidth * 4) ==
			0) {
			std::fprintf(stderr, "could not write %s\n", options.diff.c_str());
		}
	}

	std::printf(
		"rmse=%.6f max_delta=%d size=%dx%d masked=%zu\n", rmse, maxDelta, actualWidth, actualHeight, maskedPixels);

	if (options.expectDifferent) {
		const bool different = maxDelta >= 4 || rmse > 0.002;
		if (!different) {
			std::fprintf(stderr, "FAIL: images are unexpectedly identical\n");
		}
		stbi_image_free(actual);
		stbi_image_free(golden);
		return different ? 0 : 1;
	}

	const bool pass = rmse <= options.maxRmse && maxDelta <= options.maxDelta;
	if (!pass) {
		std::fprintf(
			stderr, "FAIL: rmse %.6f > %.6f or max_delta %d > %d\n", rmse, options.maxRmse, maxDelta, options.maxDelta);
	}

	stbi_image_free(actual);
	stbi_image_free(golden);
	return pass ? 0 : 1;
}
