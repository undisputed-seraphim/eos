#include <boost/test/unit_test.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "eos/assets/gltf.h"
#include "eos/assets/texture.h"
#include "eos/scene/gltf_scene.h"

namespace {

BOOST_AUTO_TEST_SUITE(assets_suite)

BOOST_AUTO_TEST_CASE(smoothed_normals_weld_across_duplicated_positions) {
	const std::vector<eos::math::Vec3f> positions = {
		{0.0f, 0.0f, 0.0f},
		{1.0f, 0.0f, 0.0f},
		{1.0f, 1.0f, 0.0f},
		{0.0f, 1.0f, 0.0f},
		// Duplicate seam vertices for a second quad in the same plane.
		{1.0f, 0.0f, 0.0f},
		{2.0f, 0.0f, 0.0f},
		{2.0f, 1.0f, 0.0f},
		{1.0f, 1.0f, 0.0f},
	};
	const std::vector<uint32_t> indices = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};
	const std::vector<eos::math::Vec3f> normals = eos::assets::computeSmoothedNormals(positions, indices);
	BOOST_REQUIRE_EQUAL(normals.size(), positions.size());
	for (const eos::math::Vec3f& normal : normals) {
		BOOST_CHECK_CLOSE(normal.z, 1.0f, 0.001f);
		BOOST_CHECK_SMALL(std::abs(normal.x), 1.0e-4f);
		BOOST_CHECK_SMALL(std::abs(normal.y), 1.0e-4f);
	}
	// The duplicated seam vertices must agree after welding.
	BOOST_CHECK((normals[1] == normals[4]));
	BOOST_CHECK((normals[2] == normals[7]));
}

BOOST_AUTO_TEST_CASE(smoothed_normals_weld_across_quantization_cells) {
	// These two seam vertices straddle the old fixed 0.1 mm cell boundary while
	// remaining within the bounds-relative weld epsilon.
	const std::vector<eos::math::Vec3f> positions = {
		{0.000049f, 0.0f, 0.0f},
		{1.0f, 0.0f, 0.0f},
		{0.0f, 1.0f, 0.0f},
		{0.000051f, 0.0f, 0.0f},
		{1.0f, 0.0f, 0.0f},
		{0.0f, 0.0f, 1.0f},
	};
	const std::vector<uint32_t> indices = {0, 1, 2, 3, 4, 5};
	const std::vector<eos::math::Vec3f> normals = eos::assets::computeSmoothedNormals(positions, indices);
	BOOST_REQUIRE_EQUAL(normals.size(), positions.size());
	BOOST_CHECK_CLOSE(normals[0].y, normals[3].y, 0.001f);
	BOOST_CHECK_CLOSE(normals[0].z, normals[3].z, 0.001f);
	BOOST_CHECK(std::abs(normals[0].y) > 0.1f);
	BOOST_CHECK(normals[0].z > 0.1f);
}

