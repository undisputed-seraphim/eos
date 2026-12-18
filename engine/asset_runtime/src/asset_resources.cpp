#include "eos/asset_runtime/asset_resources.h"

#include <algorithm>
#include <map>
#include <utility>

#include "eos/core/log.h"

#include "lit_mtoon_params.h"
#include "lit_pbcel_params.h"
#include "lit_unlit_params.h"

namespace eos::asset_runtime {
namespace {

constexpr uint8_t kWhite[4] = {255, 255, 255, 255};

void setUvParameters(
	eos::render::MaterialParameterList& parameters,
	std::string_view uvName,
	std::string_view rotationName,
	const eos::assets::TextureSlot& slot) {
	if (slot.texture == UINT32_MAX)
		return;
	parameters.set(
		std::string(uvName),
		eos::math::Vec4f{
			slot.transform.offset.x, slot.transform.offset.y, slot.transform.scale.x, slot.transform.scale.y});
	parameters.set(
		std::string(rotationName),
		eos::math::Vec4f{slot.transform.rotation, static_cast<float>(slot.texCoord), 0.0f, 0.0f});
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

AssetResources::~AssetResources() { release(); }

AssetResources::AssetResources(AssetResources&& other) noexcept
	: renderer_(std::exchange(other.renderer_, nullptr))
	, meshes_(std::move(other.meshes_))
	, materials_(std::move(other.materials_))
	, textures_(std::move(other.textures_))
	, defaultMaterial_(other.defaultMaterial_)
	, nodes_(std::move(other.nodes_))
	, skins_(std::move(other.skins_))
	, renderNodes_(std::move(other.renderNodes_))
	, morphTargets_(std::move(other.morphTargets_))
	, animations_(std::move(other.animations_))
	, humanoidBones_(std::move(other.humanoidBones_))
	, headNode_(other.headNode_)
	, springBone_(std::move(other.springBone_))
	, bounds_(other.bounds_)
	, vrm_(other.vrm_) {
	other.defaultMaterial_ = {};
	other.headNode_ = UINT32_MAX;
}

AssetResources& AssetResources::operator=(AssetResources&& other) noexcept {
	if (this == &other)
		return *this;
	release();
	renderer_ = std::exchange(other.renderer_, nullptr);
	meshes_ = std::move(other.meshes_);
	materials_ = std::move(other.materials_);
	textures_ = std::move(other.textures_);
	defaultMaterial_ = other.defaultMaterial_;
	nodes_ = std::move(other.nodes_);
	skins_ = std::move(other.skins_);
	renderNodes_ = std::move(other.renderNodes_);
	morphTargets_ = std::move(other.morphTargets_);
	animations_ = std::move(other.animations_);
	humanoidBones_ = std::move(other.humanoidBones_);
	headNode_ = other.headNode_;
	springBone_ = std::move(other.springBone_);
	bounds_ = other.bounds_;
	vrm_ = other.vrm_;
	other.defaultMaterial_ = {};
	other.headNode_ = UINT32_MAX;
	return *this;
}

void AssetResources::release() noexcept {
	if (renderer_ == nullptr)
		return;
	// Materials retain texture references; drop materials first, then caller
	// texture references, then meshes.
	for (const auto material : materials_)
		(void)renderer_->destroyMaterial(material);
	if (defaultMaterial_)
		(void)renderer_->destroyMaterial(defaultMaterial_);
	for (const auto texture : textures_)
		(void)renderer_->releaseTexture(texture);
	for (const auto mesh : meshes_)
		(void)renderer_->destroyMesh(mesh);
	renderer_ = nullptr;
	meshes_.clear();
	materials_.clear();
	textures_.clear();
	defaultMaterial_ = {};
	nodes_.clear();
	skins_.clear();
	renderNodes_.clear();
	morphTargets_.clear();
	animations_.clear();
	humanoidBones_.clear();
	headNode_ = UINT32_MAX;
	springBone_ = {};
	bounds_ = eos::math::AABB::empty();
	vrm_ = false;
}

Result<AssetResources> upload(eos::render::Renderer& renderer, const eos::assets::GltfAsset& asset) {
	if (asset.nodes.empty() || asset.meshes.empty())
		return makeError("glTF has no renderable mesh", "eos.asset_runtime");

	AssetResources resources;
	resources.renderer_ = &renderer;
	resources.vrm_ = asset.vrm.present;
	resources.bounds_ = asset.bounds;

	std::map<std::pair<uint32_t, bool>, eos::world::TextureHandle> textureCache;
	const auto textureHandle = [&](uint32_t index, bool srgb) -> Result<eos::world::TextureHandle> {
		const auto key = std::make_pair(index, srgb);
		if (const auto found = textureCache.find(key); found != textureCache.end())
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
			return makeError("asset texture has no levels", "eos.asset_runtime");
		eos::render::MaterialTexture description;
		description.name = "texture";
		description.levels = levels;
		description.srgb = srgb;
		auto created = renderer.addTexture(description);
		if (!created)
			return makeError(created.error().message, created.error().code);
		resources.textures_.push_back(*created);
		textureCache.emplace(key, *created);
		return *created;
	};

	for (const eos::assets::Mesh& mesh : asset.meshes) {
		// Sparse half-precision morph runs are built once at asset upload and
		// then owned by the mesh registry; no dense delta mirror is kept.
		std::vector<std::vector<eos::render::PackedMorphDelta>> packedTargets;
		std::vector<eos::render::SparseMorphTargetDesc> sparseTargets;
		packedTargets.reserve(mesh.morphTargets.size());
		for (const eos::assets::MorphTarget& target : mesh.morphTargets) {
			auto packed = eos::render::buildSparseMorphTarget(target.positions, target.normals, target.tangents);
			if (!packed)
				return makeError(packed.error().message, packed.error().code);
			packedTargets.push_back(std::move(*packed));
		}
		sparseTargets.reserve(packedTargets.size());
		for (const std::vector<eos::render::PackedMorphDelta>& target : packedTargets)
			sparseTargets.push_back({std::span<const eos::render::PackedMorphDelta>(target.data(), target.size())});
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
		desc.sparseMorphTargets = sparseTargets;
		desc.morphWeights = mesh.morphWeights;
		desc.indices = mesh.indices;
		auto handle = renderer.addMesh(desc);
		if (!handle)
			return makeError(handle.error().message, handle.error().code);
		resources.meshes_.push_back(*handle);
	}

	for (const eos::assets::Material& source : asset.materials) {
		const bool isMtoon = source.mtoon.present;
		std::vector<eos::render::MaterialTextureBinding> textureBindings;
		eos::render::MaterialParameterList parameters;
		const auto bindSlot =
			[&](std::string_view name, const eos::assets::TextureSlot& slot, bool srgb) -> Result<void> {
			if (slot.texture == UINT32_MAX)
				return {};
			if (slot.texture >= asset.textures.size())
				return makeError("material references an invalid texture", "eos.asset_runtime");
			auto handle = textureHandle(slot.texture, srgb);
			if (!handle)
				return makeError(handle.error().message, handle.error().code);
			textureBindings.push_back({name, *handle});
			return {};
		};
		const auto bindWhiteEmissive = [&]() -> Result<void> {
			if (source.emissiveSlot.texture < asset.textures.size())
				return {};
			if (source.emissive.x <= 0.0f && source.emissive.y <= 0.0f && source.emissive.z <= 0.0f)
				return {};
			const bool srgb = isMtoon ? eos::builtin::lit_mtoon::texture::emissiveTexSrgb
									  : eos::builtin::lit_pbcel::texture::emissiveTexSrgb;
			auto handle = textureHandle(UINT32_MAX, srgb);
			if (!handle)
				return makeError(handle.error().message, handle.error().code);
			const std::string_view name =
				isMtoon ? eos::builtin::lit_mtoon::texture::emissiveTex : eos::builtin::lit_pbcel::texture::emissiveTex;
			textureBindings.push_back({name, *handle});
			return {};
		};

		eos::render::MaterialDesc description;
		description.definition =
			isMtoon ? eos::builtin::lit_mtoon::kDefinition
					: (source.unlit ? eos::builtin::lit_unlit::kDefinition : eos::builtin::lit_pbcel::kDefinition);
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
				eos::builtin::lit_mtoon::parameter::shadeColor,
				eos::math::Vec4f{mtoon.shadeColorFactor.x, mtoon.shadeColorFactor.y, mtoon.shadeColorFactor.z, 1.0f});
			parameters.set(eos::builtin::lit_mtoon::parameter::shadingShift, mtoon.shadingShiftFactor);
			parameters.set(eos::builtin::lit_mtoon::parameter::shadingToony, mtoon.shadingToonyFactor);
			parameters.set(eos::builtin::lit_mtoon::parameter::giEqualization, mtoon.giEqualizationFactor);
			parameters.set(
				eos::builtin::lit_mtoon::parameter::rimColor,
				eos::math::Vec4f{
					mtoon.parametricRimColorFactor.x,
					mtoon.parametricRimColorFactor.y,
					mtoon.parametricRimColorFactor.z,
					1.0f});
			parameters.set(eos::builtin::lit_mtoon::parameter::rimFresnelPower, mtoon.parametricRimFresnelPowerFactor);
			parameters.set(eos::builtin::lit_mtoon::parameter::rimLift, mtoon.parametricRimLiftFactor);
			parameters.set(eos::builtin::lit_mtoon::parameter::rimLightingMix, mtoon.rimLightingMixFactor);
			const bool hasMatcap = mtoon.matcapTexture.texture < asset.textures.size();
			parameters.set(
				eos::builtin::lit_mtoon::parameter::matcapColor,
				eos::math::Vec4f{mtoon.matcapFactor.x, mtoon.matcapFactor.y, mtoon.matcapFactor.z, 1.0f});
			parameters.set(eos::builtin::lit_mtoon::parameter::matcapIntensity, hasMatcap ? 1.0f : 0.0f);
			parameters.set(eos::builtin::lit_mtoon::parameter::emissive, eos::math::Vec4f{source.emissive, 1.0f});
			parameters.set(eos::builtin::lit_mtoon::parameter::normalScale, source.normalScale);
			parameters.set(eos::builtin::lit_mtoon::parameter::occlusionStrength, source.occlusionStrength);
			parameters.set(eos::builtin::lit_mtoon::parameter::nonPhysical, 0.0f);
			parameters.set(eos::builtin::lit_mtoon::parameter::keyLightNormalization, 0.0f);
			parameters.set(
				eos::builtin::lit_mtoon::parameter::outlineColor,
				eos::math::Vec4f{
					mtoon.outlineColorFactor.x, mtoon.outlineColorFactor.y, mtoon.outlineColorFactor.z, 1.0f});
			parameters.set(
				eos::builtin::lit_mtoon::parameter::outlineWidth,
				mtoon.outlineWidthMode == eos::assets::OutlineWidthMode::None ? 0.0f : mtoon.outlineWidthFactor);
			parameters.set(
				eos::builtin::lit_mtoon::parameter::outlineWidthMode,
				mtoon.outlineWidthMode == eos::assets::OutlineWidthMode::ScreenCoordinates ? 1.0f : 0.0f);
			parameters.set(eos::builtin::lit_mtoon::parameter::outlineNormalSource, 1.0f);
			parameters.set(eos::builtin::lit_mtoon::parameter::outlineLightingMix, mtoon.outlineLightingMixFactor);
			parameters.set(
				eos::builtin::lit_mtoon::parameter::shadingShiftTextureScale, mtoon.shadingShiftTextureScale);
			// M2 fixes UV animation at t=0: scroll/rotation phases are zero.
			setUvParameters(
				parameters,
				eos::builtin::lit_mtoon::parameter::albedoUv,
				eos::builtin::lit_mtoon::parameter::albedoUvRotSet,
				source.baseColorSlot);
			setUvParameters(
				parameters,
				eos::builtin::lit_mtoon::parameter::normalUv,
				eos::builtin::lit_mtoon::parameter::normalUvRotSet,
				source.normalSlot);
			setUvParameters(
				parameters,
				eos::builtin::lit_mtoon::parameter::shadeMultiplyUv,
				eos::builtin::lit_mtoon::parameter::shadeMultiplyUvRotSet,
				mtoon.shadeMultiplyTexture);
			setUvParameters(
				parameters,
				eos::builtin::lit_mtoon::parameter::shadingShiftUv,
				eos::builtin::lit_mtoon::parameter::shadingShiftUvRotSet,
				mtoon.shadingShiftTexture);
			setUvParameters(
				parameters,
				eos::builtin::lit_mtoon::parameter::rimMultiplyUv,
				eos::builtin::lit_mtoon::parameter::rimMultiplyUvRotSet,
				mtoon.rimMultiplyTexture);
			setUvParameters(
				parameters,
				eos::builtin::lit_mtoon::parameter::matcapUv,
				eos::builtin::lit_mtoon::parameter::matcapUvRotSet,
				mtoon.matcapTexture);
			setUvParameters(
				parameters,
				eos::builtin::lit_mtoon::parameter::outlineWidthMultiplyUv,
				eos::builtin::lit_mtoon::parameter::outlineWidthMultiplyUvRotSet,
				mtoon.outlineWidthMultiplyTexture);
			setUvParameters(
				parameters,
				eos::builtin::lit_mtoon::parameter::occlusionUv,
				eos::builtin::lit_mtoon::parameter::occlusionUvRotSet,
				source.occlusionSlot);
			setUvParameters(
				parameters,
				eos::builtin::lit_mtoon::parameter::emissiveUv,
				eos::builtin::lit_mtoon::parameter::emissiveUvRotSet,
				source.emissiveSlot);
			if (auto result = bindSlot(
					eos::builtin::lit_mtoon::texture::albedoTex,
					source.baseColorSlot,
					eos::builtin::lit_mtoon::texture::albedoTexSrgb);
				!result)
				return makeError(result.error().message, result.error().code);
			if (auto result = bindSlot(
					eos::builtin::lit_mtoon::texture::normalTex,
					source.normalSlot,
					eos::builtin::lit_mtoon::texture::normalTexSrgb);
				!result)
				return makeError(result.error().message, result.error().code);
			if (auto result = bindSlot(
					eos::builtin::lit_mtoon::texture::shadeMultiplyTex,
					mtoon.shadeMultiplyTexture,
					eos::builtin::lit_mtoon::texture::shadeMultiplyTexSrgb);
				!result)
				return makeError(result.error().message, result.error().code);
			if (auto result = bindSlot(
					eos::builtin::lit_mtoon::texture::shadingShiftTex,
					mtoon.shadingShiftTexture,
					eos::builtin::lit_mtoon::texture::shadingShiftTexSrgb);
				!result)
				return makeError(result.error().message, result.error().code);
			if (auto result = bindSlot(
					eos::builtin::lit_mtoon::texture::rimMultiplyTex,
					mtoon.rimMultiplyTexture,
					eos::builtin::lit_mtoon::texture::rimMultiplyTexSrgb);
				!result)
				return makeError(result.error().message, result.error().code);
			if (auto result = bindSlot(
					eos::builtin::lit_mtoon::texture::matcapTex,
					mtoon.matcapTexture,
					eos::builtin::lit_mtoon::texture::matcapTexSrgb);
				!result)
				return makeError(result.error().message, result.error().code);
			if (auto result = bindSlot(
					eos::builtin::lit_mtoon::texture::outlineWidthMultiplyTex,
					mtoon.outlineWidthMultiplyTexture,
					eos::builtin::lit_mtoon::texture::outlineWidthMultiplyTexSrgb);
				!result)
				return makeError(result.error().message, result.error().code);
			if (auto result = bindSlot(
					eos::builtin::lit_mtoon::texture::occlusionTex,
					source.occlusionSlot,
					eos::builtin::lit_mtoon::texture::occlusionTexSrgb);
				!result)
				return makeError(result.error().message, result.error().code);
			if (source.emissiveSlot.texture < asset.textures.size()) {
				if (auto result = bindSlot(
						eos::builtin::lit_mtoon::texture::emissiveTex,
						source.emissiveSlot,
						eos::builtin::lit_mtoon::texture::emissiveTexSrgb);
					!result)
					return makeError(result.error().message, result.error().code);
			} else if (auto result = bindWhiteEmissive(); !result) {
				return makeError(result.error().message, result.error().code);
			}
		} else {
			parameters.set(eos::builtin::lit_pbcel::parameter::emissive, eos::math::Vec4f{source.emissive, 1.0f});
			parameters.set(eos::builtin::lit_pbcel::parameter::normalScale, source.normalScale);
			parameters.set(eos::builtin::lit_pbcel::parameter::occlusionStrength, source.occlusionStrength);
			setUvParameters(
				parameters,
				eos::builtin::lit_pbcel::parameter::albedoUv,
				eos::builtin::lit_pbcel::parameter::albedoUvRotSet,
				source.baseColorSlot);
			setUvParameters(
				parameters,
				eos::builtin::lit_pbcel::parameter::normalUv,
				eos::builtin::lit_pbcel::parameter::normalUvRotSet,
				source.normalSlot);
			setUvParameters(
				parameters,
				eos::builtin::lit_pbcel::parameter::emissiveUv,
				eos::builtin::lit_pbcel::parameter::emissiveUvRotSet,
				source.emissiveSlot);
			setUvParameters(
				parameters,
				eos::builtin::lit_pbcel::parameter::occlusionUv,
				eos::builtin::lit_pbcel::parameter::occlusionUvRotSet,
				source.occlusionSlot);
			if (auto result = bindSlot(
					eos::builtin::lit_pbcel::texture::albedoTex,
					source.baseColorSlot,
					eos::builtin::lit_pbcel::texture::albedoTexSrgb);
				!result)
				return makeError(result.error().message, result.error().code);
			if (auto result = bindSlot(
					eos::builtin::lit_pbcel::texture::normalTex,
					source.normalSlot,
					eos::builtin::lit_pbcel::texture::normalTexSrgb);
				!result)
				return makeError(result.error().message, result.error().code);
			if (source.emissiveSlot.texture < asset.textures.size()) {
				if (auto result = bindSlot(
						eos::builtin::lit_pbcel::texture::emissiveTex,
						source.emissiveSlot,
						eos::builtin::lit_pbcel::texture::emissiveTexSrgb);
					!result)
					return makeError(result.error().message, result.error().code);
			} else if (auto result = bindWhiteEmissive(); !result) {
				return makeError(result.error().message, result.error().code);
			}
			if (auto result = bindSlot(
					eos::builtin::lit_pbcel::texture::occlusionTex,
					source.occlusionSlot,
					eos::builtin::lit_pbcel::texture::occlusionTexSrgb);
				!result)
				return makeError(result.error().message, result.error().code);
		}

		description.parameters = parameters.span();
		description.textureHandles = textureBindings;
		auto handle = renderer.addMaterial(description);
		if (!handle)
			return makeError(handle.error().message, handle.error().code);
		resources.materials_.push_back(*handle);
	}

