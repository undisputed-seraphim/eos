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
	const eos::material::PassDesc* pass = material->findForwardPass();
	BOOST_REQUIRE(pass != nullptr);

	// morph = bit 1, alphaMask = bit 2. Keys are a bitmask, not an index.
	BOOST_CHECK_EQUAL(pass->variants.size(), 4u);
	for (const uint32_t key : {0u, 2u, 4u, 6u})
		BOOST_CHECK(pass->findVariant(key) != nullptr);
	BOOST_CHECK(pass->findVariant(1u) == nullptr);
	BOOST_CHECK(pass->findVariant(3u) == nullptr);
	BOOST_CHECK(pass->findVariant(8u) == nullptr);

	// The feature defines reach the shader, not just the pack key.
	BOOST_CHECK(pass->findVariant(0)->fragmentWgsl != pass->findVariant(2)->fragmentWgsl);
	BOOST_CHECK(pass->findVariant(0)->fragmentWgsl != pass->findVariant(4)->fragmentWgsl);
	BOOST_CHECK(pass->findVariant(2)->fragmentWgsl != pass->findVariant(4)->fragmentWgsl);
	BOOST_CHECK(pass->findVariant(2)->fragmentWgsl != pass->findVariant(6)->fragmentWgsl);

	const auto& inputs = pass->findVariant(0)->inputs;
	const auto hasSemantic = [&](std::string_view semantic) {
		return std::any_of(inputs.begin(), inputs.end(), [&](const eos::material::VertexInputDesc& input) {
			return input.semantic == semantic;
		});
	};
	BOOST_CHECK(hasSemantic("POSITION"));
	BOOST_CHECK(hasSemantic("OUTLINE_NORMAL"));
	BOOST_CHECK(hasSemantic("COLOR"));
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
