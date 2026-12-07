#include "capture.h"

#include <cstring>
#include <utility>

#include "eos/core/log.h"
#include "eos/gpu/callback.h"
#include "stb_image_write.h"

namespace eos::samples {
namespace {

constexpr const char* kLogger = "eos.samples.capture";

void appendToVector(void* context, void* data, int size) {
	auto* png = static_cast<std::vector<uint8_t>*>(context);
	const auto* bytes = static_cast<const uint8_t*>(data);
	png->insert(png->end(), bytes, bytes + size);
}

} // namespace

void captureToPng(
	const wgpu::Device& device,
	const wgpu::Queue& queue,
	const wgpu::Texture& texture,
	uint32_t width,
	uint32_t height,
	PngCallback done) {
	if (!device || !queue || !texture || width == 0 || height == 0) {
		done({});
		return;
	}

	const uint64_t tightBytesPerRow = static_cast<uint64_t>(width) * 4;
	const uint64_t alignedBytesPerRow = (tightBytesPerRow + 255) & ~uint64_t{255};
	const uint64_t bufferSize = alignedBytesPerRow * height;

	const wgpu::TextureFormat format = texture.GetFormat();
	const bool bgra = format == wgpu::TextureFormat::BGRA8Unorm || format == wgpu::TextureFormat::BGRA8UnormSrgb;
	const bool rgba = format == wgpu::TextureFormat::RGBA8Unorm || format == wgpu::TextureFormat::RGBA8UnormSrgb;
	if (!bgra && !rgba) {
		EOS_LOG_ERROR(kLogger, "unsupported capture format {}", static_cast<int>(format));
		done({});
		return;
	}

	wgpu::BufferDescriptor bufferDescriptor{};
	bufferDescriptor.label = "readback";
	bufferDescriptor.size = bufferSize;
	bufferDescriptor.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
	wgpu::Buffer buffer = device.CreateBuffer(&bufferDescriptor);

	wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
	wgpu::TexelCopyTextureInfo source{};
	source.texture = texture;
	source.aspect = wgpu::TextureAspect::All;
	wgpu::TexelCopyBufferInfo destination{};
	destination.buffer = buffer;
	destination.layout.bytesPerRow = alignedBytesPerRow;
	destination.layout.rowsPerImage = height;
	wgpu::Extent3D extent{width, height, 1};
	encoder.CopyTextureToBuffer(&source, &destination, &extent);
	wgpu::CommandBuffer commands = encoder.Finish();
	queue.Submit(1, &commands);

	buffer.MapAsync(
		wgpu::MapMode::Read,
		0,
		bufferSize,
		eos::gpu::callbackMode(),
		[buffer, done = std::move(done), width, height, alignedBytesPerRow, bgra](
			wgpu::MapAsyncStatus status, wgpu::StringView) {
			if (status != wgpu::MapAsyncStatus::Success) {
				EOS_LOG_ERROR(kLogger, "buffer map failed ({})", static_cast<int>(status));
				done({});
				return;
			}

			const auto* mapped =
				static_cast<const uint8_t*>(buffer.GetConstMappedRange(0, alignedBytesPerRow * height));
			if (!mapped) {
				EOS_LOG_ERROR(kLogger, "mapped range is null");
				buffer.Unmap();
				done({});
				return;
			}

			std::vector<uint8_t> tight(static_cast<size_t>(width) * height * 4);
			for (uint32_t y = 0; y < height; ++y) {
				auto* destination = tight.data() + static_cast<size_t>(y) * width * 4;
				const auto* source = mapped + static_cast<size_t>(y) * alignedBytesPerRow;
				if (!bgra) {
					std::memcpy(destination, source, static_cast<size_t>(width) * 4);
					continue;
				}
				for (uint32_t x = 0; x < width; ++x) {
					destination[x * 4 + 0] = source[x * 4 + 2];
					destination[x * 4 + 1] = source[x * 4 + 1];
					destination[x * 4 + 2] = source[x * 4 + 0];
					destination[x * 4 + 3] = source[x * 4 + 3];
				}
			}
			buffer.Unmap();

			std::vector<uint8_t> png;
			png.reserve(64 * 1024);
			if (stbi_write_png_to_func(
					&appendToVector,
					&png,
					static_cast<int>(width),
					static_cast<int>(height),
					4,
					tight.data(),
					static_cast<int>(width) * 4) == 0) {
				EOS_LOG_ERROR(kLogger, "PNG encoding failed");
				done({});
				return;
			}
			EOS_LOG_DEBUG(kLogger, "captured {}x{} ({} bytes)", width, height, png.size());
			done(std::move(png));
		});
}

} // namespace eos::samples
