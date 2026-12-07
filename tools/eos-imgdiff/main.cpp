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
			"[--max-delta D] [--expect-different] [--diff OUT.png]\n");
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

	double sumSquares = 0.0;
	int maxDelta = 0;
	for (size_t i = 0; i < pixelCount * 4; ++i) {
		const int delta = std::abs(static_cast<int>(actual[i]) - static_cast<int>(golden[i]));
		sumSquares += static_cast<double>(delta) * delta;
		maxDelta = delta > maxDelta ? delta : maxDelta;
		if (!diffImage.empty()) {
			const int amplified = delta * 8 > 255 ? 255 : delta * 8;
			diffImage[i] = static_cast<unsigned char>(amplified);
			if ((i % 4) == 3) {
				diffImage[i] = 255;
			}
		}
	}

	const double rmse = std::sqrt(sumSquares / (pixelCount * 4)) / 255.0;

	if (!diffImage.empty()) {
		if (stbi_write_png(options.diff.c_str(), actualWidth, actualHeight, 4, diffImage.data(), actualWidth * 4) ==
			0) {
			std::fprintf(stderr, "could not write %s\n", options.diff.c_str());
		}
	}

	std::printf("rmse=%.6f max_delta=%d size=%dx%d\n", rmse, maxDelta, actualWidth, actualHeight);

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
