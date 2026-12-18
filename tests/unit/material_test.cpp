#include <boost/test/unit_test.hpp>

#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "eos/core/math.h"
#include "eos/material/package.h"
#include "eos/render/engine_layouts.h"
#include "eos/render/renderer.h"

namespace {

constexpr std::string_view kMaterialJson = R"json({
  "name": "test_pack",
  "materials": [
    {
      "name": "test",
      "shadow": {"cast": false, "receive": true, "self": false},
      "bindings": [
        {"name": "params", "group": 2, "binding": 0, "kind": "uniformBuffer", "minBindingSize": 16, "visibility": 3},
        {"name": "albedoTex", "group": 2, "binding": 1, "kind": "texture", "visibility": 2, "semantic": "white"},
        {"name": "albedoSampler", "group": 2, "binding": 2, "kind": "sampler", "visibility": 2}
      ],
      "parameters": [
        {"name": "baseColor", "offset": 0, "size": 16, "type": "vec4", "default": [0.1, 0.2, 0.3, 1.0]}
      ],
      "overrides": [],
      "passes": [
        {
          "name": "main",
          "kind": "forward",
          "renderState": {
            "queue": 2000,
            "priority": 2,
            "cull": "front",
            "depthTest": true,
            "depthWrite": false,
            "blend": "alpha",
            "stencil": {
              "readMask": 255,
              "writeMask": 1,
              "reference": 2,
              "front": {
                "compare": "equal",
                "failOp": "keep",
                "depthFailOp": "zero",
                "passOp": "replace"
              }
            }
          },
          "variants": [
            {
              "key": 0,
              "vertexEntry": "vsMain",
              "fragmentEntry": "fsMain",
              "vertexWgsl": "@vertex fn vsMain() {}",
              "fragmentWgsl": "@fragment fn fsMain() {}"
            }
          ]
        },
        {
          "name": "prepass",
          "kind": "prepass",
          "renderState": {"cull": "none", "depthWrite": false},
          "variants": [
            {
              "key": 0,
              "vertexEntry": "vsPrepass",
              "fragmentEntry": "fsPrepass",
              "vertexWgsl": "@vertex fn vsPrepass() {}",
              "fragmentWgsl": "@fragment fn fsPrepass() {}"
            }
          ]
        }
      ]
    }
  ]
})json";

constexpr std::string_view kTypedJson = R"json({
  "name": "typed_pack",
  "materials": [
    {
      "name": "typed",
      "bindings": [
        {"name": "params", "group": 2, "binding": 0, "kind": "uniformBuffer", "minBindingSize": 16, "visibility": 3},
        {"name": "typedTex", "group": 2, "binding": 1, "kind": "texture", "sampleType": "uint", "viewDimension": "cube", "visibility": 2},
        {"name": "typedSampler", "group": 2, "binding": 2, "kind": "sampler", "samplerType": "comparison", "visibility": 2},
        {"name": "objects", "group": 3, "binding": 0, "kind": "storageBuffer", "readOnly": false, "visibility": 1}
      ],
      "parameters": [],
      "overrides": [{"name": "kGain", "id": 0, "stage": "vertex"}],
      "passes": [
        {
          "name": "main",
          "kind": "forward",
          "variants": [
            {
              "key": 0,
              "vertexEntry": "vsMain",
              "fragmentEntry": "fsMain",
              "vertexWgsl": "@vertex fn vsMain() {}",
              "fragmentWgsl": "@fragment fn fsMain() {}"
            }
          ]
        }
      ]
    }
  ]
})json";

BOOST_AUTO_TEST_SUITE(material_suite)

BOOST_AUTO_TEST_CASE(parses_library_and_passes) {
	auto library = eos::material::Library::fromJson(kMaterialJson);
	BOOST_REQUIRE(library);
	BOOST_CHECK_EQUAL(library->name(), "test_pack");

	const eos::material::MaterialDesc* material = library->find("test");
	BOOST_REQUIRE(material != nullptr);
	BOOST_CHECK_EQUAL(material->passes.size(), 2u);
	BOOST_CHECK(material->findForwardPass() != nullptr);
	BOOST_CHECK(material->findPass(eos::material::PassKind::Prepass) != nullptr);
	BOOST_CHECK(material->findPass("prepass") != nullptr);
	BOOST_CHECK(material->findPass("missing") == nullptr);

	const eos::material::PassDesc* forward = material->findForwardPass();
	BOOST_REQUIRE(forward != nullptr);
	BOOST_CHECK_EQUAL(forward->variants.size(), 1u);
	BOOST_REQUIRE(forward->findVariant(0) != nullptr);
	BOOST_CHECK(forward->findVariant(1) == nullptr);
	BOOST_REQUIRE(!material->bindings.empty());
	BOOST_CHECK_EQUAL(material->bindings[1].semantic, std::string("white"));
}

