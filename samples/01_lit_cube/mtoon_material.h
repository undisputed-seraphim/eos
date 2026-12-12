#pragma once

#include "eos/render/renderer.h"

namespace eos::samples {

// MToon 1.0 parameter preset used by the samples. The engine treats these as
// generic reflected parameters; the equations live in mtoon_shading.slang.
struct MToonSettings {
	eos::math::Vec4f shadeColor{0.0f, 0.0f, 0.0f, 1.0f};
	float shadingShift = 0.0f;
	float shadingToony = 0.9f;
	float giEqualization = 0.0f;
	eos::math::Vec4f rimColor{0.0f, 0.0f, 0.0f, 1.0f};
	float rimFresnelPower = 3.0f;
	float rimLift = 0.0f;
	float rimLightingMix = 0.0f;
	eos::math::Vec4f matcapColor{1.0f, 1.0f, 1.0f, 1.0f};
	float matcapIntensity = 0.0f;
	eos::math::Vec4f emissive{0.0f, 0.0f, 0.0f, 1.0f};
	float normalScale = 1.0f;
	float occlusionStrength = 1.0f;
	bool nonPhysical = false;
	bool keyLightNormalization = false;
	eos::math::Vec4f outlineColor{0.0f, 0.0f, 0.0f, 1.0f};
	float outlineWidth = 0.0f;
	float outlineWidthMode = 0.0f;
	float outlineNormalSource = 0.0f;
	float outlineLightingMix = 0.0f;
	float shadingShiftTextureScale = 1.0f;
};

[[nodiscard]] inline eos::render::MaterialParameterList mtoonParameters(const MToonSettings& settings) {
	eos::render::MaterialParameterList parameters;
	parameters.set("shadeColor", settings.shadeColor);
	parameters.set("shadingShift", settings.shadingShift);
	parameters.set("shadingToony", settings.shadingToony);
	parameters.set("giEqualization", settings.giEqualization);
	parameters.set("rimColor", settings.rimColor);
	parameters.set("rimFresnelPower", settings.rimFresnelPower);
	parameters.set("rimLift", settings.rimLift);
	parameters.set("rimLightingMix", settings.rimLightingMix);
	parameters.set("matcapColor", settings.matcapColor);
	parameters.set("matcapIntensity", settings.matcapIntensity);
	parameters.set("emissive", settings.emissive);
	parameters.set("normalScale", settings.normalScale);
	parameters.set("occlusionStrength", settings.occlusionStrength);
	parameters.set("nonPhysical", settings.nonPhysical ? 1.0f : 0.0f);
	parameters.set("keyLightNormalization", settings.keyLightNormalization ? 1.0f : 0.0f);
	parameters.set("outlineColor", settings.outlineColor);
	parameters.set("outlineWidth", settings.outlineWidth);
	parameters.set("outlineWidthMode", settings.outlineWidthMode);
	parameters.set("outlineNormalSource", settings.outlineNormalSource);
	parameters.set("outlineLightingMix", settings.outlineLightingMix);
	parameters.set("shadingShiftTextureScale", settings.shadingShiftTextureScale);
	return parameters;
}

} // namespace eos::samples
