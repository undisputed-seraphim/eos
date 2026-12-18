#include <boost/test/unit_test.hpp>

#include <algorithm>

#include "eos/material/package.h"
#include "test_variant_axes_material.h"

namespace {

BOOST_AUTO_TEST_SUITE(variant_axis_suite)

BOOST_AUTO_TEST_CASE(matc_enumerates_declared_feature_bits) {
	auto library = eos::material::Library::fromJson(eos::generated::kTestVariantAxesMaterialJson());
	BOOST_REQUIRE(library);
	const eos::material::MaterialDesc* material = library->find("test_variant_axes");
	BOOST_REQUIRE(material != nullptr);
	BOOST_CHECK_EQUAL(material->declaredFeatureMask, 12u);
	const eos::material::PassDesc* pass = material->findForwardPass();
	BOOST_REQUIRE(pass != nullptr);
	BOOST_CHECK_EQUAL(pass->variantMask, 12u);

	// alphaMask = bit 2, shadowReceive = bit 3. Keys are a bitmask, not an index.
	BOOST_CHECK_EQUAL(pass->variants.size(), 4u);
	for (const uint32_t key : {0u, 4u, 8u, 12u})
		BOOST_CHECK(pass->findVariant(key) != nullptr);
	BOOST_CHECK(pass->findVariant(1u) == nullptr);
	BOOST_CHECK(pass->findVariant(2u) == nullptr);
	BOOST_CHECK(pass->findVariant(6u) == nullptr);

	// The feature defines reach the shader, not just the pack key.
	BOOST_CHECK(pass->findVariant(0)->fragmentWgsl != pass->findVariant(4)->fragmentWgsl);
	BOOST_CHECK(pass->findVariant(0)->fragmentWgsl != pass->findVariant(8)->fragmentWgsl);
	BOOST_CHECK(pass->findVariant(4)->fragmentWgsl != pass->findVariant(8)->fragmentWgsl);
	BOOST_CHECK(pass->findVariant(4)->fragmentWgsl != pass->findVariant(12)->fragmentWgsl);
	BOOST_CHECK(pass->findVariant(0)->vertexWgsl.find("@invariant @builtin(position)") != std::string::npos);

	const auto& inputs = pass->findVariant(0)->inputs;
	const auto hasSemantic = [&](std::string_view semantic) {
		return std::any_of(inputs.begin(), inputs.end(), [&](const eos::material::VertexInputDesc& input) {
			return input.semantic == semantic;
		});
	};
	BOOST_CHECK(hasSemantic("POSITION"));
	BOOST_CHECK(hasSemantic("OUTLINE_NORMAL"));
	BOOST_CHECK(hasSemantic("COLOR"));

	// Non-forward passes default to deformation axes; alpha-mask and
	// shadow-receive stay forward-only.
	const eos::material::PassDesc* prepass = material->findPass(eos::material::PassKind::Prepass);
	BOOST_REQUIRE(prepass != nullptr);
	BOOST_CHECK_EQUAL(prepass->variantMask, 0u);
	BOOST_CHECK_EQUAL(prepass->variants.size(), 1u);
	BOOST_CHECK(prepass->findVariant(0) != nullptr);
	BOOST_CHECK(prepass->findVariant(0)->vertexWgsl.find("@invariant @builtin(position)") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
