#include "eos/scene/gltf_scene.h"

#include "eos/core/log.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace eos::scene {
namespace {

constexpr uint8_t kWhite[4] = {255, 255, 255, 255};

[[nodiscard]] eos::math::Quat decomposeRotation(const eos::math::Mat4f& matrix) noexcept {
	eos::math::Vec3f x{matrix(0, 0), matrix(0, 1), matrix(0, 2)};
	eos::math::Vec3f y{matrix(1, 0), matrix(1, 1), matrix(1, 2)};
	eos::math::Vec3f z{matrix(2, 0), matrix(2, 1), matrix(2, 2)};
	const float sx = eos::math::length(x);
	const float sy = eos::math::length(y);
	const float sz = eos::math::length(z);
	if (sx > 1.0e-8f)
		x = x / sx;
	if (sy > 1.0e-8f)
		y = y / sy;
	if (sz > 1.0e-8f)
		z = z / sz;
	if (eos::math::dot(eos::math::cross(x, y), z) < 0.0f)
		x = x * -1.0f;
	const float trace = x.x + y.y + z.z;
	eos::math::Quat rotation;
	if (trace > 0.0f) {
		const float s = std::sqrt(trace + 1.0f) * 2.0f;
		rotation = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s};
	} else if (x.x > y.y && x.x > z.z) {
		const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
		rotation = {0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
	} else if (y.y > z.z) {
		const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
		rotation = {(y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s};
	} else {
		const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
		rotation = {(z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s};
	}
	return eos::math::normalize(rotation);
}

struct TextureCache {
	eos::render::Renderer* renderer = nullptr;
	std::map<std::pair<uint32_t, bool>, eos::render::TextureHandle> handles;
	~TextureCache() {
		if (renderer == nullptr)
			return;
		for (const auto& entry : handles)
			(void)renderer->releaseTexture(entry.second);
	}
};

void setUvParameters(
	eos::render::MaterialParameterList& parameters,
	std::string_view prefix,
	const eos::assets::TextureSlot& slot) {
	if (slot.texture == UINT32_MAX)
		return;
	std::string base(prefix);
	parameters.set(
		base + "Uv",
		eos::math::Vec4f{
			slot.transform.offset.x, slot.transform.offset.y, slot.transform.scale.x, slot.transform.scale.y});
	parameters.set(
		base + "UvRotSet", eos::math::Vec4f{slot.transform.rotation, static_cast<float>(slot.texCoord), 0.0f, 0.0f});
}

} // namespace

int32_t
vrmQueueOffset(eos::assets::AlphaMode alphaMode, bool transparentWithZWrite, int32_t renderQueueOffsetNumber) noexcept {
	if (alphaMode != eos::assets::AlphaMode::Blend)
		return 0;
	if (transparentWithZWrite)
		return std::clamp(renderQueueOffsetNumber, 0, 9);
	return std::clamp(renderQueueOffsetNumber, -9, 0);
}

eos::Result<GltfScene>
instantiateGltf(eos::render::Renderer& renderer, const eos::assets::GltfAsset& asset, float ev100) {
	GltfInstantiateOptions options;
	options.ev100 = ev100;
	return instantiateGltf(renderer, asset, options);
}

eos::Result<GltfScene> instantiateGltf(
	eos::render::Renderer& renderer,
	const eos::assets::GltfAsset& asset,
	const GltfInstantiateOptions& options) {
	if (asset.nodes.empty() || asset.meshes.empty())
		return eos::makeError("glTF has no renderable mesh", "eos.scene.gltf");

	TextureCache textureCache{&renderer, {}};
	const auto textureHandle = [&](uint32_t index, bool srgb) -> eos::Result<eos::render::TextureHandle> {
		const auto key = std::make_pair(index, srgb);
		const auto found = textureCache.handles.find(key);
		if (found != textureCache.handles.end())
			return found->second;
		std::vector<eos::render::TextureLevelView> levels;
		if (index < asset.textures.size()) {
			const eos::assets::Texture& texture = asset.textures[index];
			levels.reserve(texture.levels.size());
			for (const eos::assets::TextureLevel& level : texture.levels)
				levels.push_back({level.rgba8.data(), level.width, level.height});
		} else {
			levels.push_back({kWhite, 1, 1});
		}
		if (levels.empty())
			return eos::makeError("asset texture has no levels", "eos.scene.gltf");
		eos::render::MaterialTexture description;
		description.name = "texture";
		description.levels = levels;
		description.srgb = srgb;
		auto created = renderer.addTexture(description);
		if (!created)
			return eos::makeError(created.error().message, created.error().code);
		textureCache.handles.emplace(key, *created);
		return *created;
	};

	std::vector<eos::render::MeshHandle> meshes;
	meshes.reserve(asset.meshes.size());
	std::vector<eos::render::MeshHandle> meshHandles;
	meshHandles.reserve(asset.meshes.size());
	for (const eos::assets::Mesh& mesh : asset.meshes) {
		std::vector<eos::render::MorphTargetDesc> morphTargets;
		morphTargets.reserve(mesh.morphTargets.size());
		for (const eos::assets::MorphTarget& target : mesh.morphTargets) {
			morphTargets.push_back({target.positions, target.normals, target.tangents});
		}
		eos::render::MeshDesc desc;
		desc.positions = mesh.positions;
		desc.normals = mesh.normals;
		desc.tangents = mesh.tangents;
		desc.uvs = mesh.uvs;
		desc.uv1s = mesh.uv1s;
		desc.outlineNormals = mesh.outlineNormals;
		desc.colors = mesh.colors;
		desc.joints = mesh.joints;
		desc.weights = mesh.weights;
		desc.morphTargets = morphTargets;
		desc.morphWeights = mesh.morphWeights;
		desc.indices = mesh.indices;
		auto handle = renderer.addMesh(desc);
		if (!handle)
			return eos::makeError(handle.error().message, handle.error().code);
		meshes.push_back(*handle);
	}

	std::vector<eos::render::MaterialHandle> materials;
	materials.reserve(asset.materials.size());
	for (const eos::assets::Material& source : asset.materials) {
		const bool isMtoon = source.mtoon.present;
		std::vector<eos::render::MaterialTextureBinding> textureBindings;
		eos::render::MaterialParameterList parameters;
		const auto bindSlot =
			[&](std::string_view name, const eos::assets::TextureSlot& slot, bool srgb) -> eos::Result<void> {
			if (slot.texture == UINT32_MAX)
				return {};
			if (slot.texture >= asset.textures.size())
				return eos::makeError("material references an invalid texture", "eos.scene.gltf");
			auto handle = textureHandle(slot.texture, srgb);
			if (!handle)
				return eos::makeError(handle.error().message, handle.error().code);
			textureBindings.push_back({name, *handle});
			return {};
		};
		const auto bindWhiteEmissive = [&]() -> eos::Result<void> {
			if (source.emissiveTexture < asset.textures.size())
				return {};
			if (source.emissive.x <= 0.0f && source.emissive.y <= 0.0f && source.emissive.z <= 0.0f)
				return {};
			auto handle = textureHandle(UINT32_MAX, true);
			if (!handle)
				return eos::makeError(handle.error().message, handle.error().code);
			textureBindings.push_back({"emissiveTex", *handle});
			return {};
		};

		eos::render::MaterialDesc description;
		description.definition = isMtoon ? "lit_mtoon" : (source.unlit ? "lit_unlit" : "lit_pbcel");
		description.baseColor = source.baseColor;
		description.alphaCutoff = source.alphaMode == eos::assets::AlphaMode::Mask ? source.alphaCutoff : 0.0f;
		description.doubleSided = source.doubleSided;
		if (isMtoon) {
			description.queueOffset = vrmQueueOffset(
				source.alphaMode, source.mtoon.transparentWithZWrite, source.mtoon.renderQueueOffsetNumber);
			description.transparentWithZWrite = source.mtoon.transparentWithZWrite;
		}
		if (source.alphaMode == eos::assets::AlphaMode::Blend) {
			description.overrideBlend = true;
			description.blend = eos::material::BlendMode::Alpha;
		}

		if (isMtoon) {
			const eos::assets::MToonMaterial& mtoon = source.mtoon;
			parameters.set(
				"shadeColor",
				eos::math::Vec4f{mtoon.shadeColorFactor.x, mtoon.shadeColorFactor.y, mtoon.shadeColorFactor.z, 1.0f});
			parameters.set("shadingShift", mtoon.shadingShiftFactor);
			parameters.set("shadingToony", mtoon.shadingToonyFactor);
			parameters.set("giEqualization", mtoon.giEqualizationFactor);
			parameters.set(
				"rimColor",
				eos::math::Vec4f{
					mtoon.parametricRimColorFactor.x,
					mtoon.parametricRimColorFactor.y,
					mtoon.parametricRimColorFactor.z,
					1.0f});
			parameters.set("rimFresnelPower", mtoon.parametricRimFresnelPowerFactor);
			parameters.set("rimLift", mtoon.parametricRimLiftFactor);
			parameters.set("rimLightingMix", mtoon.rimLightingMixFactor);
			const bool hasMatcap = mtoon.matcapTexture.texture < asset.textures.size();
			parameters.set(
				"matcapColor",
				eos::math::Vec4f{mtoon.matcapFactor.x, mtoon.matcapFactor.y, mtoon.matcapFactor.z, 1.0f});
			parameters.set("matcapIntensity", hasMatcap ? 1.0f : 0.0f);
			parameters.set("emissive", eos::math::Vec4f{source.emissive, 1.0f});
			parameters.set("normalScale", source.normalScale);
			parameters.set("occlusionStrength", source.occlusionStrength);
			parameters.set("nonPhysical", 0.0f);
			parameters.set("keyLightNormalization", 0.0f);
			parameters.set(
				"outlineColor",
				eos::math::Vec4f{
					mtoon.outlineColorFactor.x, mtoon.outlineColorFactor.y, mtoon.outlineColorFactor.z, 1.0f});
			parameters.set(
				"outlineWidth",
				mtoon.outlineWidthMode == eos::assets::OutlineWidthMode::None ? 0.0f : mtoon.outlineWidthFactor);
			parameters.set(
				"outlineWidthMode",
				mtoon.outlineWidthMode == eos::assets::OutlineWidthMode::ScreenCoordinates ? 1.0f : 0.0f);
			parameters.set("outlineNormalSource", 1.0f);
			parameters.set("outlineLightingMix", mtoon.outlineLightingMixFactor);
			parameters.set("shadingShiftTextureScale", mtoon.shadingShiftTextureScale);
			// M2.8 fixes UV animation at t=0: scroll/rotation phases are zero,
			// so the parsed speed factors do not perturb the texture matrices.
			setUvParameters(parameters, "albedo", source.baseColorSlot);
			setUvParameters(parameters, "normal", source.normalSlot);
			setUvParameters(parameters, "shadeMultiply", mtoon.shadeMultiplyTexture);
			setUvParameters(parameters, "shadingShift", mtoon.shadingShiftTexture);
			setUvParameters(parameters, "rimMultiply", mtoon.rimMultiplyTexture);
			setUvParameters(parameters, "matcap", mtoon.matcapTexture);
			setUvParameters(parameters, "outlineWidthMultiply", mtoon.outlineWidthMultiplyTexture);
			setUvParameters(parameters, "occlusion", source.occlusionSlot);
			setUvParameters(parameters, "emissive", source.emissiveSlot);
			if (auto result = bindSlot("albedoTex", source.baseColorSlot, true); !result)
				return eos::makeError(result.error().message, result.error().code);
			if (auto result = bindSlot("normalTex", source.normalSlot, false); !result)
				return eos::makeError(result.error().message, result.error().code);
			if (auto result = bindSlot("shadeMultiplyTex", mtoon.shadeMultiplyTexture, true); !result)
				return eos::makeError(result.error().message, result.error().code);
			if (auto result = bindSlot("shadingShiftTex", mtoon.shadingShiftTexture, false); !result)
				return eos::makeError(result.error().message, result.error().code);
			if (auto result = bindSlot("rimMultiplyTex", mtoon.rimMultiplyTexture, true); !result)
				return eos::makeError(result.error().message, result.error().code);
			if (auto result = bindSlot("matcapTex", mtoon.matcapTexture, true); !result)
				return eos::makeError(result.error().message, result.error().code);
			if (auto result = bindSlot("outlineWidthMultiplyTex", mtoon.outlineWidthMultiplyTexture, false); !result)
				return eos::makeError(result.error().message, result.error().code);
			if (auto result = bindSlot("occlusionTex", source.occlusionSlot, false); !result)
				return eos::makeError(result.error().message, result.error().code);
			if (source.emissiveTexture < asset.textures.size()) {
				if (auto result = bindSlot("emissiveTex", source.emissiveSlot, true); !result)
					return eos::makeError(result.error().message, result.error().code);
			} else if (auto result = bindWhiteEmissive(); !result) {
				return eos::makeError(result.error().message, result.error().code);
			}
		} else {
			parameters.set("emissive", eos::math::Vec4f{source.emissive, 1.0f});
			parameters.set("normalScale", source.normalScale);
			parameters.set("occlusionStrength", source.occlusionStrength);
			setUvParameters(parameters, "albedo", source.baseColorSlot);
			setUvParameters(parameters, "normal", source.normalSlot);
			setUvParameters(parameters, "emissive", source.emissiveSlot);
			setUvParameters(parameters, "occlusion", source.occlusionSlot);
			if (auto result = bindSlot("albedoTex", source.baseColorSlot, true); !result)
				return eos::makeError(result.error().message, result.error().code);
			if (auto result = bindSlot("normalTex", source.normalSlot, false); !result)
				return eos::makeError(result.error().message, result.error().code);
			if (source.emissiveTexture < asset.textures.size()) {
				if (auto result = bindSlot("emissiveTex", source.emissiveSlot, true); !result)
					return eos::makeError(result.error().message, result.error().code);
			} else if (auto result = bindWhiteEmissive(); !result) {
				return eos::makeError(result.error().message, result.error().code);
			}
			if (auto result = bindSlot("occlusionTex", source.occlusionSlot, false); !result)
				return eos::makeError(result.error().message, result.error().code);
		}

		description.parameters = parameters.span();
		description.textureHandles = textureBindings;
		auto handle = renderer.addMaterial(description);
		if (!handle)
			return eos::makeError(handle.error().message, handle.error().code);
		materials.push_back(*handle);
	}

	eos::render::MaterialHandle defaultMaterial;
	const auto ensureDefaultMaterial = [&]() -> eos::Result<eos::render::MaterialHandle> {
		if (defaultMaterial)
			return defaultMaterial;
		const eos::render::TextureLevelView level{kWhite, 1, 1};
		const eos::render::MaterialTexture texture{
			"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
		eos::render::MaterialDesc description;
		description.definition = "lit_pbcel";
		description.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
		auto handle = renderer.addMaterial(description);
		if (!handle)
			return eos::makeError(handle.error().message, handle.error().code);
		defaultMaterial = *handle;
		return defaultMaterial;
	};

	std::vector<eos::render::SkinHandle> skins;
	skins.reserve(asset.skins.size());
	for (size_t index = 0; index < asset.skins.size(); ++index) {
		auto handle = renderer.createSkin();
		if (!handle)
			return eos::makeError(handle.error().message, handle.error().code);
		skins.push_back(*handle);
	}

	GltfScene result;
	result.vrm = asset.vrm.present;
	result.scene.camera.position = asset.bounds.center();
	const eos::math::Vec3f extents = asset.bounds.extents();
	const float radius = std::max({extents.x, extents.y, extents.z});
	result.scene.camera.fovYRadians = eos::math::radians(45.0f);
	const float distance = radius / std::tan(result.scene.camera.fovYRadians * 0.5f) * 1.7f;
	result.scene.camera.position += eos::math::normalize(eos::math::Vec3f{0.6f, 0.35f, 1.0f}) * distance;
	result.scene.camera.target = asset.bounds.center();
	result.scene.camera.ev100 = options.ev100;
	result.scene.lights.keyLight().direction = {0.4f, 0.8f, 0.6f};
	result.scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	result.scene.lights.keyLight().illuminance = 100000.0f;

	if (options.edges) {
		auto group = renderer.createEdgeGroup();
		if (!group)
			return eos::makeError(group.error().message, group.error().code);
		if (auto configured = renderer.configureEdgeGroup(*group, options.edgeGroup); !configured)
			return eos::makeError(configured.error().message, configured.error().code);
		result.edgeGroup = *group;
	}

	result.root = result.scene.create();
	result.nodeEntities.resize(asset.nodeHierarchy.size());
	result.nodeRenderables.resize(asset.nodeHierarchy.size());
	for (size_t index = 0; index < asset.nodeHierarchy.size(); ++index) {
		result.nodeEntities[index] = result.scene.create();
		result.scene.transforms().setLocal(result.nodeEntities[index], asset.nodeHierarchy[index].local);
	}
	for (size_t index = 0; index < asset.nodeHierarchy.size(); ++index) {
		const uint32_t parent = asset.nodeHierarchy[index].parent;
		const eos::render::Entity parentEntity =
			parent < result.nodeEntities.size() ? result.nodeEntities[parent] : result.root;
		result.scene.transforms().setParent(result.nodeEntities[index], parentEntity);
	}

	for (const eos::assets::VrmHumanBone& bone : asset.vrm.humanoid.bones) {
		if (bone.node >= result.nodeEntities.size())
			continue;
		result.humanoidBones.emplace_back(bone.name, result.nodeEntities[bone.node]);
		if (bone.name == "head")
			result.headEntity_ = result.nodeEntities[bone.node];
	}
	result.scene.transforms().update();
	if (result.headEntity_) {
		result.headRestWorldRotation_ = decomposeRotation(result.scene.transforms().world(result.headEntity_));
	}

	for (size_t index = 0; index < asset.skins.size(); ++index) {
		const eos::assets::Skin& skin = asset.skins[index];
		std::vector<eos::render::SkinJoint> joints;
		joints.reserve(skin.joints.size());
		for (size_t joint = 0; joint < skin.joints.size(); ++joint) {
			const uint32_t node = skin.joints[joint];
			if (node >= result.nodeEntities.size() || joint >= skin.inverseBindMatrices.size())
				return eos::makeError("glTF skin references an invalid joint", "eos.scene.gltf");
			joints.push_back({result.nodeEntities[node], skin.inverseBindMatrices[joint]});
		}
		const eos::render::Entity owner = result.scene.create();
		result.scene.transforms().setParent(owner, result.root);
		result.scene.skeletons().add(owner, skins[index], joints);
	}

	for (const eos::assets::RenderNode& node : asset.nodes) {
		if (node.mesh >= meshes.size()) {
			EOS_LOG_WARN("eos.scene.gltf", "skipping primitive '{}': mesh #{} does not exist", node.name, node.mesh);
			continue;
		}
		eos::render::MaterialHandle material;
		if (node.material < materials.size()) {
			material = materials[node.material];
		} else if (node.material == UINT32_MAX) {
			auto ensured = ensureDefaultMaterial();
			if (!ensured)
				return eos::makeError(ensured.error().message, ensured.error().code);
			material = *ensured;
		} else {
			EOS_LOG_WARN(
				"eos.scene.gltf", "skipping primitive '{}': material #{} does not exist", node.name, node.material);
			continue;
		}
		const bool needsSkin = !asset.meshes[node.mesh].joints.empty();
		if (needsSkin && node.skin >= skins.size())
			return eos::makeError("skinned glTF primitive has no skin", "eos.scene.gltf");
		const eos::render::RenderableDesc desc{
			.mesh = meshes[node.mesh],
			.material = material,
			.edgeGroup = result.edgeGroup,
			.skin = node.skin < skins.size() ? skins[node.skin] : eos::render::SkinHandle{},
			.morphWeights = node.morphWeights};
		if (auto valid = renderer.validateRenderable(desc); !valid)
			return eos::makeError(valid.error().message, valid.error().code);
		const eos::render::Entity entity = result.scene.create();
		const uint32_t nodeIndex = node.node;
		if (needsSkin) {
			result.scene.transforms().setParent(entity, result.root);
		} else if (nodeIndex < result.nodeEntities.size()) {
			result.scene.transforms().setParent(entity, result.nodeEntities[nodeIndex]);
		}
		result.scene.renderables().add(entity, desc);
		if (nodeIndex < result.nodeRenderables.size())
			result.nodeRenderables[nodeIndex].push_back(entity);
	}

	result.animations = asset.animations;
	result.springBones_.bind(result.scene, result.nodeEntities, asset.vrm.springBone);
	return result;
}

eos::Result<void> GltfScene::applyAnimation(size_t clipIndex, float time) {
	if (clipIndex >= animations.size())
		return eos::makeError("glTF animation index is out of range", "eos.scene.gltf");
	if (activeClip_ != clipIndex) {
		player_.setClip(animations[clipIndex]);
		activeClip_ = clipIndex;
	}
	if (!bound_) {
		player_.bind(scene, nodeEntities);
		bound_ = true;
	}
	player_.setTime(time);
	player_.apply(scene, nodeEntities);
	const auto samples = player_.lastSamples();
	const auto weights = player_.weights();
	for (const eos::render::AnimationSample& sample : samples) {
		if (sample.path != eos::AnimationPath::Weights || sample.node >= nodeRenderables.size())
			continue;
		for (const eos::render::Entity entity : nodeRenderables[sample.node]) {
			eos::render::Renderable* renderable = scene.renderables().get(entity);
			if (renderable == nullptr)
				continue;
			renderable->morphWeights.assign(
				weights.begin() + sample.weightOffset, weights.begin() + sample.weightOffset + sample.weightCount);
		}
	}
	scene.transforms().update();
	return {};
}

eos::render::Entity GltfScene::humanoidBone(std::string_view name) const noexcept {
	for (const auto& entry : humanoidBones)
		if (entry.first == name)
			return entry.second;
	return {};
}

eos::math::Vec3f GltfScene::headForward() const {
	if (!headEntity_)
		return {0.0f, 0.0f, 1.0f};
	const eos::math::Mat4f world = scene.transforms().world(headEntity_);
	const eos::math::Quat relative =
		eos::math::normalize(decomposeRotation(world) * eos::math::conjugate(headRestWorldRotation_));
	const eos::math::Vec3f forward = eos::math::rotate(relative, {0.0f, 0.0f, 1.0f});
	const float length = eos::math::length(forward);
	return length > 1.0e-8f ? forward / length : eos::math::Vec3f{0.0f, 0.0f, 1.0f};
}

eos::math::Vec3f GltfScene::headRight() const {
	if (!headEntity_)
		return {-1.0f, 0.0f, 0.0f};
	const eos::math::Mat4f world = scene.transforms().world(headEntity_);
	const eos::math::Quat relative =
		eos::math::normalize(decomposeRotation(world) * eos::math::conjugate(headRestWorldRotation_));
	const eos::math::Vec3f right = eos::math::rotate(relative, {-1.0f, 0.0f, 0.0f});
	const float length = eos::math::length(right);
	return length > 1.0e-8f ? right / length : eos::math::Vec3f{-1.0f, 0.0f, 0.0f};
}

} // namespace eos::scene