	const auto ensureDefaultMaterial = [&]() -> Result<eos::world::MaterialHandle> {
		if (resources.defaultMaterial_)
			return resources.defaultMaterial_;
		const eos::render::TextureLevelView level{kWhite, 1, 1};
		const eos::render::MaterialTexture texture{
			"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
		eos::render::MaterialDesc description;
		description.definition = eos::builtin::lit_pbcel::kDefinition;
		description.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
		auto handle = renderer.addMaterial(description);
		if (!handle)
			return makeError(handle.error().message, handle.error().code);
		resources.defaultMaterial_ = *handle;
		return resources.defaultMaterial_;
	};

	resources.nodes_.reserve(asset.nodeHierarchy.size());
	for (const eos::assets::Node& node : asset.nodeHierarchy) {
		NodeTemplate target;
		target.name = node.name;
		target.parent = node.parent;
		target.local = node.local;
		resources.nodes_.push_back(std::move(target));
	}

	resources.skins_.reserve(asset.skins.size());
	for (const eos::assets::Skin& skin : asset.skins) {
		SkinTemplate target;
		target.name = skin.name;
		target.joints = skin.joints;
		target.inverseBindMatrices = skin.inverseBindMatrices;
		resources.skins_.push_back(std::move(target));
	}

	for (const eos::assets::RenderNode& node : asset.nodes) {
		if (node.mesh >= resources.meshes_.size()) {
			EOS_LOG_WARN("eos.asset_runtime", "skipping primitive '{}': mesh #{} does not exist", node.name, node.mesh);
			continue;
		}
		eos::world::MaterialHandle material;
		if (node.material < resources.materials_.size()) {
			material = resources.materials_[node.material];
		} else if (node.material == UINT32_MAX) {
			auto ensured = ensureDefaultMaterial();
			if (!ensured)
				return makeError(ensured.error().message, ensured.error().code);
			material = *ensured;
		} else {
			EOS_LOG_WARN(
				"eos.asset_runtime", "skipping primitive '{}': material #{} does not exist", node.name, node.material);
			continue;
		}
		if (node.skin < resources.skins_.size() &&
			resources.skins_[node.skin].joints.size() != resources.skins_[node.skin].inverseBindMatrices.size()) {
			return makeError("glTF skin joint count does not match inverse bind matrices", "eos.asset_runtime");
		}
		RenderTemplate target;
		target.name = node.name;
		target.node = node.node;
		target.mesh = resources.meshes_[node.mesh];
		target.material = material;
		target.skin = node.skin;
		target.morphWeights = node.morphWeights;
		resources.renderNodes_.push_back(std::move(target));
	}

	{
		std::map<uint32_t, std::vector<float>> baseWeights;
		for (const RenderTemplate& renderNode : resources.renderNodes_) {
			if (renderNode.node >= resources.nodes_.size())
				continue;
			const size_t count = renderNode.morphWeights.size();
			if (count == 0)
				continue;
			auto& weights = baseWeights[renderNode.node];
			if (weights.size() < count) {
				weights.resize(count, 0.0f);
				for (size_t target = 0; target < count; ++target)
					weights[target] = renderNode.morphWeights[target];
			}
		}
		for (const auto& [node, weights] : baseWeights)
			for (size_t target = 0; target < weights.size(); ++target)
				resources.morphTargets_.push_back({node, static_cast<uint32_t>(target), weights[target]});
	}

	resources.animations_ = asset.animations;

	if (asset.vrm.present) {
		for (const eos::assets::VrmHumanBone& bone : asset.vrm.humanoid.bones) {
			if (bone.node >= resources.nodes_.size())
				continue;
			resources.humanoidBones_.push_back({bone.name, bone.node});
			if (bone.name == "head")
				resources.headNode_ = bone.node;
		}
		for (const eos::assets::VrmSpringCollider& source : asset.vrm.springBone.colliders) {
			eos::world::SpringCollider collider;
			collider.node = source.node;
			collider.shape = source.shape == eos::assets::VrmColliderShape::Capsule
								 ? eos::world::SpringColliderShape::Capsule
								 : eos::world::SpringColliderShape::Sphere;
			collider.offset = source.offset;
			collider.tail = source.tail;
			collider.radius = source.radius;
			resources.springBone_.colliders.push_back(collider);
		}
		for (const eos::assets::VrmSpringColliderGroup& source : asset.vrm.springBone.colliderGroups) {
			eos::world::SpringColliderGroup group;
			group.colliders = source.colliders;
			resources.springBone_.colliderGroups.push_back(std::move(group));
		}
		for (const eos::assets::VrmSpring& source : asset.vrm.springBone.springs) {
			eos::world::Spring spring;
			spring.name = source.name;
			spring.center = source.center;
			spring.colliderGroups = source.colliderGroups;
			for (const eos::assets::VrmSpringJoint& jointSource : source.joints) {
				eos::world::SpringJoint joint;
				joint.node = jointSource.node;
				joint.hitRadius = jointSource.hitRadius;
				joint.stiffness = jointSource.stiffness;
				joint.gravityPower = jointSource.gravityPower;
				joint.gravityDir = jointSource.gravityDir;
				joint.dragForce = jointSource.dragForce;
				spring.joints.push_back(joint);
			}
			resources.springBone_.springs.push_back(std::move(spring));
		}
	}
	return resources;
}

} // namespace eos::asset_runtime
