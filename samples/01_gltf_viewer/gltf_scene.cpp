#include "gltf_scene.h"

#include <algorithm>
#include <vector>

#include "eos/core/log.h"

namespace eos::samples {
namespace {

constexpr uint8_t kWhite[4] = {255, 255, 255, 255};

} // namespace

eos::Result<GltfScene>
buildGltfScene(eos::render::Renderer& renderer, const eos::assets::GltfAsset& asset, float ev100) {
	if (asset.nodes.empty() || asset.meshes.empty())
		return eos::makeError("glTF has no renderable mesh", "eos.samples.gltf");

	std::vector<eos::render::MeshHandle> meshes;
	meshes.reserve(asset.meshes.size());
	for (const eos::assets::Mesh& mesh : asset.meshes) {
		std::vector<eos::render::Vertex> vertices;
		vertices.reserve(mesh.vertices.size());
		for (const eos::assets::MeshVertex& vertex : mesh.vertices) {
			vertices.push_back({
				vertex.position,
				vertex.normal,
				vertex.uv,
			});
		}
		auto handle = renderer.addMesh(vertices, mesh.indices);
		if (!handle)
			return eos::makeError(handle.error().message, handle.error().code);
		meshes.push_back(*handle);
	}

	std::vector<eos::render::MaterialHandle> materials;
	materials.reserve(asset.materials.size());
	for (std::size_t materialIndex = 0; materialIndex < asset.materials.size(); ++materialIndex) {
		const eos::assets::Material& source = asset.materials[materialIndex];
		if (source.alphaMode == eos::assets::AlphaMode::Blend) {
			EOS_LOG_WARN(
				"eos.samples.gltf",
				"material {} uses alphaMode BLEND; M1 renders it opaque until alpha blend lands in M2",
				materialIndex);
		}
		std::vector<eos::render::TextureLevelView> levels;
		bool srgb = true;
		if (source.baseColorTexture < asset.textures.size()) {
			const eos::assets::Texture& texture = asset.textures[source.baseColorTexture];
			srgb = texture.srgb;
			levels.reserve(texture.levels.size());
			for (const eos::assets::TextureLevel& level : texture.levels)
				levels.push_back({level.rgba8.data(), level.width, level.height});
		} else {
			levels.push_back({kWhite, 1, 1});
		}

		const eos::render::MaterialTexture texture{
			"albedoTex", std::span<const eos::render::TextureLevelView>(levels), srgb};
		eos::render::MaterialDesc description;
		description.definition = "lit_default";
		description.variant = 1;
		description.baseColor = source.baseColor;
		description.alphaCutoff = source.alphaMode == eos::assets::AlphaMode::Mask ? source.alphaCutoff : 0.0f;
		description.doubleSided = source.doubleSided;
		description.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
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
		description.definition = "lit_default";
		description.variant = 1;
		description.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
		auto handle = renderer.addMaterial(description);
		if (!handle)
			return eos::makeError(handle.error().message, handle.error().code);
		defaultMaterial = *handle;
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
	result.scene.light.direction = {0.4f, 0.8f, 0.6f};
	result.scene.light.color = {1.0f, 0.96f, 0.9f};
	result.scene.light.illuminance = 100000.0f;

	for (const eos::assets::RenderNode& node : asset.nodes) {
		const eos::render::MaterialHandle material =
			node.material < materials.size() ? materials[node.material] : defaultMaterial;
		if (node.mesh >= meshes.size() || !material)
			continue;
		const eos::render::Entity entity = result.scene.create();
		result.scene.transforms().setLocal(entity, node.transform);
		result.scene.renderables().add(entity, {.mesh = node.mesh, .material = material.index});
	}

	result.view.camera = result.scene.camera;
	return result;
}

} // namespace eos::samples
