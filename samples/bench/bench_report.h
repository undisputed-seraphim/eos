#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "eos/gpu/stats.h"
#include "eos/gpu/timestamp_queries.h"
#include "eos/render/renderer.h"

namespace eos::bench {

struct TimingSummary {
	double medianMs = 0.0;
	double p95Ms = 0.0;
	double maxMs = 0.0;
	uint32_t samples = 0;
};

struct BenchReport {
	std::string scene;
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t warmupFrames = 0;
	uint32_t measuredFrames = 0;
	bool timestampSupported = false;
	bool timestampsObserved = false;
	std::optional<std::map<std::string, TimingSummary>> gpuMsPerPass;
	std::map<std::string, TimingSummary> cpuMs;
	std::optional<TimingSummary> renderMs;
	// Throughput: median gap between consecutive steady-state work-done completions.
	std::optional<TimingSummary> frameTimeMs;
	// Latency from submit to the same frame's work-done completion.
	std::optional<TimingSummary> latencyMs;
	std::optional<double> gpuClockCanary;
	std::optional<double> gpuBusyFraction;
	uint64_t timestampResolutionNs = 0;
	uint32_t droppedFrames = 0;
	eos::gpu::FrameStats stats;
	std::string adapterVendor;
	std::string adapterDevice;
	std::string adapterDescription;
	std::string adapterArchitecture;
	uint32_t adapterVendorId = 0;
	uint32_t adapterDeviceId = 0;
	std::string backend;
	std::string pacing;
	std::string gpuClockPolicy = "default";
	uint32_t framesInFlight = 0;
	double paceMs = 0.0;
	std::string compiler;
	std::string buildType;
	std::string cxxFlags;
	std::string linkerFlags;
	std::string machine;
	std::string driver;
	std::string browser;
};

class BenchAccumulator {
public:
	BenchAccumulator(
		std::string scene,
		uint32_t width,
		uint32_t height,
		uint32_t warmupFrames,
		uint32_t measuredFrames,
		bool timestampSupported);

	void recordFrame(uint32_t frameIndex, const eos::render::RendererTimings& timings);
	void recordGpu(const eos::gpu::FrameTiming& timing);
	void recordFrameCompletion(uint32_t frameIndex, double completionMs, double latencyMs);
	void setStats(const eos::gpu::FrameStats& stats);
	void setAdapter(
		const std::string& vendor,
		const std::string& device,
		const std::string& description,
		const std::string& architecture,
		uint32_t vendorId,
		uint32_t deviceId,
		uint32_t backend);
	void setPacing(std::string pacing, uint32_t framesInFlight, double paceMs);
	void setMetadata(std::string machine, std::string driver, std::string browser);
	void setGpuClockPolicy(std::string policy);
	[[nodiscard]] std::optional<double> clockCanary() const;
	[[nodiscard]] std::string toJson() const;
	[[nodiscard]] const BenchReport& report() const noexcept { return report_; }

private:
	BenchReport report_;
	uint32_t measuredRecorded_ = 0;
	std::array<std::vector<double>, 7> cpuSamples_;
	std::map<std::string, std::vector<double>> gpuSamples_;
	std::vector<double> renderSamples_;
	std::vector<double> throughputSamples_;
	std::vector<double> latencySamples_;
	bool havePreviousCompletion_ = false;
	double previousCompletionMs_ = 0.0;
	uint32_t observedGpuFrames_ = 0;
};

[[nodiscard]] std::string benchReportJson(const BenchReport& report);

} // namespace eos::bench
