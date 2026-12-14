#include "eos/scene/gltf_scene.h"

#include <algorithm>
#include <vector>

namespace eos::scene {
namespace {

constexpr uint8_t kWhite[4] = {255, 255, 255, 255};

} // namespace

eos::Result<GltfScene>
instantiateGltf(eos::render::Renderer& renderer, const eos::assets::GltfAsset& asset, float ev100) {
	if (asset.nodes.empty() || asset.meshes.empty())
		return eos::makeError("glTF has no renderable mesh", "eos.scene.gltf");

	std::vector<eos::render::MeshHandle> meshes;
	meshes.reserve(asset.meshes.size());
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
	for (std::size_t materialIndex = 0; materialIndex < asset.materials.size(); ++materialIndex) {
		const eos::assets::Material& source = asset.materials[materialIndex];
		std::vector<eos::render::TextureLevelView> baseLevels;
		std::vector<eos::render::TextureLevelView> normalLevels;
		std::vector<eos::render::TextureLevelView> emissiveLevels;
		std::vector<eos::render::TextureLevelView> occlusionLevels;
		std::vector<eos::render::MaterialTexture> textures;
		const eos::render::TextureLevelView whiteEmissiveLevel{kWhite, 1, 1};

		const auto addTexture = [&](std::string_view name,
									uint32_t textureIndex,
									bool srgb,
									std::vector<eos::render::TextureLevelView>& levels) {
			if (textureIndex >= asset.textures.size())
				return;
			const eos::assets::Texture& texture = asset.textures[textureIndex];
			levels.reserve(texture.levels.size());
			for (const eos::assets::TextureLevel& level : texture.levels)
				levels.push_back({level.rgba8.data(), level.width, level.height});
			textures.push_back({name, levels, srgb});
		};

		if (source.baseColorTexture < asset.textures.size()) {
			addTexture("albedoTex", source.baseColorTexture, asset.textures[source.baseColorTexture].srgb, baseLevels);
		}
		addTexture("normalTex", source.normalTexture, false, normalLevels);
		if (source.emissiveTexture < asset.textures.size()) {
			addTexture("emissiveTex", source.emissiveTexture, true, emissiveLevels);
		} else if (source.emissive.x > 0.0f || source.emissive.y > 0.0f || source.emissive.z > 0.0f) {
			// A factor-only emissive material needs a white map so the factor
			// reaches the shader; the default emissive map is black.
			textures.push_back(
				{"emissiveTex", std::span<const eos::render::TextureLevelView>(&whiteEmissiveLevel, 1), true});
		}
		addTexture("occlusionTex", source.occlusionTexture, false, occlusionLevels);

		eos::render::MaterialDesc description;
		description.definition = "lit_pbcel";
		description.baseColor = source.baseColor;
		description.alphaCutoff = source.alphaMode == eos::assets::AlphaMode::Mask ? source.alphaCutoff : 0.0f;
		description.doubleSided = source.doubleSided;
		eos::render::MaterialParameterList parameters;
		parameters.set("emissive", eos::math::Vec4f{source.emissive, 1.0f});
		parameters.set("normalScale", source.normalScale);
		parameters.set("occlusionStrength", source.occlusionStrength);
		description.parameters = parameters.span();
		if (source.alphaMode == eos::assets::AlphaMode::Blend) {
			description.overrideBlend = true;
			description.blend = eos::material::BlendMode::Alpha;
		}
		description.textures = std::span<const eos::render::MaterialTexture>(textures);
		auto handle = renderer.addMaterial(description);
		if (!handle)
			return eos::makeError(handle.error().message, handle.error().code);
		materials.push_back(*handle);
	}

	eos::render::MaterialHandle defaultMaterial;
	if (asset.materials.empty()) {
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
	}

	std::vector<eos::render::SkinHandle> skins;
	skins.reserve(asset.skins.size());
	for (size_t index = 0; index < asset.skins.size(); ++index) {
		auto handle = renderer.createSkin();
		if (!handle)
			return eos::makeError(handle.error().message, handle.error().code);
		skins.push_back(*handle);
	}

	GltfScene result;
	result.scene.camera.position = asset.bounds.center();
	const eos::math::Vec3f extents = asset.bounds.extents();
	const float radius = std::max({extents.x, extents.y, extents.z});
	result.scene.camera.fovYRadians = eos::math::radians(45.0f);
	const float distance = radius / std::tan(result.scene.camera.fovYRadians * 0.5f) * 1.7f;
	result.scene.camera.position += eos::math::normalize(eos::math::Vec3f{0.6f, 0.35f, 1.0f}) * distance;
	result.scene.camera.target = asset.bounds.center();
	result.scene.camera.ev100 = ev100;
	result.scene.lights.keyLight().direction = {0.4f, 0.8f, 0.6f};
	result.scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	result.scene.lights.keyLight().illuminance = 100000.0f;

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
		const eos::render::MaterialHandle material =
			node.material < materials.size() ? materials[node.material] : defaultMaterial;
		if (node.mesh >= meshes.size() || !material)
			continue;
		const bool needsSkin = !asset.meshes[node.mesh].joints.empty();
		if (needsSkin && node.skin >= skins.size())
			return eos::makeError("skinned glTF primitive has no skin", "eos.scene.gltf");
		const eos::render::RenderableDesc desc{
			.mesh = node.mesh,
			.material = material.index,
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
	const auto samples = player_.sample();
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
	return {};
}

} // namespace eos::scene
