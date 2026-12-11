#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "eos/assets/gltf.h"
#include "eos/assets/texture.h"

namespace {

BOOST_AUTO_TEST_SUITE(assets_suite)

BOOST_AUTO_TEST_CASE(load_damaged_helmet) {
	const std::string path = std::string(EOS_ASSET_DIR) + "/DamagedHelmet/DamagedHelmet.gltf";
	std::ifstream file(path, std::ios::binary);
	if (!file) {
		BOOST_TEST_MESSAGE("skipping glTF test; run scripts/fetch-assets.py first");
		return;
	}
	file.close();

	auto asset = eos::assets::loadGltf(path);
	BOOST_REQUIRE(asset);
	BOOST_CHECK_EQUAL(asset->meshes.size(), 1u);
	BOOST_CHECK_EQUAL(asset->materials.size(), 1u);
	BOOST_CHECK_EQUAL(asset->textures.size(), 5u);
	BOOST_CHECK_EQUAL(asset->nodes.size(), 1u);
	BOOST_REQUIRE(!asset->meshes.empty());
	BOOST_CHECK_GT(asset->meshes[0].vertices.size(), 1000u);
	BOOST_CHECK_GT(asset->meshes[0].indices.size(), 1000u);
	BOOST_CHECK(asset->bounds.valid());
	BOOST_CHECK(asset->materials[0].baseColorTexture != UINT32_MAX);
	if (asset->materials[0].baseColorTexture < asset->textures.size())
		BOOST_CHECK(asset->textures[asset->materials[0].baseColorTexture].srgb);
	BOOST_CHECK_EQUAL(asset->nodes[0].mesh, 0u);

	BOOST_REQUIRE(!asset->textures.empty());
	BOOST_CHECK_GT(asset->textures[0].levels.size(), 1u);
	BOOST_CHECK_EQUAL(asset->textures[0].width(), asset->textures[0].levels[0].width);
	BOOST_CHECK_EQUAL(asset->textures[0].height(), asset->textures[0].levels[0].height);
}

BOOST_AUTO_TEST_CASE(load_seed_san) {
	const std::string path = std::string(EOS_ASSET_DIR) + "/Seed-san/vrm/Seed-san.vrm";
	std::ifstream file(path, std::ios::binary);
	if (!file) {
		BOOST_TEST_MESSAGE("skipping Seed-san test; run scripts/fetch-assets.py first");
		return;
	}
	file.close();

	auto asset = eos::assets::loadGltf(path);
	BOOST_REQUIRE(asset);
	BOOST_CHECK_EQUAL(asset->meshes.size(), 21u);
	BOOST_CHECK_EQUAL(asset->materials.size(), 17u);
	BOOST_CHECK_EQUAL(asset->nodes.size(), 21u);
	BOOST_CHECK(!asset->textures.empty());
	BOOST_CHECK(asset->bounds.valid());
}

BOOST_AUTO_TEST_CASE(rejects_malformed_gltf) {
	const std::filesystem::path path = std::filesystem::temp_directory_path() / "eos_malformed.gltf";
	{
		std::ofstream file(path, std::ios::binary);
		file << R"json({
  "asset": {"version": "2.0"},
  "buffers": [{"uri": "data:application/octet-stream;base64,AAAA", "byteLength": 4}],
  "bufferViews": [{"buffer": 0, "byteOffset": 2, "byteLength": 100}],
  "accessors": [{"bufferView": 0, "componentType": 5126, "count": 1, "type": "VEC3"}],
  "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
  "nodes": [{"mesh": 0}],
  "scenes": [{"nodes": [0]}],
  "scene": 0
})json";
	}
	auto asset = eos::assets::loadGltf(path.string());
	BOOST_CHECK(!asset);
	std::filesystem::remove(path);
}

BOOST_AUTO_TEST_CASE(mip_chain_dimensions) {
	eos::assets::TextureLevel level0;
	level0.width = 4;
	level0.height = 4;
	level0.rgba8.assign(4 * 4 * 4, 128);

	const std::vector<eos::assets::TextureLevel> levels = eos::assets::buildMipChain(std::move(level0), false);
	BOOST_REQUIRE_EQUAL(levels.size(), 3u);
	BOOST_CHECK_EQUAL(levels[0].width, 4u);
	BOOST_CHECK_EQUAL(levels[1].width, 2u);
	BOOST_CHECK_EQUAL(levels[2].width, 1u);
	BOOST_REQUIRE_EQUAL(levels[2].rgba8.size(), 4u);
	for (const uint8_t value : levels[2].rgba8)
		BOOST_CHECK_EQUAL(value, 128u);
}

BOOST_AUTO_TEST_CASE(mip_chain_filters_srgb_in_linear_space) {
	eos::assets::TextureLevel level0;
	level0.width = 2;
	level0.height = 2;
	level0.rgba8 = {
		0,
		0,
		0,
		255,
		255,
		255,
		255,
		255,
		0,
		0,
		0,
		255,
		255,
		255,
		255,
		255,
	};

	const std::vector<eos::assets::TextureLevel> levels = eos::assets::buildMipChain(std::move(level0), true);
	BOOST_REQUIRE_EQUAL(levels.size(), 2u);
	// Linear average of black and white is 0.5; sRGB encoding is about 188.
	BOOST_CHECK_GE(levels[1].rgba8[0], 187u);
	BOOST_CHECK_LE(levels[1].rgba8[0], 189u);
	BOOST_CHECK_EQUAL(levels[1].rgba8[3], 255u);
}

BOOST_AUTO_TEST_CASE(mip_chain_odd_dimensions) {
	eos::assets::TextureLevel level0;
	level0.width = 3;
	level0.height = 5;
	level0.rgba8.assign(3 * 5 * 4, 255);

	const std::vector<eos::assets::TextureLevel> levels = eos::assets::buildMipChain(std::move(level0), false);
	BOOST_REQUIRE_EQUAL(levels.size(), 3u);
	BOOST_CHECK_EQUAL(levels[1].width, 1u);
	BOOST_CHECK_EQUAL(levels[1].height, 2u);
	BOOST_CHECK_EQUAL(levels[2].width, 1u);
	BOOST_CHECK_EQUAL(levels[2].height, 1u);
}

BOOST_AUTO_TEST_CASE(loads_authored_tangents) {
	const std::string path = std::string(EOS_ASSET_DIR) + "/AlphaBlendModeTest/AlphaBlendModeTest.gltf";
	auto asset = eos::assets::loadGltf(path);
	BOOST_REQUIRE(asset);
	bool found = false;
	for (const eos::assets::Mesh& mesh : asset->meshes) {
		for (const eos::assets::MeshVertex& vertex : mesh.vertices) {
			if (eos::math::length(vertex.tangent.xyz()) > 1.0e-4f) {
				found = true;
				break;
			}
		}
		if (found)
			break;
	}
	BOOST_CHECK(found);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
