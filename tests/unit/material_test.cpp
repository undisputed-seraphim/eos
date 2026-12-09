#include <boost/test/unit_test.hpp>

#include <string>
#include <string_view>

#include "eos/core/math.h"
#include "eos/material/package.h"

namespace {

constexpr std::string_view kMaterialJson = R"json({
  "formatVersion": "1.0.0",
  "name": "test",
  "materials": [
    {
      "name": "test",
      "renderState": {
        "queue": 2000,
        "cull": 1,
        "depthTest": true,
        "depthWrite": true,
        "models": 2
      },
      "variants": [
        {
          "key": 0,
          "vertexEntry": "vsMain",
          "fragmentEntry": "fsMain",
          "vertexWgsl": "@vertex fn vsMain() {}",
          "fragmentWgsl": "@fragment fn fsMain() {}"
        }
      ],
      "bindings": [
        {"group": 2, "binding": 0, "kind": "uniformBuffer", "minBindingSize": 16, "visibility": 2},
        {"group": 2, "binding": 1, "kind": "texture", "visibility": 2},
        {"group": 2, "binding": 2, "kind": "sampler", "visibility": 2}
      ],
      "parameters": [{"name": "baseColor", "offset": 0, "size": 16}],
      "overrides": []
    }
  ]
})json";

BOOST_AUTO_TEST_SUITE(material_suite)

BOOST_AUTO_TEST_CASE(parses_library) {
	auto library = eos::material::Library::fromJson(kMaterialJson);
	BOOST_REQUIRE(library);
	const eos::material::MaterialDesc* material = library->find("test");
	BOOST_REQUIRE(material != nullptr);
	BOOST_CHECK_EQUAL(material->variants.size(), 1u);
	BOOST_CHECK_EQUAL(material->bindings.size(), 3u);
	BOOST_REQUIRE_EQUAL(material->parameters.size(), 1u);
	BOOST_CHECK_EQUAL(material->parameters[0].name, "baseColor");
	BOOST_CHECK_EQUAL(material->parameters[0].offset, 0u);
	BOOST_CHECK_EQUAL(material->parameters[0].size, 16u);
	BOOST_CHECK(material->findVariant(0) != nullptr);
	BOOST_CHECK(material->findVariant(1) == nullptr);
}

BOOST_AUTO_TEST_CASE(format_version_major) {
	const auto withVersion = [](std::string_view version) {
		return std::string("{\"formatVersion\":\"") + std::string(version) + "\",\"materials\":[]}";
	};

	BOOST_CHECK(eos::material::Library::fromJson(withVersion("1.0.0")));
	BOOST_CHECK(eos::material::Library::fromJson(withVersion("1.4.2")));
	BOOST_CHECK(eos::material::Library::fromJson(withVersion("1.0.0-rc.1")));
	BOOST_CHECK(!eos::material::Library::fromJson(withVersion("2.0.0")));
	BOOST_CHECK(!eos::material::Library::fromJson(withVersion("10.0.0")));
	BOOST_CHECK(!eos::material::Library::fromJson(withVersion("1")));
	BOOST_CHECK(!eos::material::Library::fromJson(withVersion("1.0")));
	BOOST_CHECK(!eos::material::Library::fromJson(withVersion("1abc")));
	BOOST_CHECK(!eos::material::Library::fromJson(withVersion("1.0.0.0")));
}

BOOST_AUTO_TEST_CASE(parses_string_enums_and_binding_types) {
	constexpr std::string_view json = R"json({
  "formatVersion": "1.1.0",
  "materials": [
    {
      "name": "typed",
      "renderState": {"queue": 2000, "cull": "front"},
      "variants": [],
      "bindings": [
        {"group": 2, "binding": 0, "kind": "uniformBuffer", "minBindingSize": 16, "visibility": 3},
        {"group": 2, "binding": 1, "kind": "texture", "sampleType": "uint", "viewDimension": "cube", "visibility": 2},
        {"group": 2, "binding": 2, "kind": "sampler", "samplerType": "comparison", "visibility": 2},
        {"group": 3, "binding": 0, "kind": "storageBuffer", "readOnly": false, "visibility": 1}
      ],
      "parameters": [],
      "overrides": [{"name": "kGain", "id": 0, "stage": "vertex"}]
    }
  ]
})json";

	auto library = eos::material::Library::fromJson(json);
	BOOST_REQUIRE(library);
	const eos::material::MaterialDesc* material = library->find("typed");
	BOOST_REQUIRE(material != nullptr);
	BOOST_CHECK(material->renderState.cull == wgpu::CullMode::Front);
	BOOST_REQUIRE_EQUAL(material->bindings.size(), 4u);
	BOOST_CHECK(material->bindings[1].sampleType == wgpu::TextureSampleType::Uint);
	BOOST_CHECK(material->bindings[1].viewDimension == wgpu::TextureViewDimension::Cube);
	BOOST_CHECK(material->bindings[2].samplerType == wgpu::SamplerBindingType::Comparison);
	BOOST_CHECK(!material->bindings[3].readOnly);
	BOOST_REQUIRE_EQUAL(material->overrides.size(), 1u);
	BOOST_CHECK_EQUAL(material->overrides[0].stage, "vertex");
}

BOOST_AUTO_TEST_CASE(shared_layouts_must_match) {
	const auto makeBindings = [] {
		std::vector<eos::material::BindingDesc> bindings;
		const auto add = [&](uint32_t group, uint32_t binding, eos::material::BindingKind kind) {
			eos::material::BindingDesc desc;
			desc.group = group;
			desc.binding = binding;
			desc.kind = kind;
			desc.visibility = 3;
			desc.minBindingSize = kind == eos::material::BindingKind::UniformBuffer ? 16 : 0;
			bindings.push_back(desc);
		};
		add(0, 0, eos::material::BindingKind::UniformBuffer);
		add(2, 0, eos::material::BindingKind::UniformBuffer);
		add(2, 1, eos::material::BindingKind::Texture);
		add(2, 2, eos::material::BindingKind::Sampler);
		add(3, 0, eos::material::BindingKind::StorageBuffer);
		return bindings;
	};

	eos::material::MaterialDesc material;
	material.name = "material";
	material.bindings = makeBindings();
	eos::material::MaterialDesc prepass;
	prepass.name = "prepass";
	prepass.bindings = makeBindings();

	BOOST_CHECK(eos::material::validateSharedLayouts(material, prepass));

	eos::material::BindingDesc extra;
	extra.group = 2;
	extra.binding = 3;
	extra.kind = eos::material::BindingKind::Texture;
	extra.visibility = 3;
	prepass.bindings.push_back(extra);
	BOOST_CHECK(!eos::material::validateSharedLayouts(material, prepass));

	prepass.bindings = makeBindings();
	prepass.bindings[0].visibility = 1;
	BOOST_CHECK(!eos::material::validateSharedLayouts(material, prepass));
}

BOOST_AUTO_TEST_CASE(parameter_block) {
	auto library = eos::material::Library::fromJson(kMaterialJson);
	BOOST_REQUIRE(library);
	const eos::material::MaterialDesc* material = library->find("test");
	BOOST_REQUIRE(material != nullptr);

	eos::material::ParameterBlock block(*material);
	BOOST_CHECK_EQUAL(block.bytes().size(), 16u);
	const eos::math::Vec4f color{0.5f, 0.25f, 0.125f, 1.0f};
	BOOST_CHECK(block.set("baseColor", color));
	BOOST_CHECK(!block.set("missing", color));
	BOOST_CHECK_EQUAL(block.bytes().size(), 16u);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