BOOST_AUTO_TEST_CASE(parses_render_state) {
	auto library = eos::material::Library::fromJson(kMaterialJson);
	BOOST_REQUIRE(library);
	const eos::material::MaterialDesc* material = library->find("test");
	BOOST_REQUIRE(material != nullptr);
	const eos::material::PassDesc* forward = material->findForwardPass();
	BOOST_REQUIRE(forward != nullptr);

	const eos::material::RenderState& state = forward->renderState;
	BOOST_CHECK_EQUAL(state.queue, 2000u);
	BOOST_CHECK_EQUAL(state.priority, 2u);
	BOOST_CHECK(state.cull == wgpu::CullMode::Front);
	BOOST_CHECK(state.depthTest);
	BOOST_CHECK(!state.depthWrite);
	BOOST_CHECK(state.blend == eos::material::BlendMode::Alpha);
	BOOST_CHECK(!material->shadow.cast);
	BOOST_CHECK(material->shadow.receive);
	BOOST_CHECK(!material->shadow.self);
	BOOST_CHECK_EQUAL(state.stencil.readMask, 255u);
	BOOST_CHECK_EQUAL(state.stencil.writeMask, 1u);
	BOOST_CHECK_EQUAL(state.stencil.reference, 2u);
	BOOST_CHECK(state.stencil.front.compare == wgpu::CompareFunction::Equal);
	BOOST_CHECK(state.stencil.front.failOp == wgpu::StencilOperation::Keep);
	BOOST_CHECK(state.stencil.front.depthFailOp == wgpu::StencilOperation::Zero);
	BOOST_CHECK(state.stencil.front.passOp == wgpu::StencilOperation::Replace);
	BOOST_CHECK(state.stencil.back.compare == wgpu::CompareFunction::Always);

	const eos::material::PassDesc* prepass = material->findPass(eos::material::PassKind::Prepass);
	BOOST_REQUIRE(prepass != nullptr);
	BOOST_CHECK(prepass->renderState.cull == wgpu::CullMode::None);
	BOOST_CHECK(!prepass->renderState.depthWrite);
}

BOOST_AUTO_TEST_CASE(parses_without_version_and_ignores_unknown_fields) {
	constexpr std::string_view json = R"json({
  "name": "unversioned",
  "unknownTopLevel": 42,
  "materials": [
    {
      "name": "unversioned",
      "unknownMaterialField": true,
      "bindings": [],
      "parameters": [],
      "overrides": [],
      "passes": [
        {
          "name": "main",
          "kind": "forward",
          "unknownPassField": "ignored",
          "variants": [
            {
              "key": 0,
              "vertexEntry": "vsMain",
              "fragmentEntry": "fsMain",
              "vertexWgsl": "@vertex fn vsMain() {}",
              "fragmentWgsl": "@fragment fn fsMain() {}"
            }
          ]
        }
      ]
    }
  ]
})json";

	auto library = eos::material::Library::fromJson(json);
	BOOST_REQUIRE(library);
	BOOST_CHECK_EQUAL(library->name(), "unversioned");
	BOOST_REQUIRE(library->find("unversioned") != nullptr);
}

BOOST_AUTO_TEST_CASE(parses_multiple_materials_in_one_pack) {
	constexpr std::string_view json = R"json({
  "name": "multi",
  "materials": [
    {
      "name": "alpha",
      "bindings": [],
      "parameters": [],
      "overrides": [],
      "passes": [{
        "name": "main",
        "kind": "forward",
        "variants": [{
          "key": 0,
          "vertexEntry": "vsMain",
          "fragmentEntry": "fsMain",
          "vertexWgsl": "@vertex fn vsMain() {}",
          "fragmentWgsl": "@fragment fn fsMain() {}"
        }]
      }]
    },
    {
      "name": "depth_only",
      "declaredFeatureMask": 12,
      "bindings": [],
      "parameters": [],
      "overrides": [],
      "passes": [{
        "name": "prepass",
        "kind": "prepass",
        "variantMask": 12,
        "variants": [{
          "key": 12,
          "vertexEntry": "vsPrepass",
          "fragmentEntry": "fsPrepass",
          "vertexWgsl": "@vertex fn vsPrepass() {}",
          "fragmentWgsl": "@fragment fn fsPrepass() {}"
        }]
      }]
    }
  ]
})json";

	auto library = eos::material::Library::fromJson(json);
	BOOST_REQUIRE(library);
	BOOST_CHECK_EQUAL(library->name(), std::string_view("multi"));
	BOOST_REQUIRE_EQUAL(library->materials().size(), 2u);

	const eos::material::MaterialDesc* alpha = library->find("alpha");
	BOOST_REQUIRE(alpha != nullptr);
	BOOST_CHECK(alpha->findForwardPass() != nullptr);
	BOOST_CHECK(alpha->findPass(eos::material::PassKind::Prepass) == nullptr);

	const eos::material::MaterialDesc* depthOnly = library->find("depth_only");
	BOOST_REQUIRE(depthOnly != nullptr);
	BOOST_CHECK(depthOnly->findForwardPass() == nullptr);
	BOOST_REQUIRE(depthOnly->findPass(eos::material::PassKind::Prepass) != nullptr);
	BOOST_REQUIRE(depthOnly->findPass("prepass") != nullptr);
	BOOST_CHECK_EQUAL(depthOnly->findPass("prepass")->variants.size(), 1u);
	BOOST_CHECK(depthOnly->findPass("prepass")->findVariant(12) != nullptr);
}

