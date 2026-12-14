#include <boost/test/unit_test.hpp>

#include <string>

#include "eos/render/frame_graph.h"

namespace {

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
	const FrameTextureHandle finalTarget = graph.importTexture(1, {}, {}, "final");
	const FrameTextureHandle intermediate = graph.createTexture(2, colorTarget("intermediate"));
	const FrameTextureHandle unused = graph.createTexture(3, colorTarget("unused"));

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
	const FrameTextureHandle finalTarget = graph.importTexture(1, {}, {}, "final");
	const FrameTextureHandle normal = graph.createTexture(2, colorTarget("normal"));
	graph.preserve(normal);

	graph.addPass("prepass").write(normal).execute([](auto&) {});
	graph.addPass("output").write(finalTarget).execute([](auto&) {});

	graph.compile();
	BOOST_CHECK(graph.live(0));
	BOOST_CHECK(graph.live(1));
}

BOOST_AUTO_TEST_CASE(dump_json_escapes_labels) {
	FrameGraph graph;
	const FrameTextureHandle texture = graph.createTexture(1, colorTarget("a\"b\\c\n"));
	graph.addPass("p\"q").write(texture).execute([](auto&) {});
	graph.compile();

	const std::string json = graph.dumpJson();
	BOOST_CHECK(json.find("a\\\"b\\\\c\\n") != std::string::npos);
	BOOST_CHECK(json.find("p\\\"q") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(textures_persist_across_frames) {
	FrameGraph graph;
	const FrameTextureHandle first = graph.createTexture(7, colorTarget("color"));
	graph.beginFrame();
	const FrameTextureHandle second = graph.createTexture(7, colorTarget("color"));
	BOOST_CHECK_EQUAL(first.index, second.index);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
