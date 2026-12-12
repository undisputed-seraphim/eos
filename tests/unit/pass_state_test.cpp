#include <boost/test/unit_test.hpp>

#include "eos/material/package.h"
#include "test_pass_state_material.h"

namespace {

BOOST_AUTO_TEST_SUITE(pass_state_suite)

BOOST_AUTO_TEST_CASE(eyebrow_stencil_authoring_roundtrips) {
	auto library = eos::material::Library::fromJson(eos::generated::kTestPassStateMaterialJson());
	BOOST_REQUIRE(library);
	const eos::material::MaterialDesc* material = library->find("test_pass_state");
	BOOST_REQUIRE(material != nullptr);

	const eos::material::PassDesc* forward = material->findPass(eos::material::PassKind::Forward);
	BOOST_REQUIRE(forward != nullptr);
	BOOST_CHECK(forward->renderState.cull == wgpu::CullMode::Back);
	BOOST_CHECK(forward->renderState.stencil.reference == 0u);

	const eos::material::PassDesc* outline = material->findPass(eos::material::PassKind::Outline);
	BOOST_REQUIRE(outline != nullptr);
	BOOST_CHECK_EQUAL(outline->renderState.queue, 2450u);
	BOOST_CHECK_EQUAL(outline->enableParameter, "outlineWidth");
	BOOST_CHECK(outline->renderState.cull == wgpu::CullMode::Front);
	BOOST_CHECK(outline->renderState.depthTest);
	BOOST_CHECK(outline->renderState.depthWrite);

	const eos::material::PassDesc* eyebrow = material->findPass(eos::material::PassKind::Eyebrow);
	BOOST_REQUIRE(eyebrow != nullptr);
	BOOST_CHECK_EQUAL(eyebrow->renderState.queue, 2500u);
	BOOST_CHECK(eyebrow->renderState.cull == wgpu::CullMode::None);
	BOOST_CHECK(!eyebrow->renderState.depthWrite);
	BOOST_CHECK(eyebrow->renderState.blend == eos::material::BlendMode::Alpha);
	BOOST_CHECK_EQUAL(eyebrow->renderState.stencil.reference, 2u);
	BOOST_CHECK_EQUAL(eyebrow->renderState.stencil.writeMask, 0u);
	BOOST_CHECK(eyebrow->renderState.stencil.front.compare == wgpu::CompareFunction::Equal);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