BOOST_AUTO_TEST_CASE(smoothed_normals_weld_transitively_independent_of_order) {
	// A-B and B-C are within the bounds-relative epsilon while A-C is not. The
	// old first-match search made the equivalence classes depend on vertex
	// order; the union-find pass must close the chain.
	const float epsilon = 1.41421356f * 1.0e-5f;
	const float b = epsilon * 0.75f;
	const float c = epsilon * 1.5f;
	const std::vector<eos::math::Vec3f> positions = {
		{0.0f, 0.0f, 0.0f},
		{1.0f, 0.0f, 0.0f},
		{0.0f, 1.0f, 0.0f},
		{b, 0.0f, 0.0f},
		{1.0f, 0.0f, 0.0f},
		{0.0f, 0.0f, 1.0f},
		{c, 0.0f, 0.0f},
		{1.0f, 0.0f, 0.0f},
		{0.0f, 0.0f, 1.0f},
	};
	const std::vector<uint32_t> indices = {0, 1, 2, 3, 4, 5, 6, 7, 8};
	const std::vector<eos::math::Vec3f> normals = eos::assets::computeSmoothedNormals(positions, indices);
	BOOST_REQUIRE_EQUAL(normals.size(), positions.size());
	BOOST_CHECK((normals[0] == normals[3]));
	BOOST_CHECK((normals[0] == normals[6]));
}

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
	BOOST_CHECK_GT(asset->meshes[0].positions.size(), 1000u);
	BOOST_CHECK_GT(asset->meshes[0].indices.size(), 1000u);
	BOOST_CHECK_GT(eos::math::length(asset->meshes[0].outlineNormals[0]), 0.5f);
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
	BOOST_CHECK_EQUAL(asset->nodeHierarchy.size(), 147u);
	BOOST_REQUIRE_EQUAL(asset->skins.size(), 5u);
	BOOST_CHECK_EQUAL(asset->skins[0].joints.size(), 23u);
	BOOST_CHECK_EQUAL(asset->skins[0].inverseBindMatrices.size(), 23u);
	BOOST_REQUIRE(!asset->meshes.empty());
	BOOST_CHECK_EQUAL(asset->meshes[0].joints.size(), asset->meshes[0].positions.size());
	BOOST_CHECK_EQUAL(asset->meshes[0].weights.size(), asset->meshes[0].positions.size());
	BOOST_CHECK(asset->nodes[0].skin != UINT32_MAX);
	BOOST_CHECK(!asset->textures.empty());
	BOOST_CHECK(asset->bounds.valid());

	// VRMC_vrm metadata and humanoid bone map.
	BOOST_REQUIRE(asset->vrm.present);
	BOOST_CHECK_EQUAL(asset->vrm.specVersion, "1.0");
	BOOST_CHECK_EQUAL(asset->vrm.meta.name, "Seed-san");
	BOOST_REQUIRE(!asset->vrm.meta.authors.empty());
	BOOST_CHECK_EQUAL(asset->vrm.meta.authors[0], "VirtualCast, Inc.");
	BOOST_CHECK(asset->vrm.meta.allowRedistribution);
	BOOST_CHECK_EQUAL(asset->vrm.meta.commercialUsage, "corporation");
	BOOST_CHECK_EQUAL(asset->vrm.humanoid.bones.size(), 51u);
	BOOST_CHECK_EQUAL(asset->vrm.humanoid.find("head"), 45u);
	BOOST_CHECK_EQUAL(asset->vrm.humanoid.find("leftUpperArm"), 83u);
	BOOST_CHECK_EQUAL(asset->vrm.humanoid.find("hips"), 3u);
	BOOST_CHECK_EQUAL(asset->vrm.humanoid.find("missing"), UINT32_MAX);

	// VRMC_springBone subset fields.
	BOOST_CHECK_EQUAL(asset->vrm.springBone.colliders.size(), 8u);
	BOOST_CHECK_EQUAL(asset->vrm.springBone.colliderGroups.size(), 2u);
	BOOST_CHECK_EQUAL(asset->vrm.springBone.springs.size(), 9u);
	BOOST_REQUIRE(!asset->vrm.springBone.springs.empty());
	BOOST_CHECK_EQUAL(asset->vrm.springBone.springs[0].name, "TailHair");
	BOOST_CHECK_EQUAL(asset->vrm.springBone.springs[0].joints.size(), 7u);
	BOOST_CHECK_EQUAL(asset->vrm.springBone.springs[0].center, 3u);
	BOOST_REQUIRE(!asset->vrm.springBone.springs[0].colliderGroups.empty());
	BOOST_CHECK_EQUAL(asset->vrm.springBone.springs[0].colliderGroups[0], 0u);
	BOOST_CHECK(asset->vrm.springBone.colliders[1].shape == eos::assets::VrmColliderShape::Sphere);
	BOOST_CHECK_CLOSE(asset->vrm.springBone.colliders[1].radius, 0.113f, 0.01f);
	BOOST_CHECK(asset->vrm.springBone.colliders[0].shape == eos::assets::VrmColliderShape::Capsule);

	// VRMC_materials_mtoon and KHR_materials_emissive_strength mapping.
	BOOST_REQUIRE(!asset->materials.empty());
	const eos::assets::Material& hair = asset->materials[0];
	BOOST_REQUIRE(hair.mtoon.present);
	BOOST_CHECK(hair.mtoon.outlineWidthMode == eos::assets::OutlineWidthMode::WorldCoordinates);
	BOOST_CHECK_CLOSE(hair.mtoon.outlineWidthFactor, 0.0005f, 0.01f);
	BOOST_CHECK_CLOSE(hair.mtoon.shadeColorFactor.x, 0.301212043f, 0.01f);
	BOOST_CHECK_CLOSE(hair.mtoon.shadingToonyFactor, 0.95f, 0.01f);
	BOOST_CHECK_CLOSE(hair.mtoon.shadingShiftFactor, -0.05f, 0.01f);
	BOOST_CHECK_CLOSE(hair.mtoon.giEqualizationFactor, 0.9f, 0.01f);
	BOOST_CHECK_NE(hair.mtoon.shadeMultiplyTexture.texture, UINT32_MAX);
	BOOST_CHECK_NE(hair.mtoon.outlineWidthMultiplyTexture.texture, UINT32_MAX);
	BOOST_CHECK(hair.mtoon.outlineColorFactor.x == 0.0f);
	BOOST_CHECK_EQUAL(hair.baseColorSlot.texCoord, 0u);
	BOOST_CHECK(asset->materials[4].alphaMode == eos::assets::AlphaMode::Blend);
	BOOST_CHECK(!asset->materials[12].mtoon.present);
	BOOST_CHECK_CLOSE(asset->materials[7].emissive.y, 1.0f * 1.30411887f, 0.01f);
	BOOST_CHECK_CLOSE(asset->materials[6].mtoon.matcapFactor.x, 1.0f, 0.001f);
	BOOST_CHECK_NE(asset->materials[6].mtoon.matcapTexture.texture, UINT32_MAX);
	BOOST_CHECK_CLOSE(asset->materials[1].normalScale, 1.0f, 0.001f);
	BOOST_CHECK_NE(asset->materials[1].normalSlot.texture, UINT32_MAX);
	// Shade maps are sRGB colour textures; shift and outline masks stay linear.
	BOOST_REQUIRE(hair.mtoon.shadeMultiplyTexture.texture < asset->textures.size());
	BOOST_CHECK(asset->textures[hair.mtoon.shadeMultiplyTexture.texture].srgb);
	BOOST_REQUIRE(hair.mtoon.outlineWidthMultiplyTexture.texture < asset->textures.size());
	BOOST_CHECK(!asset->textures[hair.mtoon.outlineWidthMultiplyTexture.texture].srgb);
	BOOST_REQUIRE(asset->materials[2].mtoon.shadingShiftTexture.texture < asset->textures.size());
	BOOST_CHECK(!asset->textures[asset->materials[2].mtoon.shadingShiftTexture.texture].srgb);

	// Sparse morph targets and non-zero UV set storage on the head mesh.
	BOOST_REQUIRE_EQUAL(asset->meshes.size(), 21u);
	const eos::assets::Mesh& headMesh = asset->meshes[3];
	BOOST_CHECK_EQUAL(headMesh.morphTargets.size(), 43u);
	BOOST_CHECK_EQUAL(headMesh.uv1s.size(), headMesh.positions.size());
	bool hasSparseDelta = false;
	for (const eos::assets::MorphTarget& target : headMesh.morphTargets) {
		for (const eos::math::Vec3f& delta : target.positions)
			hasSparseDelta = hasSparseDelta || eos::math::length(delta) > 1.0e-4f;
	}
	BOOST_CHECK(hasSparseDelta);
}

