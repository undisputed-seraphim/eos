#include <boost/test/unit_test.hpp>

#include "eos/gpu/caches.h"

namespace {

BOOST_AUTO_TEST_SUITE(gpu_cache_suite)

BOOST_AUTO_TEST_CASE(sampler_hash_tracks_fields) {
	wgpu::SamplerDescriptor descriptor{};
	descriptor.addressModeU = wgpu::AddressMode::Repeat;
	descriptor.addressModeV = wgpu::AddressMode::Repeat;
	descriptor.addressModeW = wgpu::AddressMode::ClampToEdge;
	descriptor.magFilter = wgpu::FilterMode::Linear;
	descriptor.minFilter = wgpu::FilterMode::Linear;
	descriptor.mipmapFilter = wgpu::MipmapFilterMode::Linear;
	descriptor.maxAnisotropy = 4;

	const wgpu::SamplerDescriptor same = descriptor;
	BOOST_CHECK_EQUAL(eos::gpu::detail::hashSampler(descriptor), eos::gpu::detail::hashSampler(same));

	wgpu::SamplerDescriptor different = descriptor;
	different.addressModeU = wgpu::AddressMode::ClampToEdge;
	BOOST_CHECK_NE(eos::gpu::detail::hashSampler(descriptor), eos::gpu::detail::hashSampler(different));
}

BOOST_AUTO_TEST_CASE(layout_hash_tracks_entries) {
	wgpu::BindGroupLayoutEntry entries[2]{};
	entries[0].binding = 0;
	entries[0].visibility = wgpu::ShaderStage::Fragment;
	entries[0].buffer.type = wgpu::BufferBindingType::Uniform;
	entries[0].buffer.minBindingSize = 128;
	entries[1].binding = 1;
	entries[1].visibility = wgpu::ShaderStage::Fragment;
	entries[1].texture.sampleType = wgpu::TextureSampleType::Float;
	entries[1].texture.viewDimension = wgpu::TextureViewDimension::e2D;

	const uint64_t baseline = eos::gpu::detail::hashLayout(entries);
	BOOST_CHECK_EQUAL(baseline, eos::gpu::detail::hashLayout(entries));

	entries[1].binding = 2;
	BOOST_CHECK_NE(baseline, eos::gpu::detail::hashLayout(entries));
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