BOOST_AUTO_TEST_CASE(defaults_and_missing_pass_kind) {
	constexpr std::string_view json = R"json({
  "materials": [{
    "name": "defaults",
    "passes": [{
      "name": "odd",
      "variants": [{
        "key": 0,
        "vertexEntry": "vsMain",
        "fragmentEntry": "fsMain",
        "vertexWgsl": "@vertex fn vsMain() {}",
        "fragmentWgsl": "@fragment fn fsMain() {}"
      }]
    }]
  }]
})json";

	auto library = eos::material::Library::fromJson(json);
	BOOST_REQUIRE(library);
	// The root name is optional and falls back to the first material.
	BOOST_CHECK_EQUAL(library->name(), std::string_view("defaults"));

	const eos::material::MaterialDesc* material = library->find("defaults");
	BOOST_REQUIRE(material != nullptr);
	const eos::material::PassDesc* pass = material->findPass("odd");
	BOOST_REQUIRE(pass != nullptr);
	BOOST_CHECK(pass->kind == eos::material::PassKind::Forward);
	BOOST_CHECK(material->findForwardPass() != nullptr);
	BOOST_CHECK_EQUAL(pass->renderState.queue, 2000u);
	BOOST_CHECK_EQUAL(pass->renderState.priority, 0u);
	BOOST_CHECK(pass->renderState.cull == wgpu::CullMode::Back);
	BOOST_CHECK(pass->renderState.depthTest);
	BOOST_CHECK(pass->renderState.depthWrite);
	BOOST_CHECK(pass->renderState.blend == eos::material::BlendMode::Opaque);
	BOOST_CHECK(material->shadow.cast);
	BOOST_CHECK(material->shadow.receive);
	BOOST_CHECK(material->shadow.self);
	BOOST_CHECK_EQUAL(pass->renderState.stencil.readMask, 0xFFu);
	BOOST_CHECK_EQUAL(pass->renderState.stencil.writeMask, 0xFFu);
	BOOST_CHECK_EQUAL(pass->renderState.stencil.reference, 0u);
}

[[nodiscard]] std::string materialWithRenderState(std::string_view renderState) {
	return std::string(
			   R"json({"materials":[{"name":"m","bindings":[],"parameters":[],"overrides":[],"passes":[{"name":"main","kind":"forward","renderState":)json") +
		   std::string(renderState) +
		   R"json(,"variants":[{"key":0,"vertexEntry":"vsMain","fragmentEntry":"fsMain","vertexWgsl":"@vertex fn vsMain() {}","fragmentWgsl":"@fragment fn fsMain() {}"}]}]}]})json";
}

BOOST_AUTO_TEST_CASE(rejects_unknown_enum_values) {
	BOOST_CHECK(!eos::material::Library::fromJson(materialWithRenderState(R"({"blend":"alpah"})")));
	BOOST_CHECK(!eos::material::Library::fromJson(materialWithRenderState(R"({"cull":"frnt"})")));
	BOOST_CHECK(
		!eos::material::Library::fromJson(materialWithRenderState(R"({"stencil":{"front":{"compare":"nope"}}})")));
	BOOST_CHECK(
		!eos::material::Library::fromJson(materialWithRenderState(R"({"stencil":{"front":{"passOp":"nope"}}})")));

	constexpr std::string_view unknownPassKind = R"json({
  "materials": [{
    "name": "m",
    "passes": [{
      "name": "main",
      "kind": "somethin",
      "variants": [{
        "key": 0,
        "vertexEntry": "vsMain",
        "fragmentEntry": "fsMain",
        "vertexWgsl": "@vertex fn vsMain() {}",
        "fragmentWgsl": "@fragment fn fsMain() {}"
      }]
    }]
  }]
})json";
	BOOST_CHECK(!eos::material::Library::fromJson(unknownPassKind));

	constexpr std::string_view unknownBindingKind = R"json({
  "materials": [{
    "name": "m",
    "bindings": [{"name": "params", "group": 2, "binding": 0, "kind": "uniformBuffr"}],
    "passes": [{
      "name": "main",
      "kind": "forward",
      "variants": [{
        "key": 0,
        "vertexEntry": "vsMain",
        "fragmentEntry": "fsMain",
        "vertexWgsl": "@vertex fn vsMain() {}",
        "fragmentWgsl": "@fragment fn fsMain() {}"
      }]
    }]
  }]
})json";
	BOOST_CHECK(!eos::material::Library::fromJson(unknownBindingKind));
}

