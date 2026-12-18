#include "eos/render/frame_graph.h"

#include <algorithm>
#include <iomanip>
#include <limits>
#include <sstream>
#include <utility>

namespace eos::render {
namespace {

[[nodiscard]] bool sameDescriptor(const TextureDesc& a, const TextureDesc& b) noexcept {
	return a.format == b.format && a.width == b.width && a.height == b.height &&
		   a.depthOrArrayLayers == b.depthOrArrayLayers && a.mipLevelCount == b.mipLevelCount &&
		   a.sampleCount == b.sampleCount && a.dimension == b.dimension && a.usage == b.usage;
}

[[nodiscard]] bool sameDescriptor(const BufferDesc& a, const BufferDesc& b) noexcept {
	return a.size == b.size && a.usage == b.usage;
}

template <class Handle>
[[nodiscard]] bool contains(const std::vector<Handle>& handles, Handle handle) noexcept {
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

wgpu::Buffer PassContext::buffer(FrameBufferHandle handle) const { return graph.buffer(handle); }

wgpu::PassTimestampWrites PassContext::timestampWrites(bool writeBegin, bool writeEnd) noexcept {
	wgpu::PassTimestampWrites writes{};
	if (timestampQuerySet_ && (writeBegin || writeEnd)) {
		writes.querySet = timestampQuerySet_;
		writes.beginningOfPassWriteIndex = writeBegin ? timestampBegin_ : wgpu::kQuerySetIndexUndefined;
		writes.endOfPassWriteIndex = writeEnd ? timestampEnd_ : wgpu::kQuerySetIndexUndefined;
		timestampConsumed_ = true;
	}
	return writes;
}

PassBuilder& PassBuilder::read(FrameTextureHandle handle) {
	graph_.passes_[index_].textureReads.push_back(handle);
	graph_.compiled_ = false;
	return *this;
}

PassBuilder& PassBuilder::write(FrameTextureHandle handle) {
	graph_.passes_[index_].textureWrites.push_back(handle);
	graph_.compiled_ = false;
	return *this;
}

PassBuilder& PassBuilder::read(FrameBufferHandle handle) {
	graph_.passes_[index_].bufferReads.push_back(handle);
	graph_.compiled_ = false;
	return *this;
}

PassBuilder& PassBuilder::write(FrameBufferHandle handle) {
	graph_.passes_[index_].bufferWrites.push_back(handle);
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

void FrameGraph::beginFrame(bool nextPoolEpoch) {
	passes_.clear();
	live_.clear();
	textures_.clear();
	buffers_.clear();
	compiled_ = false;
	++frameIndex_;
	if (nextPoolEpoch)
		++poolEpoch_;
}

FrameTextureHandle FrameGraph::createTexture(const TextureDesc& descriptor) {
	TextureEntry entry;
	entry.descriptor = descriptor;
	entry.label = std::string(descriptor.label);
	entry.descriptor.label = {};
	textures_.push_back(std::move(entry));
	compiled_ = false;
	return {static_cast<uint32_t>(textures_.size() - 1)};
}

FrameTextureHandle FrameGraph::importTexture(wgpu::Texture texture, wgpu::TextureView view, std::string_view label) {
	TextureEntry entry;
	entry.texture = std::move(texture);
	entry.view = std::move(view);
	entry.imported = true;
	entry.materialized = true;
	entry.label = std::string(label);
	textures_.push_back(std::move(entry));
	compiled_ = false;
	return {static_cast<uint32_t>(textures_.size() - 1)};
}

FrameBufferHandle FrameGraph::createBuffer(const BufferDesc& descriptor) {
	BufferEntry entry;
	entry.descriptor = descriptor;
	entry.label = std::string(descriptor.label);
	entry.descriptor.label = {};
	buffers_.push_back(std::move(entry));
	compiled_ = false;
	return {static_cast<uint32_t>(buffers_.size() - 1)};
}

FrameBufferHandle FrameGraph::importBuffer(wgpu::Buffer buffer, std::string_view label) {
	BufferEntry entry;
	entry.descriptor.size = buffer ? buffer.GetSize() : 0;
	entry.buffer = std::move(buffer);
	entry.imported = true;
	entry.materialized = true;
	entry.label = std::string(label);
	buffers_.push_back(std::move(entry));
	compiled_ = false;
	return {static_cast<uint32_t>(buffers_.size() - 1)};
}

void FrameGraph::preserve(FrameTextureHandle handle) {
	if (handle.index < textures_.size()) {
		textures_[handle.index].preserved = true;
		compiled_ = false;
	}
}

void FrameGraph::preserve(FrameBufferHandle handle) {
	if (handle.index < buffers_.size()) {
		buffers_[handle.index].preserved = true;
		compiled_ = false;
	}
}

PassBuilder FrameGraph::addPass(std::string_view name) {
	Pass pass;
	pass.name = std::string(name);
	passes_.push_back(std::move(pass));
	compiled_ = false;
	return PassBuilder{*this, passes_.size() - 1};
}

PassBuilder FrameGraph::addComputePass(std::string_view name) {
	Pass pass;
	pass.name = std::string(name);
	pass.compute = true;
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
		for (FrameTextureHandle handle : pass.textureWrites) {
			if (handle.index >= textures_.size())
				continue;
			const TextureEntry& entry = textures_[handle.index];
			if (entry.imported || entry.preserved)
				live_[index] = true;
		}
		for (FrameBufferHandle handle : pass.bufferWrites) {
			if (handle.index >= buffers_.size())
				continue;
			const BufferEntry& entry = buffers_[handle.index];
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
			for (FrameTextureHandle handle : passes_[index].textureReads) {
				for (size_t producer = index; producer-- > 0;) {
					if (!contains(passes_[producer].textureWrites, handle))
						continue;
					if (!live_[producer]) {
						live_[producer] = true;
						changed = true;
					}
					break;
				}
			}
			for (FrameBufferHandle handle : passes_[index].bufferReads) {
				for (size_t producer = index; producer-- > 0;) {
					if (!contains(passes_[producer].bufferWrites, handle))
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

	validationMessages_.clear();
	cullReasons_.assign(passes_.size(), "live");
	for (size_t index = 0; index < passes_.size(); ++index) {
		if (!live_[index])
			cullReasons_[index] = "no live consumers";
	}

	// Validate declaration order and persistence edges for live passes.
	std::vector<bool> textureWritten(textures_.size(), false);
	std::vector<bool> bufferWritten(buffers_.size(), false);
	std::vector<bool> textureReadAny(textures_.size(), false);
	std::vector<bool> bufferReadAny(buffers_.size(), false);
	std::vector<bool> textureWrittenAny(textures_.size(), false);
	std::vector<bool> bufferWrittenAny(buffers_.size(), false);
	for (size_t index = 0; index < passes_.size(); ++index) {
		const Pass& pass = passes_[index];
		for (FrameTextureHandle handle : pass.textureReads) {
			if (handle.index >= textures_.size())
				continue;
			textureReadAny[handle.index] = true;
			if (live_[index] && !textures_[handle.index].imported && !textureWritten[handle.index]) {
				validationMessages_.push_back(
					"pass '" + pass.name + "' reads transient texture '" + textures_[handle.index].label +
					"' with no earlier writer");
			}
		}
		for (FrameBufferHandle handle : pass.bufferReads) {
			if (handle.index >= buffers_.size())
				continue;
			bufferReadAny[handle.index] = true;
			if (live_[index] && !buffers_[handle.index].imported && !bufferWritten[handle.index]) {
				validationMessages_.push_back(
					"pass '" + pass.name + "' reads transient buffer '" + buffers_[handle.index].label +
					"' with no earlier writer");
			}
		}
		if (!live_[index])
			continue;
		for (FrameTextureHandle handle : pass.textureWrites) {
			if (handle.index >= textures_.size())
				continue;
			textureWritten[handle.index] = true;
			textureWrittenAny[handle.index] = true;
		}
		for (FrameBufferHandle handle : pass.bufferWrites) {
			if (handle.index >= buffers_.size())
				continue;
			bufferWritten[handle.index] = true;
			bufferWrittenAny[handle.index] = true;
		}
	}
	for (size_t index = 0; index < textures_.size(); ++index) {
		const TextureEntry& entry = textures_[index];
		if (entry.imported) {
			bool hasEdge = false;
			for (const Pass& pass : passes_) {
				if (contains(pass.textureReads, FrameTextureHandle{static_cast<uint32_t>(index)}) ||
					contains(pass.textureWrites, FrameTextureHandle{static_cast<uint32_t>(index)})) {
					hasEdge = true;
					break;
				}
			}
			if (!hasEdge)
				validationMessages_.push_back("imported texture '" + entry.label + "' has no read/write edges");
			continue;
		}
		const bool read = textureReadAny[index];
		const bool isSampled = (static_cast<uint32_t>(entry.descriptor.usage) &
								static_cast<uint32_t>(wgpu::TextureUsage::TextureBinding)) != 0;
		if (textureWrittenAny[index] && !read && !entry.preserved && isSampled) {
			validationMessages_.push_back("transient texture '" + entry.label + "' is written but never read");
		}
	}
	for (size_t index = 0; index < buffers_.size(); ++index) {
		const BufferEntry& entry = buffers_[index];
		if (entry.imported) {
			bool hasEdge = false;
			for (const Pass& pass : passes_) {
				if (contains(pass.bufferReads, FrameBufferHandle{static_cast<uint32_t>(index)}) ||
					contains(pass.bufferWrites, FrameBufferHandle{static_cast<uint32_t>(index)})) {
					hasEdge = true;
					break;
				}
			}
			if (!hasEdge)
				validationMessages_.push_back("imported buffer '" + entry.label + "' has no read/write edges");
			continue;
		}
		if (bufferWrittenAny[index] && !bufferReadAny[index] && !entry.preserved) {
			validationMessages_.push_back("transient buffer '" + entry.label + "' is written but never read");
		}
	}

	compileTextures();
	compileBuffers();
	prunePools();
	compiled_ = true;
}

void FrameGraph::compileTextures() {
	std::vector<SlotInterval> intervals(textures_.size());
	std::vector<bool> used(textures_.size(), false);
	for (size_t index = 0; index < textures_.size(); ++index)
		intervals[index] = {std::numeric_limits<uint32_t>::max(), 0};

	for (size_t passIndex = 0; passIndex < passes_.size(); ++passIndex) {
		if (!live_[passIndex])
			continue;
		const auto touch = [&](FrameTextureHandle handle) {
			if (handle.index >= textures_.size())
				return;
			used[handle.index] = true;
			SlotInterval& interval = intervals[handle.index];
			interval.begin = std::min(interval.begin, static_cast<uint32_t>(passIndex));
			interval.end = std::max(interval.end, static_cast<uint32_t>(passIndex));
		};
		for (FrameTextureHandle handle : passes_[passIndex].textureReads)
			touch(handle);
		for (FrameTextureHandle handle : passes_[passIndex].textureWrites)
			touch(handle);
	}
	for (size_t index = 0; index < textures_.size(); ++index) {
		const TextureEntry& entry = textures_[index];
		if (entry.imported || entry.preserved)
			used[index] = true;
		if (!used[index])
			continue;
		if (intervals[index].begin == std::numeric_limits<uint32_t>::max())
			intervals[index] = {0, 0};
		textures_[index].firstUse = intervals[index].begin;
		textures_[index].lastUse = intervals[index].end;
	}

	std::vector<std::vector<SlotInterval>> occupied(texturePool_.size());
	for (size_t index = 0; index < textures_.size(); ++index) {
		TextureEntry& entry = textures_[index];
		if (!used[index] || entry.imported)
			continue;
		if (entry.poolSlot >= 0 && static_cast<size_t>(entry.poolSlot) < occupied.size()) {
			occupied[static_cast<size_t>(entry.poolSlot)].push_back(intervals[index]);
			entry.materialized = true;
			texturePool_[static_cast<size_t>(entry.poolSlot)].lastUsedFrame = poolEpoch_;
		}
	}

	// Unprepared transients are assigned in descriptor and lifetime order so
	// non-overlapping same-shaped resources can share one pooled texture.
	std::vector<size_t> pending;
	for (size_t index = 0; index < textures_.size(); ++index) {
		const TextureEntry& entry = textures_[index];
		if (!used[index] || entry.imported || entry.materialized)
			continue;
		pending.push_back(index);
	}
	std::sort(pending.begin(), pending.end(), [&](size_t a, size_t b) {
		const TextureEntry& left = textures_[a];
		const TextureEntry& right = textures_[b];
		if (!sameDescriptor(left.descriptor, right.descriptor)) {
			if (left.descriptor.format != right.descriptor.format)
				return static_cast<uint32_t>(left.descriptor.format) < static_cast<uint32_t>(right.descriptor.format);
			if (left.descriptor.width != right.descriptor.width)
				return left.descriptor.width < right.descriptor.width;
			if (left.descriptor.height != right.descriptor.height)
				return left.descriptor.height < right.descriptor.height;
			if (left.descriptor.depthOrArrayLayers != right.descriptor.depthOrArrayLayers)
				return left.descriptor.depthOrArrayLayers < right.descriptor.depthOrArrayLayers;
			if (left.descriptor.mipLevelCount != right.descriptor.mipLevelCount)
				return left.descriptor.mipLevelCount < right.descriptor.mipLevelCount;
			if (left.descriptor.sampleCount != right.descriptor.sampleCount)
				return left.descriptor.sampleCount < right.descriptor.sampleCount;
			if (left.descriptor.dimension != right.descriptor.dimension)
				return static_cast<uint32_t>(left.descriptor.dimension) <
					   static_cast<uint32_t>(right.descriptor.dimension);
			return static_cast<uint32_t>(left.descriptor.usage) < static_cast<uint32_t>(right.descriptor.usage);
		}
		if (intervals[a].begin != intervals[b].begin)
			return intervals[a].begin < intervals[b].begin;
		return a < b;
	});

	for (size_t index : pending) {
		TextureEntry& entry = textures_[index];
		const SlotInterval interval = intervals[index];
		int32_t chosen = -1;
		for (size_t slot = 0; slot < texturePool_.size(); ++slot) {
			if (!sameDescriptor(texturePool_[slot].descriptor, entry.descriptor))
				continue;
			bool overlaps = false;
			for (const SlotInterval& other : occupied[slot]) {
				if (!(interval.end < other.begin || other.end < interval.begin)) {
					overlaps = true;
					break;
				}
			}
			if (!overlaps) {
				chosen = static_cast<int32_t>(slot);
				break;
			}
		}
		if (chosen < 0) {
			PooledTexture pooled;
			pooled.descriptor = entry.descriptor;
			texturePool_.push_back(std::move(pooled));
			occupied.emplace_back();
			chosen = static_cast<int32_t>(texturePool_.size() - 1);
		}
		entry.poolSlot = chosen;
		entry.materialized = true;
		occupied[static_cast<size_t>(chosen)].push_back(interval);
		texturePool_[static_cast<size_t>(chosen)].lastUsedFrame = poolEpoch_;
		ensureTexture(entry);
	}

	for (TextureEntry& entry : textures_) {
		if (entry.imported || !used[&entry - textures_.data()])
			continue;
		if (entry.poolSlot >= 0) {
			const PooledTexture& pooled = texturePool_[static_cast<size_t>(entry.poolSlot)];
			entry.texture = pooled.texture;
			entry.view = pooled.view;
		}
	}
}

void FrameGraph::compileBuffers() {
	std::vector<SlotInterval> intervals(buffers_.size());
	std::vector<bool> used(buffers_.size(), false);
	for (size_t index = 0; index < buffers_.size(); ++index)
		intervals[index] = {std::numeric_limits<uint32_t>::max(), 0};

	for (size_t passIndex = 0; passIndex < passes_.size(); ++passIndex) {
		if (!live_[passIndex])
			continue;
		const auto touch = [&](FrameBufferHandle handle) {
			if (handle.index >= buffers_.size())
				return;
			used[handle.index] = true;
			SlotInterval& interval = intervals[handle.index];
			interval.begin = std::min(interval.begin, static_cast<uint32_t>(passIndex));
			interval.end = std::max(interval.end, static_cast<uint32_t>(passIndex));
		};
		for (FrameBufferHandle handle : passes_[passIndex].bufferReads)
			touch(handle);
		for (FrameBufferHandle handle : passes_[passIndex].bufferWrites)
			touch(handle);
	}
	for (size_t index = 0; index < buffers_.size(); ++index) {
		const BufferEntry& entry = buffers_[index];
		if (entry.imported || entry.preserved)
			used[index] = true;
		if (!used[index])
			continue;
		if (intervals[index].begin == std::numeric_limits<uint32_t>::max())
			intervals[index] = {0, 0};
		buffers_[index].firstUse = intervals[index].begin;
		buffers_[index].lastUse = intervals[index].end;
	}

	std::vector<std::vector<SlotInterval>> occupied(bufferPool_.size());
	for (size_t index = 0; index < buffers_.size(); ++index) {
		BufferEntry& entry = buffers_[index];
		if (!used[index] || entry.imported)
			continue;
		if (entry.poolSlot >= 0 && static_cast<size_t>(entry.poolSlot) < occupied.size()) {
			occupied[static_cast<size_t>(entry.poolSlot)].push_back(intervals[index]);
			entry.materialized = true;
			bufferPool_[static_cast<size_t>(entry.poolSlot)].lastUsedFrame = poolEpoch_;
		}
	}

	std::vector<size_t> pending;
	for (size_t index = 0; index < buffers_.size(); ++index) {
		const BufferEntry& entry = buffers_[index];
		if (!used[index] || entry.imported || entry.materialized)
			continue;
		pending.push_back(index);
	}
	std::sort(pending.begin(), pending.end(), [&](size_t a, size_t b) {
		const BufferEntry& left = buffers_[a];
		const BufferEntry& right = buffers_[b];
		if (left.descriptor.size != right.descriptor.size)
			return left.descriptor.size < right.descriptor.size;
		if (left.descriptor.usage != right.descriptor.usage)
			return static_cast<uint32_t>(left.descriptor.usage) < static_cast<uint32_t>(right.descriptor.usage);
		if (intervals[a].begin != intervals[b].begin)
			return intervals[a].begin < intervals[b].begin;
		return a < b;
	});

	for (size_t index : pending) {
		BufferEntry& entry = buffers_[index];
		const SlotInterval interval = intervals[index];
		int32_t chosen = -1;
		for (size_t slot = 0; slot < bufferPool_.size(); ++slot) {
			if (!sameDescriptor(bufferPool_[slot].descriptor, entry.descriptor))
				continue;
			bool overlaps = false;
			for (const SlotInterval& other : occupied[slot]) {
				if (!(interval.end < other.begin || other.end < interval.begin)) {
					overlaps = true;
					break;
				}
			}
			if (!overlaps) {
				chosen = static_cast<int32_t>(slot);
				break;
			}
		}
		if (chosen < 0) {
			PooledBuffer pooled;
			pooled.descriptor = entry.descriptor;
			bufferPool_.push_back(std::move(pooled));
			occupied.emplace_back();
			chosen = static_cast<int32_t>(bufferPool_.size() - 1);
		}
		entry.poolSlot = chosen;
		entry.materialized = true;
		occupied[static_cast<size_t>(chosen)].push_back(interval);
		bufferPool_[static_cast<size_t>(chosen)].lastUsedFrame = poolEpoch_;
		ensureBuffer(entry);
	}

	for (BufferEntry& entry : buffers_) {
		if (entry.imported || !used[&entry - buffers_.data()])
			continue;
		if (entry.poolSlot >= 0)
			entry.buffer = bufferPool_[static_cast<size_t>(entry.poolSlot)].buffer;
	}
}

void FrameGraph::prunePools() {
	const auto stale = [&](uint64_t lastUsed, uint64_t frame) {
		return frame > lastUsed && frame - lastUsed >= kTransientIdleFrames;
	};
	std::vector<int32_t> textureRemap(texturePool_.size(), -1);
	std::vector<PooledTexture> keptTextures;
	keptTextures.reserve(texturePool_.size());
	for (size_t index = 0; index < texturePool_.size(); ++index) {
		if (stale(texturePool_[index].lastUsedFrame, poolEpoch_))
			continue;
		textureRemap[index] = static_cast<int32_t>(keptTextures.size());
		keptTextures.push_back(std::move(texturePool_[index]));
	}
	texturePool_ = std::move(keptTextures);
	for (TextureEntry& entry : textures_) {
		if (entry.poolSlot >= 0 && static_cast<size_t>(entry.poolSlot) < textureRemap.size())
			entry.poolSlot = textureRemap[static_cast<size_t>(entry.poolSlot)];
	}

	std::vector<int32_t> bufferRemap(bufferPool_.size(), -1);
	std::vector<PooledBuffer> keptBuffers;
	keptBuffers.reserve(bufferPool_.size());
	for (size_t index = 0; index < bufferPool_.size(); ++index) {
		if (stale(bufferPool_[index].lastUsedFrame, poolEpoch_))
			continue;
		bufferRemap[index] = static_cast<int32_t>(keptBuffers.size());
		keptBuffers.push_back(std::move(bufferPool_[index]));
	}
	bufferPool_ = std::move(keptBuffers);
	for (BufferEntry& entry : buffers_) {
		if (entry.poolSlot >= 0 && static_cast<size_t>(entry.poolSlot) < bufferRemap.size())
			entry.poolSlot = bufferRemap[static_cast<size_t>(entry.poolSlot)];
	}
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
		context.timestampConsumed_ = false;
		uint32_t begin = UINT32_MAX;
		if (timestamps_ != nullptr) {
			begin = timestamps_->beginPass(passes_[index].name);
			if (begin != UINT32_MAX) {
				context.timestampQuerySet_ = timestamps_->querySet();
				context.timestampBegin_ = begin;
				context.timestampEnd_ = begin + 1;
			}
		}
		passes_[index].execute(context);
		if (timestamps_ != nullptr && begin != UINT32_MAX && !context.timestampConsumed_)
			timestamps_->dropLastPass();
	}
	if (timestamps_ != nullptr)
		timestamps_->recordResolve(encoder);
}

wgpu::TextureView FrameGraph::textureView(FrameTextureHandle handle) const {
	if (handle.index >= textures_.size())
		return {};
	const TextureEntry& entry = textures_[handle.index];
	if (entry.imported)
		return entry.view;
	if (entry.poolSlot >= 0 && static_cast<size_t>(entry.poolSlot) < texturePool_.size())
		return texturePool_[static_cast<size_t>(entry.poolSlot)].view;
	return entry.view;
}

wgpu::Texture FrameGraph::texture(FrameTextureHandle handle) const {
	if (handle.index >= textures_.size())
		return {};
	const TextureEntry& entry = textures_[handle.index];
	if (entry.imported)
		return entry.texture;
	if (entry.poolSlot >= 0 && static_cast<size_t>(entry.poolSlot) < texturePool_.size())
		return texturePool_[static_cast<size_t>(entry.poolSlot)].texture;
	return entry.texture;
}

wgpu::Buffer FrameGraph::buffer(FrameBufferHandle handle) const {
	if (handle.index >= buffers_.size())
		return {};
	const BufferEntry& entry = buffers_[handle.index];
	if (entry.imported)
		return entry.buffer;
	if (entry.poolSlot >= 0 && static_cast<size_t>(entry.poolSlot) < bufferPool_.size())
		return bufferPool_[static_cast<size_t>(entry.poolSlot)].buffer;
	return entry.buffer;
}

void FrameGraph::prepareTexture(FrameTextureHandle handle) {
	if (handle.index >= textures_.size())
		return;
	TextureEntry& entry = textures_[handle.index];
	if (entry.imported || entry.materialized)
		return;
	assignTexturePoolSlot(entry);
	ensureTexture(entry);
}

void FrameGraph::prepareBuffer(FrameBufferHandle handle) {
	if (handle.index >= buffers_.size())
		return;
	BufferEntry& entry = buffers_[handle.index];
	if (entry.imported || entry.materialized)
		return;
	assignBufferPoolSlot(entry);
	ensureBuffer(entry);
}

void FrameGraph::assignTexturePoolSlot(TextureEntry& entry) {
	for (size_t slot = 0; slot < texturePool_.size(); ++slot) {
		if (!sameDescriptor(texturePool_[slot].descriptor, entry.descriptor))
			continue;
		if (texturePool_[slot].lastUsedFrame == poolEpoch_)
			continue;
		entry.poolSlot = static_cast<int32_t>(slot);
		entry.materialized = true;
		texturePool_[slot].lastUsedFrame = poolEpoch_;
		entry.texture = texturePool_[slot].texture;
		entry.view = texturePool_[slot].view;
		return;
	}
	PooledTexture pooled;
	pooled.descriptor = entry.descriptor;
	pooled.lastUsedFrame = poolEpoch_;
	texturePool_.push_back(std::move(pooled));
	entry.poolSlot = static_cast<int32_t>(texturePool_.size() - 1);
	entry.materialized = true;
	entry.texture = texturePool_.back().texture;
	entry.view = texturePool_.back().view;
}

void FrameGraph::assignBufferPoolSlot(BufferEntry& entry) {
	for (size_t slot = 0; slot < bufferPool_.size(); ++slot) {
		if (!sameDescriptor(bufferPool_[slot].descriptor, entry.descriptor))
			continue;
		if (bufferPool_[slot].lastUsedFrame == poolEpoch_)
			continue;
		entry.poolSlot = static_cast<int32_t>(slot);
		entry.materialized = true;
		bufferPool_[slot].lastUsedFrame = poolEpoch_;
		entry.buffer = bufferPool_[slot].buffer;
		return;
	}
	PooledBuffer pooled;
	pooled.descriptor = entry.descriptor;
	pooled.lastUsedFrame = poolEpoch_;
	bufferPool_.push_back(std::move(pooled));
	entry.poolSlot = static_cast<int32_t>(bufferPool_.size() - 1);
	entry.materialized = true;
	entry.buffer = bufferPool_.back().buffer;
}

bool FrameGraph::live(size_t passIndex) const { return passIndex < live_.size() && live_[passIndex]; }

size_t FrameGraph::livePassCount() const { return static_cast<size_t>(std::count(live_.begin(), live_.end(), true)); }

bool FrameGraph::isTextureImported(FrameTextureHandle handle) const noexcept {
	return handle.index < textures_.size() && textures_[handle.index].imported;
}

bool FrameGraph::isBufferImported(FrameBufferHandle handle) const noexcept {
	return handle.index < buffers_.size() && buffers_[handle.index].imported;
}

uint32_t FrameGraph::texturePoolSlot(FrameTextureHandle handle) const noexcept {
	if (handle.index >= textures_.size() || textures_[handle.index].poolSlot < 0)
		return UINT32_MAX;
	return static_cast<uint32_t>(textures_[handle.index].poolSlot);
}

uint32_t FrameGraph::bufferPoolSlot(FrameBufferHandle handle) const noexcept {
	if (handle.index >= buffers_.size() || buffers_[handle.index].poolSlot < 0)
		return UINT32_MAX;
	return static_cast<uint32_t>(buffers_[handle.index].poolSlot);
}

std::string FrameGraph::dumpJson() const {
	std::ostringstream out;
	out << "{\n  \"frame\": " << frameIndex_ << ",\n  \"poolEpoch\": " << poolEpoch_
		<< ",\n  \"pooledTextures\": " << texturePool_.size() << ",\n  \"pooledBuffers\": " << bufferPool_.size()
		<< ",\n  \"resources\": [\n";
	const size_t textureCount = textures_.size();
	const size_t bufferCount = buffers_.size();
	for (size_t index = 0; index < textureCount; ++index) {
		const TextureEntry& entry = textures_[index];
		out << "    {\"type\": \"texture\", \"index\": " << index << ", \"label\": ";
		writeJsonString(out, entry.label);
		out << ", \"format\": " << static_cast<int>(entry.descriptor.format)
			<< ", \"width\": " << entry.descriptor.width << ", \"height\": " << entry.descriptor.height
			<< ", \"samples\": " << entry.descriptor.sampleCount
			<< ", \"imported\": " << (entry.imported ? "true" : "false")
			<< ", \"preserved\": " << (entry.preserved ? "true" : "false")
			<< ", \"poolSlot\": " << (entry.poolSlot < 0 ? -1 : entry.poolSlot) << ", \"lifetime\": [" << entry.firstUse
			<< ", " << entry.lastUse << "]}";
		if (index + 1 < textureCount || bufferCount != 0)
			out << ',';
		out << '\n';
	}
	for (size_t index = 0; index < bufferCount; ++index) {
		const BufferEntry& entry = buffers_[index];
		out << "    {\"type\": \"buffer\", \"index\": " << index << ", \"label\": ";
		writeJsonString(out, entry.label);
		out << ", \"size\": " << entry.descriptor.size
			<< ", \"usage\": " << static_cast<uint32_t>(entry.descriptor.usage)
			<< ", \"imported\": " << (entry.imported ? "true" : "false")
			<< ", \"preserved\": " << (entry.preserved ? "true" : "false")
			<< ", \"poolSlot\": " << (entry.poolSlot < 0 ? -1 : entry.poolSlot) << ", \"lifetime\": [" << entry.firstUse
			<< ", " << entry.lastUse << "]}";
		if (index + 1 < bufferCount)
			out << ',';
		out << '\n';
	}
	out << "  ],\n  \"validation\": [";
	for (size_t index = 0; index < validationMessages_.size(); ++index) {
		if (index != 0)
			out << ", ";
		writeJsonString(out, validationMessages_[index]);
	}
	out << "],\n  \"passes\": [\n";
	for (size_t index = 0; index < passes_.size(); ++index) {
		const Pass& pass = passes_[index];
		out << "    {\"index\": " << index << ", \"name\": ";
		writeJsonString(out, pass.name);
		out << ", \"live\": " << (live(index) ? "true" : "false") << ", \"cullReason\": ";
		writeJsonString(
			out, index < cullReasons_.size() ? std::string_view(cullReasons_[index]) : std::string_view("unknown"));
		out << ", \"sideEffect\": " << (pass.sideEffect ? "true" : "false")
			<< ", \"kind\": " << (pass.compute ? "\"compute\"" : "\"render\"") << ", \"reads\": [";
		for (size_t i = 0; i < pass.textureReads.size(); ++i) {
			out << pass.textureReads[i].index;
			if (i + 1 < pass.textureReads.size())
				out << ", ";
		}
		out << "], \"writes\": [";
		for (size_t i = 0; i < pass.textureWrites.size(); ++i) {
			out << pass.textureWrites[i].index;
			if (i + 1 < pass.textureWrites.size())
				out << ", ";
		}
		out << "], \"bufferReads\": [";
		for (size_t i = 0; i < pass.bufferReads.size(); ++i) {
			out << pass.bufferReads[i].index;
			if (i + 1 < pass.bufferReads.size())
				out << ", ";
		}
		out << "], \"bufferWrites\": [";
		for (size_t i = 0; i < pass.bufferWrites.size(); ++i) {
			out << pass.bufferWrites[i].index;
			if (i + 1 < pass.bufferWrites.size())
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
	if (entry.imported || !device_)
		return;
	if (entry.poolSlot < 0 || static_cast<size_t>(entry.poolSlot) >= texturePool_.size())
		return;
	PooledTexture& pooled = texturePool_[static_cast<size_t>(entry.poolSlot)];
	if (!pooled.texture) {
		wgpu::TextureDescriptor descriptor{};
		descriptor.label = entry.label.c_str();
		descriptor.size = {pooled.descriptor.width, pooled.descriptor.height, pooled.descriptor.depthOrArrayLayers};
		descriptor.format = pooled.descriptor.format;
		descriptor.usage = pooled.descriptor.usage;
		descriptor.dimension = pooled.descriptor.dimension;
		descriptor.mipLevelCount = pooled.descriptor.mipLevelCount;
		descriptor.sampleCount = pooled.descriptor.sampleCount;
		++textureCreations_;
		if (stats_ != nullptr)
			++stats_->wgpuCalls;
		pooled.texture = device_.CreateTexture(&descriptor);
		if (stats_ != nullptr)
			++stats_->wgpuCalls;
		pooled.view = pooled.texture.CreateView();
	}
	entry.texture = pooled.texture;
	entry.view = pooled.view;
}

void FrameGraph::ensureBuffer(BufferEntry& entry) {
	if (entry.imported || !device_)
		return;
	if (entry.poolSlot < 0 || static_cast<size_t>(entry.poolSlot) >= bufferPool_.size())
		return;
	PooledBuffer& pooled = bufferPool_[static_cast<size_t>(entry.poolSlot)];
	if (!pooled.buffer) {
		wgpu::BufferDescriptor descriptor{};
		descriptor.label = entry.label.c_str();
		descriptor.size = pooled.descriptor.size;
		descriptor.usage = pooled.descriptor.usage;
		++bufferCreations_;
		if (stats_ != nullptr)
			++stats_->wgpuCalls;
		pooled.buffer = device_.CreateBuffer(&descriptor);
	}
	entry.buffer = pooled.buffer;
}

} // namespace eos::render
