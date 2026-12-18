#include "bench_report.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <numeric>
#include <sstream>

#ifndef EOS_BENCH_BUILD_INFO_HEADER
#define EOS_BENCH_BUILD_INFO_HEADER "bench_build_info.h"
#endif
#include EOS_BENCH_BUILD_INFO_HEADER

namespace eos::bench {
namespace {

[[nodiscard]] const char* backendTypeName(uint32_t backend) noexcept {
	switch (static_cast<wgpu::BackendType>(backend)) {
	case wgpu::BackendType::Null:
		return "null";
	case wgpu::BackendType::WebGPU:
		return "webgpu";
	case wgpu::BackendType::D3D11:
		return "d3d11";
	case wgpu::BackendType::D3D12:
		return "d3d12";
	case wgpu::BackendType::Metal:
		return "metal";
	case wgpu::BackendType::Vulkan:
		return "vulkan";
	case wgpu::BackendType::OpenGL:
		return "opengl";
	case wgpu::BackendType::OpenGLES:
		return "opengles";
	case wgpu::BackendType::Undefined:
		break;
	}
	return "undefined";
}

std::optional<double> referenceOutputMs(uint32_t width, uint32_t height) {
	if (width == 1920 && height == 1080)
		return 0.0205;
	return std::nullopt;
}

double percentile(std::vector<double> values, double fraction) {
	if (values.empty())
		return 0.0;
	std::sort(values.begin(), values.end());
	const double position = fraction * static_cast<double>(values.size() - 1);
	const size_t lower = static_cast<size_t>(std::floor(position));
	const size_t upper = static_cast<size_t>(std::ceil(position));
	if (lower == upper)
		return values[lower];
	const double weight = position - static_cast<double>(lower);
	return values[lower] * (1.0 - weight) + values[upper] * weight;
}

TimingSummary summarize(const std::vector<double>& values) {
	TimingSummary summary;
	summary.samples = static_cast<uint32_t>(values.size());
	if (values.empty())
		return summary;
	summary.medianMs = percentile(values, 0.5);
	summary.p95Ms = percentile(values, 0.95);
	summary.maxMs = *std::max_element(values.begin(), values.end());
	return summary;
}

void writeJsonString(std::ostream& out, std::string_view text) {
	out << '"';
	for (const unsigned char character : text) {
		switch (character) {
		case '"':
			out << "\\\"";
			break;
		case '\\':
			out << "\\\\";
			break;
		case '\b':
			out << "\\b";
			break;
		case '\f':
			out << "\\f";
			break;
		case '\n':
			out << "\\n";
			break;
		case '\r':
			out << "\\r";
			break;
		case '\t':
			out << "\\t";
			break;
		default:
			if (character < 0x20) {
				out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(character)
					<< std::dec;
			} else {
				out << static_cast<char>(character);
			}
			break;
		}
	}
	out << '"';
}

void writeTiming(std::ostream& out, const TimingSummary& timing, int precision = 4) {
	out << std::fixed << std::setprecision(precision) << "{\"median\": " << timing.medianMs
		<< ", \"p95\": " << timing.p95Ms << ", \"max\": " << timing.maxMs << ", \"samples\": " << timing.samples << "}";
}

} // namespace

BenchAccumulator::BenchAccumulator(
	std::string scene,
	uint32_t width,
	uint32_t height,
	uint32_t warmupFrames,
	uint32_t measuredFrames,
	bool timestampSupported) {
	report_.scene = std::move(scene);
	report_.width = width;
	report_.height = height;
	report_.warmupFrames = warmupFrames;
	report_.measuredFrames = measuredFrames;
	report_.timestampSupported = timestampSupported;
	report_.compiler = EOS_BENCH_COMPILER;
	report_.buildType = EOS_BENCH_BUILD_TYPE;
	report_.cxxFlags = EOS_BENCH_CXX_FLAGS;
	report_.linkerFlags = EOS_BENCH_LINKER_FLAGS;
}

void BenchAccumulator::recordFrame(uint32_t frameIndex, const eos::render::RendererTimings& timings) {
	if (frameIndex < report_.warmupFrames || measuredRecorded_ >= report_.measuredFrames)
		return;
	++measuredRecorded_;
	const std::array<double, 7> values{
		timings.prepareMs,
		timings.cullMs,
		timings.sortMs,
		timings.batchMs,
		timings.uploadMs,
		timings.encodeMs,
		timings.submitMs};
	for (size_t index = 0; index < values.size(); ++index)
		cpuSamples_[index].push_back(values[index]);
	renderSamples_.push_back(timings.renderMs);
}

void BenchAccumulator::recordGpu(const eos::gpu::FrameTiming& timing) {
	if (timing.frame <= report_.warmupFrames || timing.frame > report_.warmupFrames + report_.measuredFrames)
		return;
	report_.timestampsObserved = true;
	++observedGpuFrames_;
	if (timing.timestampResolutionNs != 0) {
		report_.timestampResolutionNs = report_.timestampResolutionNs == 0
											? timing.timestampResolutionNs
											: std::gcd(report_.timestampResolutionNs, timing.timestampResolutionNs);
	}
	for (const eos::gpu::PassTiming& pass : timing.passes)
		gpuSamples_[pass.name].push_back(pass.milliseconds);
}

void BenchAccumulator::recordFrameCompletion(uint32_t frameIndex, double completionMs, double latencyMs) {
	if (!std::isfinite(completionMs) || completionMs < 0.0)
		return;
	if (havePreviousCompletion_ && completionMs >= previousCompletionMs_) {
		if (frameIndex >= report_.warmupFrames && frameIndex < report_.warmupFrames + report_.measuredFrames)
			throughputSamples_.push_back(completionMs - previousCompletionMs_);
	}
	previousCompletionMs_ = completionMs;
	havePreviousCompletion_ = true;
	if (std::isfinite(latencyMs) && latencyMs >= 0.0 && frameIndex >= report_.warmupFrames &&
		frameIndex < report_.warmupFrames + report_.measuredFrames) {
		latencySamples_.push_back(latencyMs);
	}
}

void BenchAccumulator::setStats(const eos::gpu::FrameStats& stats) { report_.stats = stats; }

void BenchAccumulator::setAdapter(
	const std::string& vendor,
	const std::string& device,
	const std::string& description,
	const std::string& architecture,
	uint32_t vendorId,
	uint32_t deviceId,
	uint32_t backend) {
	report_.adapterVendor = vendor;
	report_.adapterDevice = device;
	report_.adapterDescription = description;
	report_.adapterArchitecture = architecture;
	report_.adapterVendorId = vendorId;
	report_.adapterDeviceId = deviceId;
	report_.backend = backendTypeName(backend);
}

void BenchAccumulator::setPacing(std::string pacing, uint32_t framesInFlight, double paceMs) {
	report_.pacing = std::move(pacing);
	report_.framesInFlight = framesInFlight;
	report_.paceMs = paceMs;
}

void BenchAccumulator::setMetadata(std::string machine, std::string driver, std::string browser) {
	report_.machine = std::move(machine);
	report_.driver = std::move(driver);
	report_.browser = std::move(browser);
}

void BenchAccumulator::setGpuClockPolicy(std::string policy) { report_.gpuClockPolicy = std::move(policy); }

std::optional<double> BenchAccumulator::clockCanary() const {
	const auto output = gpuSamples_.find("output");
	if (output == gpuSamples_.end() || output->second.empty())
		return std::nullopt;
	const auto reference = referenceOutputMs(report_.width, report_.height);
	if (!reference || *reference <= 0.0)
		return std::nullopt;
	return percentile(output->second, 0.5) / *reference;
}

std::string BenchAccumulator::toJson() const {
	BenchReport finalReport = report_;
	static constexpr std::array<const char*, 7> kPhaseNames{
		"prepare", "cull", "sort", "batch", "upload", "encode", "submit"};
	for (size_t index = 0; index < cpuSamples_.size(); ++index)
		finalReport.cpuMs[kPhaseNames[index]] = summarize(cpuSamples_[index]);

	if (report_.timestampsObserved) {
		std::map<std::string, TimingSummary> gpu;
		for (const auto& [name, values] : gpuSamples_)
			gpu.emplace(name, summarize(values));
		finalReport.gpuMsPerPass = std::move(gpu);
		finalReport.gpuClockCanary = clockCanary();
	}
	if (!renderSamples_.empty())
		finalReport.renderMs = summarize(renderSamples_);
	if (!throughputSamples_.empty())
		finalReport.frameTimeMs = summarize(throughputSamples_);
	if (!latencySamples_.empty())
		finalReport.latencyMs = summarize(latencySamples_);
	if (finalReport.gpuMsPerPass && finalReport.frameTimeMs && finalReport.frameTimeMs->medianMs > 0.0) {
		const auto frame = finalReport.gpuMsPerPass->find("frame");
		if (frame != finalReport.gpuMsPerPass->end())
			finalReport.gpuBusyFraction = frame->second.medianMs / finalReport.frameTimeMs->medianMs;
	}
	if (report_.timestampSupported && observedGpuFrames_ < report_.measuredFrames)
		finalReport.droppedFrames = report_.measuredFrames - observedGpuFrames_;
	return benchReportJson(finalReport);
}

std::string benchReportJson(const BenchReport& report) {
	std::ostringstream out;
	out << "{\n";
	out << "  \"scene\": ";
	writeJsonString(out, report.scene);
	out << ",\n  \"width\": " << report.width << ",\n  \"height\": " << report.height
		<< ",\n  \"warmupFrames\": " << report.warmupFrames << ",\n  \"measuredFrames\": " << report.measuredFrames
		<< ",\n  \"timestampQuery\": " << (report.timestampSupported ? "true" : "false")
		<< ",\n  \"timestampResolutionNs\": " << report.timestampResolutionNs << ",\n  \"gpuMsPerPass\": ";
	if (!report.gpuMsPerPass.has_value()) {
		out << "null";
	} else {
		out << "{";
		bool first = true;
		for (const auto& [name, timing] : *report.gpuMsPerPass) {
			if (!first)
				out << ", ";
			first = false;
			writeJsonString(out, name);
			out << ": ";
			writeTiming(out, timing);
		}
		out << "}";
	}
	out << ",\n  \"cpuMs\": {";
	bool firstPhase = true;
	for (const auto& [name, timing] : report.cpuMs) {
		if (!firstPhase)
			out << ", ";
		firstPhase = false;
		writeJsonString(out, name);
		out << ": ";
		writeTiming(out, timing);
	}
	out << "}";
	out << ",\n  \"renderMs\": ";
	if (report.renderMs.has_value())
		writeTiming(out, *report.renderMs);
	else
		out << "null";
	out << ",\n  \"frameTimeMs\": ";
	if (report.frameTimeMs.has_value())
		writeTiming(out, *report.frameTimeMs, 3);
	else
		out << "null";
	out << ",\n  \"latencyMs\": ";
	if (report.latencyMs.has_value())
		writeTiming(out, *report.latencyMs, 3);
	else
		out << "null";
	out << ",\n  \"gpuClockCanary\": ";
	if (report.gpuClockCanary.has_value())
		out << std::fixed << std::setprecision(3) << *report.gpuClockCanary;
	else
		out << "null";
	out << ",\n  \"gpuBusyFraction\": ";
	if (report.gpuBusyFraction.has_value())
		out << std::fixed << std::setprecision(3) << *report.gpuBusyFraction;
	else
		out << "null";
	const eos::gpu::FrameStats& stats = report.stats;
	out << ",\n  \"stats\": {"
		<< "\"passes\": " << stats.passes << ", \"draws\": " << stats.draws << ", \"instances\": " << stats.instances
		<< ", \"prepassDraws\": " << stats.prepassDraws << ", \"prepassInstances\": " << stats.prepassInstances
		<< ", \"depthPrepassDraws\": " << stats.depthPrepassDraws
		<< ", \"depthPrepassInstances\": " << stats.depthPrepassInstances
		<< ", \"forwardDraws\": " << stats.forwardDraws << ", \"forwardInstances\": " << stats.forwardInstances
		<< ", \"shadowDraws\": " << stats.shadowDraws << ", \"shadowInstances\": " << stats.shadowInstances
		<< ", \"bindGroups\": " << stats.bindGroups << ", \"bindGroupsCreated\": " << stats.bindGroupsCreated
		<< ", \"pipelineBinds\": " << stats.pipelineBinds << ", \"wgpuCalls\": " << stats.wgpuCalls
		<< ", \"skippedPipelineBinds\": " << stats.skippedPipelineBinds
		<< ", \"skippedBindGroups\": " << stats.skippedBindGroups
		<< ", \"skippedStencilReferences\": " << stats.skippedStencilReferences
		<< ", \"skippedVertexStreams\": " << stats.skippedVertexStreams
		<< ", \"skippedIndexBindings\": " << stats.skippedIndexBindings << ", \"bufferWrites\": " << stats.bufferWrites
		<< ", \"bytesUploaded\": " << stats.bytesUploaded << ", \"preparedItems\": " << stats.preparedItems
		<< ", \"preparedRequirements\": " << stats.preparedRequirements
		<< ", \"unresolvedItems\": " << stats.unresolvedItems << ", \"culledItems\": " << stats.culledItems
		<< ", \"culledCasters\": " << stats.culledCasters << ", \"culledCastersPerCascade\": [";
	for (size_t index = 0; index < stats.culledCastersPerCascade.size(); ++index) {
		if (index != 0)
			out << ", ";
		out << stats.culledCastersPerCascade[index];
	}
	out << "]}";
	out << ",\n  \"droppedFrames\": " << report.droppedFrames;
	out << ",\n  \"adapter\": {\"vendor\": ";
	writeJsonString(out, report.adapterVendor);
	out << ", \"device\": ";
	writeJsonString(out, report.adapterDevice);
	out << ", \"description\": ";
	writeJsonString(out, report.adapterDescription);
	out << ", \"architecture\": ";
	writeJsonString(out, report.adapterArchitecture);
	out << ", \"vendorID\": " << report.adapterVendorId << ", \"deviceID\": " << report.adapterDeviceId
		<< ", \"backend\": ";
	writeJsonString(out, report.backend);
	out << "}";
	out << ",\n  \"gpuClockPolicy\": ";
	writeJsonString(out, report.gpuClockPolicy);
	out << ",\n  \"pacing\": ";
	writeJsonString(out, report.pacing);
	out << ",\n  \"framesInFlight\": " << report.framesInFlight;
	out << ",\n  \"paceMs\": " << report.paceMs;
	out << ",\n  \"compiler\": ";
	writeJsonString(out, report.compiler);
	out << ",\n  \"buildType\": ";
	writeJsonString(out, report.buildType);
	out << ",\n  \"cxxFlags\": ";
	writeJsonString(out, report.cxxFlags);
	out << ",\n  \"linkerFlags\": ";
	writeJsonString(out, report.linkerFlags);
	out << ",\n  \"machine\": ";
	writeJsonString(out, report.machine);
	out << ",\n  \"driver\": ";
	writeJsonString(out, report.driver);
	out << ",\n  \"browser\": ";
	writeJsonString(out, report.browser);
	out << "\n}\n";
	return out.str();
}

} // namespace eos::bench