BOOST_AUTO_TEST_CASE(rejects_duplicate_pass_and_variant_keys) {
	constexpr std::string_view duplicatePassKind = R"json({
  "materials": [{
    "name": "m",
    "passes": [
      {"name": "a", "kind": "forward", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]},
      {"name": "b", "kind": "forward", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]}
    ]
  }]
})json";
	BOOST_CHECK(!eos::material::Library::fromJson(duplicatePassKind));

	constexpr std::string_view duplicateVariantKey = R"json({
  "materials": [{
    "name": "m",
    "passes": [{
      "name": "main",
      "kind": "forward",
      "variants": [
        {"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""},
        {"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}
      ]
    }]
  }]
})json";
	BOOST_CHECK(!eos::material::Library::fromJson(duplicateVariantKey));
}

BOOST_AUTO_TEST_CASE(rejects_duplicate_binding_slots_and_material_names) {
	constexpr std::string_view duplicateBinding = R"json({
  "materials": [{
    "name": "m",
    "bindings": [
      {"name": "a", "group": 2, "binding": 0, "kind": "uniformBuffer"},
      {"name": "b", "group": 2, "binding": 0, "kind": "uniformBuffer"}
    ],
    "passes": [{
      "name": "main",
      "kind": "forward",
      "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]
    }]
  }]
})json";
	BOOST_CHECK(!eos::material::Library::fromJson(duplicateBinding));

	constexpr std::string_view duplicateMaterial = R"json({
  "materials": [
    {"name": "m", "passes": [{"name": "main", "kind": "forward", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]}]},
    {"name": "m", "passes": [{"name": "main", "kind": "forward", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]}]}
  ]
})json";
	BOOST_CHECK(!eos::material::Library::fromJson(duplicateMaterial));
}

BOOST_AUTO_TEST_CASE(rejects_missing_or_empty_passes) {
	constexpr std::string_view noPasses = R"json({
  "materials": [{"name": "broken", "bindings": [], "parameters": [], "overrides": []}]
})json";
	BOOST_CHECK(!eos::material::Library::fromJson(noPasses));

	constexpr std::string_view noVariants = R"json({
  "materials": [{
    "name": "broken",
    "bindings": [],
    "parameters": [],
    "overrides": [],
    "passes": [{"name": "main", "kind": "forward", "variants": []}]
  }]
})json";
	BOOST_CHECK(!eos::material::Library::fromJson(noVariants));
}

BOOST_AUTO_TEST_CASE(rejects_unnamed_group_two_bindings) {
	constexpr std::string_view json = R"json({
  "materials": [{
    "name": "broken",
    "bindings": [{"group": 2, "binding": 1, "kind": "texture", "visibility": 2}],
    "parameters": [],
    "overrides": [],
    "passes": [{
      "name": "main",
      "kind": "forward",
      "variants": [{
        "key": 0,
        "vertexEntry": "vsMain",
        "fragmentEntry": "fsMain",
        "vertexWgsl": "@vertex fn vsMain() {}",
        "fragmentWgsl": "@fragment fn fsMain() {}"
      }]
    }]
  }]
})json";
	BOOST_CHECK(!eos::material::Library::fromJson(json));
}

BOOST_AUTO_TEST_CASE(parses_string_enums_and_binding_types) {
	auto library = eos::material::Library::fromJson(kTypedJson);
	BOOST_REQUIRE(library);
	const eos::material::MaterialDesc* material = library->find("typed");
	BOOST_REQUIRE(material != nullptr);
	BOOST_REQUIRE_EQUAL(material->bindings.size(), 4u);
	BOOST_CHECK_EQUAL(material->bindings[1].name, "typedTex");
	BOOST_CHECK(material->bindings[1].sampleType == wgpu::TextureSampleType::Uint);
	BOOST_CHECK(material->bindings[1].viewDimension == wgpu::TextureViewDimension::Cube);
	BOOST_CHECK(material->bindings[2].samplerType == wgpu::SamplerBindingType::Comparison);
	BOOST_CHECK(!material->bindings[3].readOnly);
	BOOST_REQUIRE_EQUAL(material->overrides.size(), 1u);
	BOOST_CHECK_EQUAL(material->overrides[0].stage, "vertex");
}