BOOST_AUTO_TEST_CASE(loads_sparse_morph_texture_transform_and_uv_sets) {
	const std::string path = std::string(EOS_FIXTURE_DIR) + "/SparseTransform.gltf";
	auto asset = eos::assets::loadGltf(path);
	BOOST_REQUIRE(asset);
	BOOST_REQUIRE_EQUAL(asset->meshes.size(), 1u);
	const eos::assets::Mesh& mesh = asset->meshes[0];
	BOOST_REQUIRE_EQUAL(mesh.uvs.size(), 3u);
	BOOST_REQUIRE_EQUAL(mesh.uv1s.size(), 3u);
	BOOST_CHECK((mesh.uvs[1] == eos::math::Vec2f{1.0f, 0.0f}));
	BOOST_CHECK((mesh.uv1s[1] == eos::math::Vec2f{0.25f, 0.75f}));
	BOOST_REQUIRE_EQUAL(mesh.morphTargets.size(), 1u);
	BOOST_CHECK_SMALL(eos::math::length(mesh.morphTargets[0].positions[0]), 1.0e-6f);
	BOOST_CHECK_CLOSE(mesh.morphTargets[0].positions[1].x, 0.5f, 0.001f);
	BOOST_CHECK_CLOSE(mesh.morphTargets[0].positions[1].z, 0.25f, 0.001f);
	BOOST_CHECK_SMALL(eos::math::length(mesh.morphTargets[0].positions[2]), 1.0e-6f);

	BOOST_REQUIRE_EQUAL(asset->materials.size(), 1u);
	const eos::assets::Material& material = asset->materials[0];
	BOOST_CHECK_EQUAL(material.baseColorSlot.texCoord, 1u);
	BOOST_CHECK_CLOSE(material.baseColorSlot.transform.offset.x, 0.25f, 0.001f);
	BOOST_CHECK_CLOSE(material.baseColorSlot.transform.offset.y, 0.5f, 0.001f);
	BOOST_CHECK_CLOSE(material.baseColorSlot.transform.rotation, 0.5f, 0.001f);
	BOOST_CHECK_CLOSE(material.baseColorSlot.transform.scale.x, 2.0f, 0.001f);
	BOOST_CHECK_CLOSE(material.baseColorSlot.transform.scale.y, 3.0f, 0.001f);
	BOOST_CHECK_EQUAL(material.normalSlot.texCoord, 0u);
	BOOST_CHECK_CLOSE(material.normalSlot.transform.offset.x, 0.1f, 0.001f);
	BOOST_CHECK_CLOSE(material.normalSlot.transform.scale.y, 0.25f, 0.001f);
	BOOST_REQUIRE(material.mtoon.present);
	BOOST_CHECK(material.mtoon.transparentWithZWrite);
	BOOST_CHECK_EQUAL(material.mtoon.renderQueueOffsetNumber, -2);
	BOOST_CHECK(material.mtoon.outlineWidthMode == eos::assets::OutlineWidthMode::ScreenCoordinates);
	BOOST_CHECK_CLOSE(material.mtoon.outlineWidthFactor, 0.02f, 0.001f);
	BOOST_CHECK_CLOSE(material.mtoon.outlineLightingMixFactor, 0.25f, 0.001f);
	BOOST_CHECK_CLOSE(material.mtoon.shadingShiftTextureScale, 0.75f, 0.001f);
	BOOST_CHECK_CLOSE(material.mtoon.uvAnimationScrollXSpeedFactor, 0.25f, 0.001f);
	BOOST_CHECK_CLOSE(material.mtoon.uvAnimationScrollYSpeedFactor, -0.5f, 0.001f);
	BOOST_CHECK_CLOSE(material.mtoon.uvAnimationRotationSpeedFactor, 1.0f, 0.001f);
	BOOST_CHECK_EQUAL(material.mtoon.shadeMultiplyTexture.texCoord, 1u);
	BOOST_CHECK_CLOSE(material.mtoon.shadeMultiplyTexture.transform.offset.x, 0.3f, 0.001f);
	BOOST_CHECK_CLOSE(material.mtoon.shadeMultiplyTexture.transform.scale.y, 2.5f, 0.001f);
	BOOST_CHECK_EQUAL(material.mtoon.shadingShiftTexture.texCoord, 0u);
	BOOST_CHECK_EQUAL(material.mtoon.matcapTexture.texCoord, 1u);
}

