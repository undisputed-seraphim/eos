#include "eos/render/frame_graph.h"

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <utility>

namespace eos::render {
namespace {

[[nodiscard]] bool sameDescriptor(const TextureDesc& a, const TextureDesc& b) noexcept {
	return a.format == b.format && a.width == b.width && a.height == b.height &&
		   a.depthOrArrayLayers == b.depthOrArrayLayers && a.mipLevelCount == b.mipLevelCount &&
		   a.sampleCount == b.sampleCount && a.dimension == b.dimension && a.usage == b.usage;
}

[[nodiscard]] bool contains(const std::vector<FrameTextureHandle>& handles, FrameTextureHandle handle) noexcept {
	return std::find(handles.begin(), handles.end(), handle) != handles.end();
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

} // namespace

wgpu::TextureView PassContext::view(FrameTextureHandle handle) const { return graph.textureView(handle); }

wgpu::Texture PassContext::texture(FrameTextureHandle handle) const { return graph.texture(handle); }

wgpu::PassTimestampWrites PassContext::timestampWrites(bool writeBegin, bool writeEnd) const noexcept {
	wgpu::PassTimestampWrites writes{};
	if (timestampQuerySet_ && (writeBegin || writeEnd)) {
		writes.querySet = timestampQuerySet_;
		writes.beginningOfPassWriteIndex = writeBegin ? timestampBegin_ : timestampSpare0_;
		writes.endOfPassWriteIndex = writeEnd ? timestampEnd_ : timestampSpare1_;
	}
	return writes;
}

PassBuilder& PassBuilder::read(FrameTextureHandle handle) {
	graph_.passes_[index_].reads.push_back(handle);
	graph_.compiled_ = false;
	return *this;
}

PassBuilder& PassBuilder::write(FrameTextureHandle handle) {
	graph_.passes_[index_].writes.push_back(handle);
	graph_.compiled_ = false;
	return *this;
}

PassBuilder& PassBuilder::sideEffect() {
	graph_.passes_[index_].sideEffect = true;
	graph_.compiled_ = false;
	return *this;
}

PassBuilder& PassBuilder::execute(std::function<void(PassContext&)> callback) {
	graph_.passes_[index_].execute = std::move(callback);
	return *this;
}

FrameGraph::FrameGraph(wgpu::Device device)
	: device_(std::move(device)) {}

void FrameGraph::beginFrame() {
	passes_.clear();
	live_.clear();
	for (TextureEntry& entry : textures_) {
		entry.preserved = false;
		entry.imported = false;
	}
	compiled_ = false;
	++frameIndex_;
}

FrameTextureHandle FrameGraph::createTexture(uint64_t key, const TextureDesc& descriptor) {
	for (size_t index = 0; index < textures_.size(); ++index) {
		TextureEntry& entry = textures_[index];
		if (entry.key != key)
			continue;
		if (!sameDescriptor(entry.descriptor, descriptor)) {
			entry.texture = {};
			entry.view = {};
			entry.descriptor = descriptor;
			entry.label = std::string(descriptor.label);
		}
		entry.imported = false;
		compiled_ = false;
		return {static_cast<uint32_t>(index)};
	}

	TextureEntry entry;
	entry.key = key;
	entry.descriptor = descriptor;
	entry.label = std::string(descriptor.label);
	entry.descriptor.label = {};
	textures_.push_back(std::move(entry));
	compiled_ = false;
	return {static_cast<uint32_t>(textures_.size() - 1)};
}

FrameTextureHandle
FrameGraph::importTexture(uint64_t key, wgpu::Texture texture, wgpu::TextureView view, std::string_view label) {
	for (size_t index = 0; index < textures_.size(); ++index) {
		TextureEntry& entry = textures_[index];
		if (entry.key != key)
			continue;
		entry.texture = std::move(texture);
		entry.view = std::move(view);
		entry.imported = true;
		entry.label = std::string(label);
		compiled_ = false;
		return {static_cast<uint32_t>(index)};
	}

	TextureEntry entry;
	entry.key = key;
	entry.texture = std::move(texture);
	entry.view = std::move(view);
	entry.imported = true;
	entry.label = std::string(label);
	textures_.push_back(std::move(entry));
	compiled_ = false;
	return {static_cast<uint32_t>(textures_.size() - 1)};
}

void FrameGraph::preserve(FrameTextureHandle handle) {
	if (handle.index >= textures_.size())
		return;
	textures_[handle.index].preserved = true;
	compiled_ = false;
}

PassBuilder FrameGraph::addPass(std::string_view name) {
	Pass pass;
	pass.name = std::string(name);
	passes_.push_back(std::move(pass));
	compiled_ = false;
	return PassBuilder{*this, passes_.size() - 1};
}

void FrameGraph::compile() {
	live_.assign(passes_.size(), false);

	for (size_t index = 0; index < passes_.size(); ++index) {
		const Pass& pass = passes_[index];
		if (pass.sideEffect)
			live_[index] = true;
		for (FrameTextureHandle handle : pass.writes) {
			if (handle.index >= textures_.size())
				continue;
			const TextureEntry& entry = textures_[handle.index];
			if (entry.imported || entry.preserved)
				live_[index] = true;
		}
	}

	bool changed = true;
	while (changed) {
		changed = false;
		for (size_t index = 0; index < passes_.size(); ++index) {
			if (!live_[index])
				continue;
			for (FrameTextureHandle handle : passes_[index].reads) {
				for (size_t producer = index; producer-- > 0;) {
					if (!contains(passes_[producer].writes, handle))
						continue;
					if (!live_[producer]) {
						live_[producer] = true;
						changed = true;
					}
					break;
				}
			}
		}
	}

	for (size_t index = 0; index < passes_.size(); ++index) {
		if (!live_[index])
			continue;
		for (FrameTextureHandle handle : passes_[index].reads)
			if (handle.index < textures_.size())
				ensureTexture(textures_[handle.index]);
		for (FrameTextureHandle handle : passes_[index].writes)
			if (handle.index < textures_.size())
				ensureTexture(textures_[handle.index]);
	}
	for (TextureEntry& entry : textures_) {
		if (entry.preserved)
			ensureTexture(entry);
	}

	compiled_ = true;
}

void FrameGraph::execute(wgpu::CommandEncoder& encoder) {
	if (!compiled_)
		compile();

	PassContext context{*this, encoder};
	for (size_t index = 0; index < passes_.size(); ++index) {
		if (!live_[index] || !passes_[index].execute)
			continue;
		context.timestampQuerySet_ = {};
		context.timestampBegin_ = wgpu::kQuerySetIndexUndefined;
		context.timestampEnd_ = wgpu::kQuerySetIndexUndefined;
		context.timestampSpare0_ = wgpu::kQuerySetIndexUndefined;
		context.timestampSpare1_ = wgpu::kQuerySetIndexUndefined;
		if (timestamps_ != nullptr) {
			const uint32_t begin = timestamps_->beginPass(passes_[index].name);
			if (begin != UINT32_MAX) {
				context.timestampQuerySet_ = timestamps_->querySet();
				context.timestampBegin_ = begin;
				context.timestampEnd_ = begin + 1;
				context.timestampSpare0_ = timestamps_->spareQueryIndex(0);
				context.timestampSpare1_ = timestamps_->spareQueryIndex(1);
			}
		}
		passes_[index].execute(context);
	}
	if (timestamps_ != nullptr)
		timestamps_->recordResolve(encoder);
}

wgpu::TextureView FrameGraph::textureView(FrameTextureHandle handle) const {
	if (handle.index >= textures_.size())
		return {};
	return textures_[handle.index].view;
}

wgpu::Texture FrameGraph::texture(FrameTextureHandle handle) const {
	if (handle.index >= textures_.size())
		return {};
	return textures_[handle.index].texture;
}

void FrameGraph::prepareTexture(FrameTextureHandle handle) {
	if (handle.index >= textures_.size())
		return;
	ensureTexture(textures_[handle.index]);
}

bool FrameGraph::live(size_t passIndex) const { return passIndex < live_.size() && live_[passIndex]; }

size_t FrameGraph::livePassCount() const { return static_cast<size_t>(std::count(live_.begin(), live_.end(), true)); }

std::string FrameGraph::dumpJson() const {
	std::ostringstream out;
	out << "{\n  \"frame\": " << frameIndex_ << ",\n  \"resources\": [\n";
	for (size_t index = 0; index < textures_.size(); ++index) {
		const TextureEntry& entry = textures_[index];
		out << "    {\"index\": " << index << ", \"label\": ";
		writeJsonString(out, entry.label);
		out << ", \"key\": " << entry.key << ", \"format\": " << static_cast<int>(entry.descriptor.format)
			<< ", \"width\": " << entry.descriptor.width << ", \"height\": " << entry.descriptor.height
			<< ", \"samples\": " << entry.descriptor.sampleCount
			<< ", \"imported\": " << (entry.imported ? "true" : "false")
			<< ", \"preserved\": " << (entry.preserved ? "true" : "false") << "}";
		if (index + 1 < textures_.size())
			out << ',';
		out << '\n';
	}
	out << "  ],\n  \"passes\": [\n";
	for (size_t index = 0; index < passes_.size(); ++index) {
		const Pass& pass = passes_[index];
		out << "    {\"index\": " << index << ", \"name\": ";
		writeJsonString(out, pass.name);
		out << ", \"live\": " << (live(index) ? "true" : "false")
			<< ", \"sideEffect\": " << (pass.sideEffect ? "true" : "false") << ", \"reads\": [";
		for (size_t i = 0; i < pass.reads.size(); ++i) {
			out << pass.reads[i].index;
			if (i + 1 < pass.reads.size())
				out << ", ";
		}
		out << "], \"writes\": [";
		for (size_t i = 0; i < pass.writes.size(); ++i) {
			out << pass.writes[i].index;
			if (i + 1 < pass.writes.size())
				out << ", ";
		}
		out << "]}";
		if (index + 1 < passes_.size())
			out << ',';
		out << '\n';
	}
	out << "  ]\n}\n";
	return out.str();
}

void FrameGraph::ensureTexture(TextureEntry& entry) {
	if (entry.texture || entry.imported || !device_)
		return;

	wgpu::TextureDescriptor descriptor{};
	descriptor.label = entry.label.c_str();
	descriptor.size = {entry.descriptor.width, entry.descriptor.height, entry.descriptor.depthOrArrayLayers};
	descriptor.format = entry.descriptor.format;
	descriptor.usage = entry.descriptor.usage;
	descriptor.dimension = entry.descriptor.dimension;
	descriptor.mipLevelCount = entry.descriptor.mipLevelCount;
	descriptor.sampleCount = entry.descriptor.sampleCount;
	if (stats_ != nullptr)
		++stats_->wgpuCalls;
	entry.texture = device_.CreateTexture(&descriptor);
	if (stats_ != nullptr)
		++stats_->wgpuCalls;
	entry.view = entry.texture.CreateView();
}

} // namespace eos::render