BOOST_AUTO_TEST_CASE(validates_engine_bindings_as_a_subset) {
	eos::material::MaterialDesc material;
	material.name = "material";

	const auto add = [&](uint32_t group, uint32_t binding, eos::material::BindingKind kind, bool readOnly = true) {
		eos::material::BindingDesc desc;
		desc.name = "binding" + std::to_string(binding);
		desc.group = group;
		desc.binding = binding;
		desc.kind = kind;
		desc.visibility = 3;
		desc.readOnly = readOnly;
		desc.minBindingSize = kind == eos::material::BindingKind::UniformBuffer
								  ? 192
								  : (kind == eos::material::BindingKind::StorageBuffer ? 144 : 0);
		material.bindings.push_back(desc);
	};
	add(0, 0, eos::material::BindingKind::UniformBuffer);
	add(3, 0, eos::material::BindingKind::StorageBuffer);

	const std::span<const eos::material::LayoutBinding> group0 = eos::render::engineGroup0Bindings();
	const std::span<const eos::material::LayoutBinding> group3 = eos::render::engineGroup3Bindings();
	BOOST_CHECK(eos::material::validateGroupLayout(material, 0, group0));
	BOOST_CHECK(eos::material::validateGroupLayout(material, 3, group3));

	// Missing engine bindings are allowed: a shader may use only a subset.
	eos::material::MaterialDesc subset;
	subset.name = "subset";
	BOOST_CHECK(eos::material::validateGroupLayout(subset, 0, group0));
	BOOST_CHECK(eos::material::validateGroupLayout(subset, 3, group3));

	// A binding the engine does not declare is rejected.
	eos::material::MaterialDesc unknown = material;
	unknown.bindings.push_back(
		{.name = "extra",
		 .group = 0,
		 .binding = 1,
		 .kind = eos::material::BindingKind::UniformBuffer,
		 .visibility = 3,
		 .semantic = {}});
	BOOST_CHECK(!eos::material::validateGroupLayout(unknown, 0, group0));

	// Type, visibility and size mismatches are rejected.
	eos::material::MaterialDesc wrongKind = material;
	wrongKind.bindings[0].kind = eos::material::BindingKind::StorageBuffer;
	BOOST_CHECK(!eos::material::validateGroupLayout(wrongKind, 0, group0));

	eos::material::MaterialDesc wrongVisibility = material;
	wrongVisibility.bindings[0].visibility = 1;
	std::vector<eos::material::LayoutBinding> fragmentOnly(group0.begin(), group0.end());
	fragmentOnly[0].visibility = 2;
	BOOST_CHECK(!eos::material::validateGroupLayout(wrongVisibility, 0, fragmentOnly));

	eos::material::MaterialDesc tooLarge = material;
	tooLarge.bindings[0].minBindingSize = 544;
	BOOST_CHECK(!eos::material::validateGroupLayout(tooLarge, 0, group0));

	eos::material::MaterialDesc writableObjects = material;
	writableObjects.bindings[1].readOnly = false;
	BOOST_CHECK(!eos::material::validateGroupLayout(writableObjects, 3, group3));

	// A shader ObjectData struct that grows beyond the engine stride is rejected.
	eos::material::MaterialDesc largerObjects = material;
	largerObjects.bindings[1].minBindingSize = 160;
	BOOST_CHECK(!eos::material::validateGroupLayout(largerObjects, 3, group3));

	eos::material::MaterialDesc smallerObjects = material;
	smallerObjects.bindings[1].minBindingSize = 128;
	BOOST_CHECK(!eos::material::validateGroupLayout(smallerObjects, 3, group3));

	// Group 1 is engine-owned and empty.
	eos::material::MaterialDesc group1 = material;
	group1.bindings.push_back(
		{.name = "pass",
		 .group = 1,
		 .binding = 0,
		 .kind = eos::material::BindingKind::UniformBuffer,
		 .visibility = 3,
		 .semantic = {}});
	const std::span<const eos::material::LayoutBinding> empty;
	BOOST_CHECK(!eos::material::validateGroupLayout(group1, 1, empty));
}

