#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "eos/render/frame_graph.h"

namespace {

using eos::render::FrameBufferHandle;
using eos::render::FrameGraph;
using eos::render::FrameTextureHandle;
using eos::render::TextureDesc;

TextureDesc colorTarget(const char* label, uint32_t width = 64, uint32_t height = 64) {
	TextureDesc descriptor;
	descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
	descriptor.width = width;
	descriptor.height = height;
	descriptor.label = label;
	return descriptor;
}

BOOST_AUTO_TEST_SUITE(frame_graph_suite)

BOOST_AUTO_TEST_CASE(culls_dead_passes_and_keeps_producers) {
	FrameGraph graph;
	const FrameTextureHandle finalTarget = graph.importTexture({}, {}, "final");
	const FrameTextureHandle intermediate = graph.createTexture(colorTarget("intermediate"));
	const FrameTextureHandle unused = graph.createTexture(colorTarget("unused"));

	graph.addPass("producer").write(intermediate).execute([](auto&) {});
	graph.addPass("consumer").read(intermediate).write(finalTarget).execute([](auto&) {});
	graph.addPass("dead").write(unused).execute([](auto&) {});

	graph.compile();
	BOOST_CHECK(graph.live(0));
	BOOST_CHECK(graph.live(1));
	BOOST_CHECK(!graph.live(2));
	BOOST_CHECK_EQUAL(graph.livePassCount(), 2u);

	const std::string json = graph.dumpJson();
	BOOST_CHECK(json.find("\"name\": \"producer\"") != std::string::npos);
	BOOST_CHECK(json.find("\"name\": \"dead\", \"live\": false") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(preserved_resources_keep_their_producer) {
	FrameGraph graph;
	const FrameTextureHandle finalTarget = graph.importTexture({}, {}, "final");
	const FrameTextureHandle normal = graph.createTexture(colorTarget("normal"));
	graph.preserve(normal);

	graph.addPass("prepass").write(normal).execute([](auto&) {});
	graph.addPass("output").write(finalTarget).execute([](auto&) {});

	graph.compile();
	BOOST_CHECK(graph.live(0));
	BOOST_CHECK(graph.live(1));
}

BOOST_AUTO_TEST_CASE(dump_json_escapes_labels) {
	FrameGraph graph;
	const FrameTextureHandle texture = graph.createTexture(colorTarget("a\"b\\c\n"));
	graph.addPass("p\"q").write(texture).execute([](auto&) {});
	graph.compile();

	const std::string json = graph.dumpJson();
	BOOST_CHECK(json.find("a\\\"b\\\\c\\n") != std::string::npos);
	BOOST_CHECK(json.find("p\\\"q") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(textures_persist_across_frames) {
	FrameGraph graph;
	graph.beginFrame();
	const FrameTextureHandle first = graph.createTexture(colorTarget("color"));
	graph.addPass("first").write(first).sideEffect().execute([](auto&) {});
	graph.compile();
	const uint32_t slot = graph.texturePoolSlot(first);
	BOOST_CHECK_NE(slot, UINT32_MAX);
	graph.beginFrame();
	const FrameTextureHandle second = graph.createTexture(colorTarget("color"));
	graph.addPass("second").write(second).sideEffect().execute([](auto&) {});
	graph.compile();
	BOOST_CHECK_EQUAL(graph.texturePoolSlot(second), slot);
}

BOOST_AUTO_TEST_CASE(compute_pass_writes_ordered_before_render_read) {
	FrameGraph graph;
	graph.beginFrame();
	const FrameBufferHandle buffer =
		graph.createBuffer(eos::render::BufferDesc{64, wgpu::BufferUsage::Storage, "compute output"});
	std::vector<std::string> order;
	graph.addComputePass("compute").write(buffer).execute([&](auto&) { order.push_back("compute"); });
	graph.addPass("render").read(buffer).sideEffect().execute([&](auto&) { order.push_back("render"); });
	graph.compile();
	BOOST_CHECK(graph.live(0));
	BOOST_CHECK(graph.live(1));
	wgpu::CommandEncoder encoder;
	graph.execute(encoder);
	BOOST_REQUIRE_EQUAL(order.size(), 2u);
	BOOST_CHECK_EQUAL(order[0], "compute");
	BOOST_CHECK_EQUAL(order[1], "render");
	const std::string json = graph.dumpJson();
	BOOST_CHECK(json.find("\"name\": \"compute\"") != std::string::npos);
	BOOST_CHECK(json.find("\"kind\": \"compute\"") != std::string::npos);
	BOOST_CHECK(json.find("\"type\": \"buffer\"") != std::string::npos);
	BOOST_CHECK(json.find("\"bufferWrites\": [0]") != std::string::npos);
	BOOST_CHECK(json.find("\"bufferReads\": [0]") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(pool_reuses_non_overlapping_transients_only) {
	{
		FrameGraph graph;
		graph.beginFrame();
		const FrameTextureHandle first = graph.createTexture(colorTarget("first"));
		const FrameTextureHandle second = graph.createTexture(colorTarget("second"));
		graph.addPass("write first").write(first).sideEffect().execute([](auto&) {});
		graph.addPass("read first").read(first).sideEffect().execute([](auto&) {});
		graph.addPass("write second").write(second).sideEffect().execute([](auto&) {});
		graph.compile();
		BOOST_REQUIRE(graph.live(0));
		BOOST_REQUIRE(graph.live(1));
		BOOST_REQUIRE(graph.live(2));
		BOOST_CHECK_EQUAL(graph.texturePoolSlot(first), graph.texturePoolSlot(second));
		BOOST_CHECK_EQUAL(graph.pooledTextureCount(), 1u);
	}
	{
		FrameGraph graph;
		graph.beginFrame();
		const FrameTextureHandle first = graph.createTexture(colorTarget("first"));
		const FrameTextureHandle second = graph.createTexture(colorTarget("second"));
		graph.addPass("write first").write(first).sideEffect().execute([](auto&) {});
		graph.addPass("overlap").read(first).write(second).sideEffect().execute([](auto&) {});
		graph.addPass("read second").read(second).sideEffect().execute([](auto&) {});
		graph.compile();
		BOOST_CHECK_NE(graph.texturePoolSlot(first), graph.texturePoolSlot(second));
		BOOST_CHECK_EQUAL(graph.pooledTextureCount(), 2u);
	}
}

BOOST_AUTO_TEST_CASE(buffer_pool_reuses_and_evicts) {
	FrameGraph graph;
	graph.beginFrame();
	const eos::render::BufferDesc descriptor{256, wgpu::BufferUsage::Storage, "scratch"};
	const FrameBufferHandle first = graph.createBuffer(descriptor);
	const FrameBufferHandle second = graph.createBuffer(descriptor);
	graph.addComputePass("a").write(first).sideEffect().execute([](auto&) {});
	graph.addComputePass("b").write(second).sideEffect().execute([](auto&) {});
	graph.compile();
	BOOST_CHECK_EQUAL(graph.bufferPoolSlot(first), graph.bufferPoolSlot(second));
	BOOST_CHECK_EQUAL(graph.pooledBufferCount(), 1u);
	const auto emptyFrame = [&]() {
		graph.beginFrame();
		graph.addPass("empty").sideEffect().execute([](auto&) {});
		graph.compile();
	};
	emptyFrame();
	emptyFrame();
	BOOST_CHECK_EQUAL(graph.pooledBufferCount(), 1u);
	emptyFrame();
	BOOST_CHECK_EQUAL(graph.pooledBufferCount(), 0u);
}

BOOST_AUTO_TEST_CASE(idle_transients_evicted_after_three_unused_frames) {
	FrameGraph graph;
	graph.beginFrame();
	const FrameTextureHandle texture = graph.createTexture(colorTarget("temporary"));
	graph.addPass("use").write(texture).sideEffect().execute([](auto&) {});
	graph.compile();
	BOOST_CHECK_EQUAL(graph.pooledTextureCount(), 1u);
	const auto emptyFrame = [&]() {
		graph.beginFrame();
		graph.addPass("empty").sideEffect().execute([](auto&) {});
		graph.compile();
	};
	emptyFrame();
	emptyFrame();
	BOOST_CHECK_EQUAL(graph.pooledTextureCount(), 1u);
	emptyFrame();
	BOOST_CHECK_EQUAL(graph.pooledTextureCount(), 0u);
}

BOOST_AUTO_TEST_CASE(imported_resources_are_never_pooled) {
	FrameGraph graph;
	graph.beginFrame();
	const FrameTextureHandle texture = graph.importTexture({}, {}, "imported texture");
	const FrameBufferHandle buffer = graph.importBuffer({}, "imported buffer");
	graph.addPass("use").read(texture).read(buffer).write(texture).write(buffer).sideEffect().execute([](auto&) {});
	graph.compile();
	BOOST_CHECK(graph.isTextureImported(texture));
	BOOST_CHECK(graph.isBufferImported(buffer));
	BOOST_CHECK_EQUAL(graph.texturePoolSlot(texture), UINT32_MAX);
	BOOST_CHECK_EQUAL(graph.bufferPoolSlot(buffer), UINT32_MAX);
	BOOST_CHECK_EQUAL(graph.pooledTextureCount(), 0u);
	BOOST_CHECK_EQUAL(graph.pooledBufferCount(), 0u);
	const std::string json = graph.dumpJson();
	BOOST_CHECK(json.find("\"label\": \"imported texture\", \"format\"") != std::string::npos);
	BOOST_CHECK(json.find("\"label\": \"imported buffer\"") != std::string::npos);
	BOOST_CHECK(json.find("\"poolSlot\": -1") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(prepass_culled_when_edges_are_off) {
	for (const bool edgesEnabled : {false, true}) {
		FrameGraph graph;
		graph.beginFrame();
		const FrameTextureHandle depth = graph.createTexture(colorTarget("prepass depth"));
		const FrameTextureHandle normal = graph.createTexture(colorTarget("prepass normal"));
		const FrameTextureHandle id = graph.createTexture(colorTarget("prepass id"));
		const FrameTextureHandle mask = graph.createTexture(colorTarget("edge mask"));
		graph.addPass("prepass").write(depth).write(normal).write(id).execute([](auto&) {});
		if (edgesEnabled) {
			graph.preserve(depth);
			graph.preserve(normal);
			graph.preserve(id);
			graph.addPass("edge mask").read(depth).read(normal).read(id).write(mask).sideEffect().execute([](auto&) {});
		}
		graph.compile();
		BOOST_CHECK_EQUAL(graph.live(0), edgesEnabled);
	}
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