BOOST_AUTO_TEST_CASE(rejects_invalid_vrm_extension_nodes) {
	const std::filesystem::path path = std::filesystem::temp_directory_path() / "eos_bad_vrm.gltf";
	{
		std::ofstream file(path, std::ios::binary);
		file << R"json({
  "asset": {"version": "2.0"},
  "extensionsUsed": ["VRMC_vrm"],
  "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
  "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0,0,0], "max": [1,1,0]}],
  "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}],
  "buffers": [{"uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "byteLength": 36}],
  "nodes": [{"mesh": 0}],
  "scenes": [{"nodes": [0]}],
  "scene": 0,
  "extensions": {"VRMC_vrm": {"specVersion": "1.0", "humanoid": {"humanBones": {"head": {"node": 7}}}}}
})json";
	}
	auto asset = eos::assets::loadGltf(path.string());
	BOOST_CHECK(!asset);
	if (!asset)
		BOOST_CHECK(asset.error().message.find("humanoid") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(loads_custom_vertex_attributes) {
	const std::filesystem::path path = std::filesystem::temp_directory_path() / "eos_custom_attributes.gltf";
	{
		std::ofstream file(path, std::ios::binary);
		file << R"json({
  "asset": {"version": "2.0"},
  "buffers": [{"uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AACAPwAAgD8AAAAAAACAPwAAgD8AAAAAAAAAAAAAgD8AAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AACAPwAAAAAAAAAAAACAPwAAAAAAAIA/AAAAAAAAgD8AAAAAAAAAAAAAgD8AAIA/AAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAABAAIAAAA=", "byteLength": 272}],
  "bufferViews": [
    {"buffer": 0, "byteOffset": 0, "byteLength": 36},
    {"buffer": 0, "byteOffset": 36, "byteLength": 36},
    {"buffer": 0, "byteOffset": 72, "byteLength": 48},
    {"buffer": 0, "byteOffset": 120, "byteLength": 24},
    {"buffer": 0, "byteOffset": 144, "byteLength": 48},
    {"buffer": 0, "byteOffset": 192, "byteLength": 36},
    {"buffer": 0, "byteOffset": 228, "byteLength": 36},
    {"buffer": 0, "byteOffset": 264, "byteLength": 6}
  ],
  "accessors": [
    {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
    {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"},
    {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC4"},
    {"bufferView": 3, "componentType": 5126, "count": 3, "type": "VEC2"},
    {"bufferView": 4, "componentType": 5126, "count": 3, "type": "VEC4"},
    {"bufferView": 5, "componentType": 5126, "count": 3, "type": "VEC3"},
    {"bufferView": 6, "componentType": 5126, "count": 3, "type": "VEC3"},
    {"bufferView": 7, "componentType": 5123, "count": 3, "type": "SCALAR"}
  ],
  "meshes": [{"primitives": [{
    "attributes": {
      "POSITION": 0, "NORMAL": 1, "TANGENT": 2, "TEXCOORD_0": 3,
      "COLOR_0": 4, "_FACE_NORMAL": 5, "_OUTLINE_NORMAL": 6
    },
    "indices": 7
  }]}],
  "nodes": [{"mesh": 0}],
  "scenes": [{"nodes": [0]}],
  "scene": 0
})json";
	}

	auto asset = eos::assets::loadGltf(path.string());
	BOOST_REQUIRE(asset);
	BOOST_REQUIRE_EQUAL(asset->meshes.size(), 1u);
	const eos::assets::Mesh& mesh = asset->meshes[0];
	BOOST_CHECK((mesh.normals[0] == eos::math::Vec3f{0.0f, 1.0f, 0.0f}));
	BOOST_CHECK((mesh.outlineNormals[0] == eos::math::Vec3f{0.0f, 0.0f, 1.0f}));
	BOOST_CHECK(mesh.authoredOutlineNormals);
	BOOST_CHECK((mesh.colors[0] == eos::math::Vec4f{1.0f, 0.0f, 0.0f, 1.0f}));
	// The authored tangent (1, 1, 0) is re-orthogonalized against the new normal.
	BOOST_CHECK_CLOSE(mesh.tangents[0].x, 1.0f, 0.001f);
	BOOST_CHECK_SMALL(mesh.tangents[0].y, 1.0e-4f);
	BOOST_CHECK_SMALL(mesh.tangents[0].z, 1.0e-4f);
}

BOOST_AUTO_TEST_CASE(loads_skins_joints_and_inverse_bind_matrices) {
	const std::filesystem::path directory = std::filesystem::temp_directory_path();
	const std::filesystem::path binPath = directory / "eos_skinned.bin";
	const std::filesystem::path gltfPath = directory / "eos_skinned.gltf";

	std::vector<uint8_t> binary;
	const auto append = [&](const void* data, size_t bytes) {
		const size_t offset = binary.size();
		const auto* bytesData = static_cast<const uint8_t*>(data);
		binary.insert(binary.end(), bytesData, bytesData + bytes);
		return offset;
	};
	const auto align4 = [&]() { binary.resize((binary.size() + 3) & ~size_t{3}); };

	const float positions[9] = {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.0f, 0.5f, 0.0f};
	const float normals[9] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f};
	const float uvs[6] = {0.0f, 1.0f, 1.0f, 1.0f, 0.5f, 0.0f};
	const uint16_t joints[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
	const float weights[12] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f};
	const uint16_t indices[3] = {0, 1, 2};
	// Inverts the joint's +1 Y translation, so world * inverse-bind is identity.
	const float inverseBind[16] = {
		1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 1.0f};

	const size_t positionOffset = append(positions, sizeof(positions));
	align4();
	const size_t normalOffset = append(normals, sizeof(normals));
	align4();
	const size_t uvOffset = append(uvs, sizeof(uvs));
	align4();
	const size_t jointOffset = append(joints, sizeof(joints));
	align4();
	const size_t weightOffset = append(weights, sizeof(weights));
	align4();
	const size_t indexOffset = append(indices, sizeof(indices));
	align4();
	const size_t inverseBindOffset = append(inverseBind, sizeof(inverseBind));
	align4();
	const float animationTimes[2] = {0.0f, 1.0f};
	const float animationTranslations[6] = {0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
	const size_t animationTimeOffset = append(animationTimes, sizeof(animationTimes));
	align4();
	const size_t animationTranslationOffset = append(animationTranslations, sizeof(animationTranslations));
	align4();
	const float cubicTranslations[18] = {
		99.0f,
		99.0f,
		99.0f,
		0.0f,
		1.0f,
		0.0f,
		88.0f,
		88.0f,
		88.0f,
		77.0f,
		77.0f,
		77.0f,
		0.0f,
		2.0f,
		0.0f,
		66.0f,
		66.0f,
		66.0f};
	const size_t animationCubicOffset = append(cubicTranslations, sizeof(cubicTranslations));
	align4();
	const float cubicWeights[12] = {9.0f, 9.0f, 0.0f, 0.0f, 8.0f, 8.0f, 7.0f, 7.0f, 1.0f, 1.0f, 6.0f, 6.0f};
	const size_t animationCubicWeightsOffset = append(cubicWeights, sizeof(cubicWeights));
	align4();

	{
		std::ofstream file(binPath, std::ios::binary);
		file.write(reinterpret_cast<const char*>(binary.data()), static_cast<std::streamsize>(binary.size()));
	}
	{
		const std::string json = R"json({
  "asset": {"version": "2.0"},
  "buffers": [{"uri": "eos_skinned.bin", "byteLength": )json" +
								 std::to_string(binary.size()) + R"json(}],
  "bufferViews": [
    {"buffer": 0, "byteOffset": )json" +
								 std::to_string(positionOffset) + R"json(, "byteLength": 36},
    {"buffer": 0, "byteOffset": )json" +
								 std::to_string(normalOffset) + R"json(, "byteLength": 36},
    {"buffer": 0, "byteOffset": )json" +
								 std::to_string(uvOffset) + R"json(, "byteLength": 24},
    {"buffer": 0, "byteOffset": )json" +
								 std::to_string(jointOffset) + R"json(, "byteLength": 24},
    {"buffer": 0, "byteOffset": )json" +
								 std::to_string(weightOffset) + R"json(, "byteLength": 48},
    {"buffer": 0, "byteOffset": )json" +
								 std::to_string(indexOffset) + R"json(, "byteLength": 6},
    {"buffer": 0, "byteOffset": )json" +
								 std::to_string(inverseBindOffset) + R"json(, "byteLength": 64},
    {"buffer": 0, "byteOffset": )json" +
								 std::to_string(animationTimeOffset) + R"json(, "byteLength": 8},
    {"buffer": 0, "byteOffset": )json" +
								 std::to_string(animationTranslationOffset) + R"json(, "byteLength": 24},
    {"buffer": 0, "byteOffset": )json" +
								 std::to_string(animationCubicOffset) + R"json(, "byteLength": 72},
    {"buffer": 0, "byteOffset": )json" +
								 std::to_string(animationCubicWeightsOffset) + R"json(, "byteLength": 48}
  ],
  "accessors": [
    {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
    {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"},
    {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC2"},
    {"bufferView": 3, "componentType": 5123, "count": 3, "type": "VEC4"},
    {"bufferView": 4, "componentType": 5126, "count": 3, "type": "VEC4"},
    {"bufferView": 5, "componentType": 5123, "count": 3, "type": "SCALAR"},
    {"bufferView": 6, "componentType": 5126, "count": 1, "type": "MAT4"},
    {"bufferView": 7, "componentType": 5126, "count": 2, "type": "SCALAR"},
    {"bufferView": 8, "componentType": 5126, "count": 2, "type": "VEC3"},
    {"bufferView": 9, "componentType": 5126, "count": 6, "type": "VEC3"},
    {"bufferView": 10, "componentType": 5126, "count": 12, "type": "SCALAR"}
  ],
  "animations": [{
    "name": "move",
    "samplers": [{"input": 7, "output": 8, "interpolation": "LINEAR"}],
    "channels": [{"sampler": 0, "target": {"node": 1, "path": "translation"}}]
  }, {
    "name": "cubic",
    "samplers": [{"input": 7, "output": 9, "interpolation": "CUBICSPLINE"}],
    "channels": [{"sampler": 0, "target": {"node": 1, "path": "translation"}}]
  }, {
    "name": "cubicWeights",
    "samplers": [{"input": 7, "output": 10, "interpolation": "CUBICSPLINE"}],
    "channels": [{"sampler": 0, "target": {"node": 1, "path": "weights"}}]
  }],
  "meshes": [{"primitives": [{
    "attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2, "JOINTS_0": 3, "WEIGHTS_0": 4},
    "indices": 5,
    "targets": [{"POSITION": 0}, {"POSITION": 0}]
  }]}],
  "skins": [{"joints": [0], "inverseBindMatrices": 6}],
  "nodes": [
    {"name": "joint", "translation": [0.0, 1.0, 0.0]},
    {"name": "skin", "mesh": 0, "skin": 0}
  ],
  "scenes": [{"nodes": [0, 1]}],
  "scene": 0
})json";
		std::ofstream file(gltfPath, std::ios::binary);
		file << json;
	}

	auto asset = eos::assets::loadGltf(gltfPath.string());
	BOOST_REQUIRE(asset);
	BOOST_REQUIRE_EQUAL(asset->nodeHierarchy.size(), 2u);
	BOOST_CHECK_EQUAL(asset->nodeHierarchy[0].name, "joint");
	BOOST_CHECK_CLOSE(asset->nodeHierarchy[0].world(3, 1), 1.0f, 0.001f);
	BOOST_REQUIRE_EQUAL(asset->skins.size(), 1u);
	BOOST_REQUIRE_EQUAL(asset->skins[0].joints.size(), 1u);
	BOOST_CHECK_EQUAL(asset->skins[0].joints[0], 0u);
	BOOST_REQUIRE_EQUAL(asset->skins[0].inverseBindMatrices.size(), 1u);
	BOOST_CHECK_CLOSE(asset->skins[0].inverseBindMatrices[0](0, 0), 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(asset->skins[0].inverseBindMatrices[0](3, 1), -1.0f, 0.001f);
	const eos::math::Mat4f palette = asset->nodeHierarchy[0].world * asset->skins[0].inverseBindMatrices[0];
	BOOST_CHECK((palette.data == eos::math::Mat4f::identity().data));

	BOOST_REQUIRE_EQUAL(asset->meshes.size(), 1u);
	const eos::assets::Mesh& mesh = asset->meshes[0];
	BOOST_REQUIRE_EQUAL(mesh.joints.size(), 3u);
	BOOST_REQUIRE_EQUAL(mesh.weights.size(), 3u);
	BOOST_CHECK_EQUAL(mesh.joints[0][0], 0u);
	BOOST_CHECK_EQUAL(mesh.weights[0][0], 65535u);
	BOOST_CHECK_EQUAL(mesh.weights[0][1], 0u);

	BOOST_REQUIRE_EQUAL(asset->animations.size(), 3u);
	BOOST_REQUIRE_EQUAL(asset->animations[0].samplers.size(), 1u);
	BOOST_CHECK_CLOSE(asset->animations[0].samplers[0].times[1], 1.0f, 0.001f);
	BOOST_REQUIRE_EQUAL(asset->animations[0].channels.size(), 1u);
	BOOST_CHECK(asset->animations[0].channels[0].path == eos::assets::AnimationPath::Translation);
	BOOST_CHECK_EQUAL(asset->animations[0].channels[0].node, 1u);
	BOOST_REQUIRE_EQUAL(asset->animations[1].samplers[0].values.size(), 6u);
	BOOST_CHECK(asset->animations[1].samplers[0].interpolation == eos::assets::AnimationInterpolation::Linear);
	BOOST_CHECK_CLOSE(asset->animations[1].samplers[0].values[1], 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(asset->animations[1].samplers[0].values[4], 2.0f, 0.001f);
	BOOST_CHECK_EQUAL(asset->animations[2].samplers[0].weightCount, 2u);
	BOOST_CHECK_EQUAL(asset->animations[2].samplers[0].values.size(), 4u);
	BOOST_CHECK_CLOSE(asset->animations[2].samplers[0].values[1], 0.0f, 0.001f);
	BOOST_CHECK_CLOSE(asset->animations[2].samplers[0].values[3], 1.0f, 0.001f);

	BOOST_REQUIRE_EQUAL(asset->nodes.size(), 1u);
	BOOST_CHECK_EQUAL(asset->nodes[0].skin, 0u);
	BOOST_CHECK((asset->nodes[0].transform.data == eos::math::Mat4f::identity().data));

	eos::assets::GltfLoadOptions options;
	options.faceNormalProvider =
		[](void*, const eos::assets::FaceNormalInput& input) -> eos::Result<std::vector<eos::math::Vec3f>> {
		return std::vector<eos::math::Vec3f>(input.positions.size(), {1.0f, 0.0f, 0.0f});
	};
	auto edited = eos::assets::loadGltf(gltfPath.string(), options);
	BOOST_REQUIRE(edited);
	BOOST_REQUIRE_EQUAL(edited->meshes.size(), 1u);
	BOOST_CHECK((edited->meshes[0].normals[0] == eos::math::Vec3f{1.0f, 0.0f, 0.0f}));
	BOOST_CHECK(edited->meshes[0].hasNormals);

	std::filesystem::remove(gltfPath);
	std::filesystem::remove(binPath);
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
		for (const eos::math::Vec4f& tangent : mesh.tangents) {
			if (eos::math::length(tangent.xyz()) > 1.0e-4f) {
				found = true;
				break;
			}
		}
		if (found)
			break;
	}
	BOOST_CHECK(found);
}

BOOST_AUTO_TEST_CASE(rejects_unsupported_texture_uv_sets) {
	const std::filesystem::path path = std::filesystem::temp_directory_path() / "eos_bad_texcoord.gltf";
	{
		std::ofstream file(path, std::ios::binary);
		file << R"json({
  "asset": {"version": "2.0"},
  "images": [{"uri": "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAFgwJ/lK3V5QAAAABJRU5ErkJggg=="}],
  "textures": [{"source": 0}],
  "materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0, "texCoord": 2}}}]
})json";
	}
	auto asset = eos::assets::loadGltf(path.string());
	BOOST_CHECK(!asset);
	if (!asset)
		BOOST_CHECK(asset.error().message.find("TEXCOORD_") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(vrm_queue_offset_clamps_to_alpha_mode_ranges) {
	using eos::assets::AlphaMode;
	BOOST_CHECK_EQUAL(eos::scene::vrmQueueOffset(AlphaMode::Opaque, false, 5), 0);
	BOOST_CHECK_EQUAL(eos::scene::vrmQueueOffset(AlphaMode::Mask, true, -5), 0);
	BOOST_CHECK_EQUAL(eos::scene::vrmQueueOffset(AlphaMode::Blend, false, -4), -4);
	BOOST_CHECK_EQUAL(eos::scene::vrmQueueOffset(AlphaMode::Blend, false, 3), 0);
	BOOST_CHECK_EQUAL(eos::scene::vrmQueueOffset(AlphaMode::Blend, false, -20), -9);
	BOOST_CHECK_EQUAL(eos::scene::vrmQueueOffset(AlphaMode::Blend, true, 4), 4);
	BOOST_CHECK_EQUAL(eos::scene::vrmQueueOffset(AlphaMode::Blend, true, -3), 0);
	BOOST_CHECK_EQUAL(eos::scene::vrmQueueOffset(AlphaMode::Blend, true, 40), 9);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