BOOST_AUTO_TEST_CASE(rejects_packs_exceeding_storage_buffer_budget_and_names_bindings) {
	std::string bindings;
	for (int index = 0; index < 9; ++index) {
		if (index != 0)
			bindings += ",";
		bindings += "{\"name\":\"storage" + std::to_string(index) +
					"\",\"group\":2,\"binding\":" + std::to_string(index) +
					",\"kind\":\"storageBuffer\",\"visibility\":1,\"readOnly\":true,\"minBindingSize\":4}";
	}
	const std::string json = "{\"materials\":[{\"name\":\"budget\",\"bindings\":[" + bindings +
							 "],\"passes\":[{\"name\":\"main\",\"kind\":\"forward\",\"variants\":[{\"key\":0,"
							 "\"vertexEntry\":\"vs\",\"fragmentEntry\":\"fs\",\"vertexWgsl\":\"\","
							 "\"fragmentWgsl\":\"\"}]}]}]}";
	const auto library = eos::material::Library::fromJson(json);
	BOOST_REQUIRE(!library);
	BOOST_CHECK(library.error().message.find("storage buffer budget") != std::string::npos);
	BOOST_CHECK(library.error().message.find("storage0") != std::string::npos);
	BOOST_CHECK(library.error().message.find("storage8") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(parameter_block) {
	auto library = eos::material::Library::fromJson(kMaterialJson);
	BOOST_REQUIRE(library);
	const eos::material::MaterialDesc* material = library->find("test");
	BOOST_REQUIRE(material != nullptr);
	BOOST_REQUIRE_EQUAL(material->parameters.size(), 1u);
	BOOST_CHECK(material->parameters[0].type == eos::material::ParameterType::Vec4);

	eos::material::ParameterBlock block(*material);
	BOOST_CHECK_EQUAL(block.bytes().size(), 16u);
	const eos::math::Vec4f defaultColor{0.1f, 0.2f, 0.3f, 1.0f};
	BOOST_CHECK(std::memcmp(block.bytes().data(), &defaultColor, sizeof(defaultColor)) == 0);
	const eos::math::Vec4f color{0.5f, 0.25f, 0.125f, 1.0f};
	BOOST_CHECK(block.set("baseColor", color));
	BOOST_CHECK(!block.set("missing", color));
	BOOST_CHECK_EQUAL(block.bytes().size(), 16u);
}

BOOST_AUTO_TEST_CASE(applies_generic_material_parameters_and_defaults) {
	eos::material::MaterialDesc description;
	description.name = "generic";
	description.parameters = {
		{"baseColor", 0, 16, {0.1f, 0.2f, 0.3f, 0.4f}},
		{"alphaCutoff", 16, 4, {0.25f}},
		{"shadeColor", 32, 16, {0.05f, 0.06f, 0.07f, 1.0f}},
		{"shadingToony", 24, 4, {0.75f}},
		{"flag", 124, 4, {0.0f}},
	};

	eos::material::ParameterBlock block(description);
	const auto readVec = [&](std::string_view name) {
		eos::math::Vec4f value{};
		const eos::material::ParameterDesc* parameter = block.find(name);
		BOOST_REQUIRE(parameter != nullptr);
		std::memcpy(&value, block.bytes().data() + parameter->offset, sizeof(value));
		return value;
	};
	const auto readFloat = [&](std::string_view name) {
		float value = 0.0f;
		const eos::material::ParameterDesc* parameter = block.find(name);
		BOOST_REQUIRE(parameter != nullptr);
		std::memcpy(&value, block.bytes().data() + parameter->offset, sizeof(value));
		return value;
	};

	// Source defaults are applied when the block is constructed.
	BOOST_CHECK((readVec("baseColor") == eos::math::Vec4f{0.1f, 0.2f, 0.3f, 0.4f}));
	BOOST_CHECK_CLOSE(readFloat("alphaCutoff"), 0.25f, 0.001f);
	BOOST_CHECK_CLOSE(readFloat("shadingToony"), 0.75f, 0.001f);

	eos::render::MaterialParameterList values;
	values.set("baseColor", eos::math::Vec4f{0.9f, 0.8f, 0.7f, 1.0f});
	values.set("alphaCutoff", 0.35f);
	values.set("shadeColor", eos::math::Vec4f{0.02f, 0.03f, 0.04f, 1.0f});
	values.set("shadingToony", 0.5f);
	values.set("flag", true);
	BOOST_REQUIRE(eos::render::applyMaterialParameters(values.span(), block));

	BOOST_CHECK((readVec("baseColor") == eos::math::Vec4f{0.9f, 0.8f, 0.7f, 1.0f}));
	BOOST_CHECK_CLOSE(readFloat("alphaCutoff"), 0.35f, 0.001f);
	BOOST_CHECK((readVec("shadeColor") == eos::math::Vec4f{0.02f, 0.03f, 0.04f, 1.0f}));
	BOOST_CHECK_CLOSE(readFloat("shadingToony"), 0.5f, 0.001f);
	BOOST_CHECK_CLOSE(readFloat("flag"), 1.0f, 0.001f);

	// Unknown names are rejected rather than silently ignored.
	eos::render::MaterialParameterList unknown;
	unknown.set("missing", 1.0f);
	BOOST_CHECK(!eos::render::applyMaterialParameters(unknown.span(), block));
}

BOOST_AUTO_TEST_CASE(parameter_types_convert_int_to_float_and_reject_mismatches) {
	eos::material::MaterialDesc description;
	description.name = "typed";
	description.parameters = {
		{.name = "rampSteps", .offset = 0, .size = 4, .defaultValue = {}, .type = eos::material::ParameterType::Float},
		{.name = "count", .offset = 4, .size = 4, .defaultValue = {}, .type = eos::material::ParameterType::Int},
		{.name = "tint", .offset = 8, .size = 16, .defaultValue = {}, .type = eos::material::ParameterType::Vec4},
	};

	eos::material::ParameterBlock block(description);
	eos::render::MaterialParameterList values;
	values.set("rampSteps", 3);
	values.set("count", 7);
	values.set("tint", eos::math::Vec4f{0.25f, 0.5f, 0.75f, 1.0f});
	BOOST_REQUIRE(eos::render::applyMaterialParameters(values.span(), block));

	float rampSteps = 0.0f;
	int32_t count = 0;
	eos::math::Vec4f tint{};
	std::memcpy(&rampSteps, block.bytes().data() + 0, sizeof(rampSteps));
	std::memcpy(&count, block.bytes().data() + 4, sizeof(count));
	std::memcpy(&tint, block.bytes().data() + 8, sizeof(tint));
	BOOST_CHECK_CLOSE(rampSteps, 3.0f, 0.001f);
	BOOST_CHECK_EQUAL(count, 7);
	BOOST_CHECK((tint == eos::math::Vec4f{0.25f, 0.5f, 0.75f, 1.0f}));

	// A vector written into a float parameter is rejected rather than copied
	// as an arbitrary byte pattern.
	eos::render::MaterialParameterList mismatch;
	mismatch.set("rampSteps", eos::math::Vec4f{1.0f, 2.0f, 3.0f, 4.0f});
	BOOST_CHECK(!eos::render::applyMaterialParameters(mismatch.span(), block));

	// Defaults are encoded with the declared scalar type, not as raw floats.
	eos::material::MaterialDesc defaults;
	defaults.name = "typed-defaults";
	defaults.parameters = {
		{.name = "count", .offset = 0, .size = 4, .defaultValue = {3.0f}, .type = eos::material::ParameterType::Int},
		{.name = "flag", .offset = 4, .size = 4, .defaultValue = {1.0f}, .type = eos::material::ParameterType::Bool},
	};
	eos::material::ParameterBlock defaultBlock(defaults);
	int32_t defaultCount = 0;
	uint32_t defaultFlag = 0;
	std::memcpy(&defaultCount, defaultBlock.bytes().data() + 0, sizeof(defaultCount));
	std::memcpy(&defaultFlag, defaultBlock.bytes().data() + 4, sizeof(defaultFlag));
	BOOST_CHECK_EQUAL(defaultCount, 3);
	BOOST_CHECK_EQUAL(defaultFlag, 1u);
}

BOOST_AUTO_TEST_CASE(parses_multi_pass_overrides) {
	constexpr std::string_view json = R"json({
  "materials": [{
    "name": "m",
    "declaredFeatureMask": 4,
    "overrides": [
      {"name": "kA", "id": 1, "stage": "fragment", "pass": 0, "variant": 4},
      {"name": "kB", "id": 2, "stage": "vertex", "pass": 1}
    ],
    "passes": [
      {"name": "main", "kind": "forward", "variants": [{"key": 4, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]},
      {"name": "prepass", "kind": "prepass", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]}
    ]
  }]
})json";
	auto library = eos::material::Library::fromJson(json);
	BOOST_REQUIRE(library);
	const eos::material::MaterialDesc* material = library->find("m");
	BOOST_REQUIRE(material != nullptr);
	BOOST_REQUIRE_EQUAL(material->overrides.size(), 2u);
	BOOST_CHECK_EQUAL(material->overrides[0].pass, 0u);
	BOOST_CHECK_EQUAL(material->overrides[0].variant, 4u);
	BOOST_CHECK_EQUAL(material->overrides[1].pass, 1u);
	BOOST_CHECK_EQUAL(material->overrides[1].variant, UINT32_MAX);
	BOOST_CHECK(material->findForwardPass() != nullptr);
	BOOST_CHECK(material->findPass(eos::material::PassKind::Prepass) != nullptr);
}

