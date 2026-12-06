#include <boost/test/unit_test.hpp>

#include <fstream>
#include <string>

#include "eos/assets/gltf.h"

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
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
