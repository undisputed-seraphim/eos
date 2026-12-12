#pragma once

#include "eos/render/renderer.h"

namespace eos::samples {

// PBCel/MToon parameter preset used by the samples. The core renderer only
// knows generic named parameters; these fields are convenience for content.
struct ToonSettings {
	eos::math::Vec4f shadeColor{0.0f, 0.0f, 0.0f, 1.0f};
	float shadingShift = 0.0f;
	float shadingToony = 1.0f;
	eos::math::Vec4f specularColor{0.0f, 0.0f, 0.0f, 1.0f};
	float specularIntensity = 0.0f;
	float specularThreshold = 0.5f;
	float specularShininess = 32.0f;
	eos::math::Vec4f rimColor{0.0f, 0.0f, 0.0f, 1.0f};
	float rimIntensity = 0.0f;
	float rimFresnelPower = 3.0f;
	float rimLift = 0.0f;
	float rimThreshold = 0.2f;
	eos::math::Vec4f matcapColor{1.0f, 1.0f, 1.0f, 1.0f};
	float matcapIntensity = 0.0f;
	float normalScale = 1.0f;
	float occlusionStrength = 1.0f;
	bool nonPhysical = false;
	eos::math::Vec4f emissive{0.0f, 0.0f, 0.0f, 1.0f};
	eos::math::Vec4f hairColor{0.0f, 0.0f, 0.0f, 1.0f};
	float hairIntensity = 0.0f;
	float hairShift = 8.0f;
	bool rampTexture = false;
	float rampSteps = 3.0f;
	bool keyLightNormalization = false;
	eos::math::Vec4f outlineColor{0.0f, 0.0f, 0.0f, 1.0f};
	float outlineWidth = 0.0f;
	float outlineWidthMode = 0.0f;
	float outlineLightingMix = 0.0f;
};

[[nodiscard]] inline eos::render::MaterialParameterList toonParameters(const ToonSettings& settings) {
	eos::render::MaterialParameterList parameters;
	parameters.set("shadeColor", settings.shadeColor);
	parameters.set("shadingShift", settings.shadingShift);
	parameters.set("shadingToony", settings.shadingToony);
	parameters.set("specularColor", settings.specularColor);
	parameters.set("specularIntensity", settings.specularIntensity);
	parameters.set("specularThreshold", settings.specularThreshold);
	parameters.set("specularShininess", settings.specularShininess);
	parameters.set("rimColor", settings.rimColor);
	parameters.set("rimIntensity", settings.rimIntensity);
	parameters.set("rimFresnelPower", settings.rimFresnelPower);
	parameters.set("rimLift", settings.rimLift);
	parameters.set("rimThreshold", settings.rimThreshold);
	parameters.set("matcapColor", settings.matcapColor);
	parameters.set("matcapIntensity", settings.matcapIntensity);
	parameters.set("normalScale", settings.normalScale);
	parameters.set("occlusionStrength", settings.occlusionStrength);
	parameters.set("nonPhysical", settings.nonPhysical ? 1.0f : 0.0f);
	parameters.set("emissive", settings.emissive);
	parameters.set("hairColor", settings.hairColor);
	parameters.set("hairIntensity", settings.hairIntensity);
	parameters.set("hairShift", settings.hairShift);
	parameters.set("rampMode", settings.rampTexture ? 1.0f : 0.0f);
	parameters.set("rampSteps", settings.rampSteps);
	parameters.set("keyLightNormalization", settings.keyLightNormalization ? 1.0f : 0.0f);
	parameters.set("outlineColor", settings.outlineColor);
	parameters.set("outlineWidth", settings.outlineWidth);
	parameters.set("outlineWidthMode", settings.outlineWidthMode);
	parameters.set("outlineLightingMix", settings.outlineLightingMix);
	return parameters;
}

} // namespace eos::samples