BOOST_AUTO_TEST_CASE(shared_prepass_layout_matches_engine_table) {
	const std::span<const eos::material::LayoutBinding> group2 = eos::render::prepassGroup2Bindings();
	BOOST_REQUIRE_EQUAL(group2.size(), 3u);
	BOOST_CHECK_EQUAL(group2[0].binding, 0u);
	BOOST_CHECK_EQUAL(group2[1].binding, 1u);
	BOOST_CHECK_EQUAL(group2[2].binding, 2u);

	eos::material::MaterialDesc material;
	material.name = "prepass_compatible";
	material.bindings.push_back(
		{.name = "params",
		 .group = 2,
		 .binding = 0,
		 .kind = eos::material::BindingKind::UniformBuffer,
		 .minBindingSize = 32,
		 .visibility = 2,
		 .semantic = {}});
	material.bindings.push_back(
		{.name = "albedoTex",
		 .group = 2,
		 .binding = 1,
		 .kind = eos::material::BindingKind::Texture,
		 .visibility = 2,
		 .semantic = {}});
	material.bindings.push_back(
		{.name = "albedoSampler",
		 .group = 2,
		 .binding = 2,
		 .kind = eos::material::BindingKind::Sampler,
		 .visibility = 2,
		 .semantic = {}});
	BOOST_CHECK(eos::material::validateGroupLayout(material, 2, group2));
}

BOOST_AUTO_TEST_CASE(resolves_material_shadow_overrides) {
	eos::material::MaterialDesc pack;
	pack.shadow.cast = false;
	pack.shadow.receive = true;
	pack.shadow.self = false;

	eos::render::MaterialDesc instance;
	eos::render::ShadowFlags flags = eos::render::resolveShadowFlags(pack, instance);
	BOOST_CHECK(!flags.cast);
	BOOST_CHECK(flags.receive);
	BOOST_CHECK(!flags.self);

	instance.castShadow = true;
	instance.selfShadow = true;
	flags = eos::render::resolveShadowFlags(pack, instance);
	BOOST_CHECK(flags.cast);
	BOOST_CHECK(flags.receive);
	BOOST_CHECK(flags.self);
}

BOOST_AUTO_TEST_CASE(requires_skinned_prepass_and_shadow_passes) {
	constexpr std::string_view complete = R"json({
  "materials": [{
    "name": "skinned",
    "declaredFeatureMask": 1,
    "passes": [
      {"name": "main", "kind": "forward", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]},
      {"name": "prepass", "kind": "prepass", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]},
      {"name": "shadow", "kind": "shadow", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]}
    ]
  }]
})json";
	constexpr std::string_view missingPrepass = R"json({
  "materials": [{
    "name": "skinned",
    "declaredFeatureMask": 1,
    "passes": [
      {"name": "main", "kind": "forward", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]},
      {"name": "shadow", "kind": "shadow", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]}
    ]
  }]
})json";
	constexpr std::string_view missingShadow = R"json({
  "materials": [{
    "name": "skinned",
    "declaredFeatureMask": 1,
    "passes": [
      {"name": "main", "kind": "forward", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]},
      {"name": "prepass", "kind": "prepass", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]}
    ]
  }]
})json";
	constexpr std::string_view morphMissingPasses = R"json({
  "materials": [{
    "name": "morph",
    "declaredFeatureMask": 2,
    "passes": [
      {"name": "main", "kind": "forward", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]}
    ]
  }]
})json";
	constexpr std::string_view undeclaredVariant = R"json({
  "materials": [{
    "name": "bad",
    "declaredFeatureMask": 0,
    "passes": [
      {"name": "main", "kind": "forward", "variants": [{"key": 1, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]}
    ]
  }]
})json";
	constexpr std::string_view missingVariant = R"json({
  "materials": [{
    "name": "skinned",
    "declaredFeatureMask": 1,
    "passes": [
      {"name": "main", "kind": "forward", "variants": [
        {"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""},
        {"key": 1, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}
      ]},
      {"name": "prepass", "kind": "prepass", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]},
      {"name": "shadow", "kind": "shadow", "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]}
    ]
  }]
})json";

	auto library = eos::material::Library::fromJson(complete);
	BOOST_REQUIRE(library);
	BOOST_CHECK(library->find("skinned")->declaredFeatureMask == 1u);
	BOOST_CHECK(!eos::material::Library::fromJson(missingPrepass));
	BOOST_CHECK(!eos::material::Library::fromJson(missingShadow));
	BOOST_CHECK(!eos::material::Library::fromJson(missingVariant));
	BOOST_CHECK(!eos::material::Library::fromJson(morphMissingPasses));
	BOOST_CHECK(!eos::material::Library::fromJson(undeclaredVariant));
}

BOOST_AUTO_TEST_CASE(pass_enable_parameter_must_exist_and_be_float) {
	constexpr std::string_view unknown = R"json({
  "materials": [{
    "name": "enable",
    "passes": [{
      "name": "outline",
      "kind": "outline",
      "enableParameter": "outlineWidth",
      "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]
    }]
  }]
})json";
	constexpr std::string_view wrongType = R"json({
  "materials": [{
    "name": "enable",
    "parameters": [{"name": "outlineWidth", "offset": 0, "size": 4, "type": "int"}],
    "passes": [{
      "name": "outline",
      "kind": "outline",
      "enableParameter": "outlineWidth",
      "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]
    }]
  }]
})json";
	constexpr std::string_view valid = R"json({
  "materials": [{
    "name": "enable",
    "parameters": [{"name": "outlineWidth", "offset": 0, "size": 4, "type": "float"}],
    "passes": [{
      "name": "outline",
      "kind": "outline",
      "enableParameter": "outlineWidth",
      "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]
    }, {
      "name": "main",
      "kind": "forward",
      "variants": [{"key": 0, "vertexEntry": "vs", "fragmentEntry": "fs", "vertexWgsl": "", "fragmentWgsl": ""}]
    }]
  }]
})json";

	BOOST_CHECK(!eos::material::Library::fromJson(unknown));
	BOOST_CHECK(!eos::material::Library::fromJson(wrongType));
	BOOST_CHECK(eos::material::Library::fromJson(valid));
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
