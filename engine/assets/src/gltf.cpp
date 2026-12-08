#include "eos/assets/gltf.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "cgltf.h"
#include "stb_image.h"

namespace eos::assets {
namespace {

struct CgltfGuard {
	cgltf_data* data = nullptr;
	~CgltfGuard() {
		if (data != nullptr)
			cgltf_free(data);
	}
};

[[nodiscard]] std::string baseDirectory(std::string_view path) {
	const size_t slash = path.find_last_of("/\\");
	if (slash == std::string_view::npos)
		return {};
	return std::string(path.substr(0, slash + 1));
}

[[nodiscard]] bool readFile(const std::string& path, std::vector<uint8_t>& out) {
	std::ifstream file(path, std::ios::binary | std::ios::ate);
	if (!file)
		return false;
	const std::streamoff size = file.tellg();
	if (size < 0)
		return false;
	out.resize(static_cast<size_t>(size));
	file.seekg(0, std::ios::beg);
	if (!out.empty())
		file.read(reinterpret_cast<char*>(out.data()), size);
	return static_cast<bool>(file);
}

[[nodiscard]] int base64Value(char c) noexcept {
	if (c >= 'A' && c <= 'Z')
		return c - 'A';
	if (c >= 'a' && c <= 'z')
		return c - 'a' + 26;
	if (c >= '0' && c <= '9')
		return c - '0' + 52;
	if (c == '+')
		return 62;
	if (c == '/')
		return 63;
	return -1;
}

[[nodiscard]] std::vector<uint8_t> decodeBase64(std::string_view text) {
	std::vector<uint8_t> out;
	out.reserve(text.size() * 3 / 4);
	int buffer = 0;
	int bits = 0;
	for (char c : text) {
		if (c == '=')
			break;
		const int value = base64Value(c);
		if (value < 0)
			continue;
		buffer = (buffer << 6) | value;
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			out.push_back(static_cast<uint8_t>((buffer >> bits) & 0xFF));
		}
	}
	return out;
}

[[nodiscard]] std::vector<uint8_t> loadImageBytes(const std::string& base, const cgltf_image& image) {
	if (image.buffer_view != nullptr) {
		const cgltf_buffer_view& view = *image.buffer_view;
		const cgltf_buffer& buffer = *view.buffer;
		const auto* data = static_cast<const uint8_t*>(buffer.data);
		if (data == nullptr)
			return {};
		return std::vector<uint8_t>(data + view.offset, data + view.offset + view.size);
	}
	if (image.uri == nullptr)
		return {};
	const std::string uri = image.uri;
	if (uri.rfind("data:", 0) == 0) {
		const size_t comma = uri.find(',');
		if (comma == std::string::npos)
			return {};
		return decodeBase64(std::string_view(uri).substr(comma + 1));
	}
	std::vector<uint8_t> bytes;
	if (!readFile(base + uri, bytes))
		return {};
	return bytes;
}

[[nodiscard]] bool readAccessorFloat(const cgltf_accessor& accessor, cgltf_size index, float* out, cgltf_size count) {
	return cgltf_accessor_read_float(&accessor, index, out, count) != 0;
}

} // namespace

Result<GltfAsset> loadGltf(std::string_view path) {
	const std::string pathString(path);
	const std::string base = baseDirectory(path);

	cgltf_options options{};
	CgltfGuard guard;
	cgltf_result result = cgltf_parse_file(&options, pathString.c_str(), &guard.data);
	if (result != cgltf_result_success) {
		return makeError(
			"cgltf_parse_file failed (" + std::to_string(static_cast<int>(result)) + "): " + pathString, "eos.assets");
	}
	result = cgltf_load_buffers(&options, guard.data, pathString.c_str());
	if (result != cgltf_result_success) {
		return makeError(
			"cgltf_load_buffers failed (" + std::to_string(static_cast<int>(result)) + "): " + pathString,
			"eos.assets");
	}

	const cgltf_data& data = *guard.data;
	GltfAsset asset;

	std::vector<bool> srgbImages(data.images_count, false);
	for (cgltf_size index = 0; index < data.materials_count; ++index) {
		const cgltf_material& material = data.materials[index];
		if (material.pbr_metallic_roughness.base_color_texture.texture != nullptr) {
			const cgltf_texture& texture = *material.pbr_metallic_roughness.base_color_texture.texture;
			if (texture.image != nullptr)
				srgbImages[static_cast<size_t>(texture.image - data.images)] = true;
		}
		if (material.emissive_texture.texture != nullptr) {
			const cgltf_texture& texture = *material.emissive_texture.texture;
			if (texture.image != nullptr)
				srgbImages[static_cast<size_t>(texture.image - data.images)] = true;
		}
	}

	std::vector<uint32_t> imageToTexture(data.images_count, UINT32_MAX);
	for (cgltf_size index = 0; index < data.images_count; ++index) {
		const cgltf_image& image = data.images[index];
		const std::vector<uint8_t> bytes = loadImageBytes(base, image);
		if (bytes.empty())
			return makeError("could not load image " + std::to_string(index), "eos.assets");

		int width = 0;
		int height = 0;
		int channels = 0;
		stbi_uc* pixels =
			stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &channels, 4);
		if (pixels == nullptr)
			return makeError("image decode failed " + std::to_string(index), "eos.assets");

		TextureLevel level0;
		level0.width = static_cast<uint32_t>(width);
		level0.height = static_cast<uint32_t>(height);
		level0.rgba8.assign(pixels, pixels + static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
		stbi_image_free(pixels);

		Texture texture;
		texture.srgb = srgbImages[static_cast<size_t>(index)];
		texture.levels = buildMipChain(std::move(level0), texture.srgb);
		imageToTexture[static_cast<size_t>(index)] = static_cast<uint32_t>(asset.textures.size());
		asset.textures.push_back(std::move(texture));
	}

	std::vector<uint32_t> textureToAsset(data.textures_count, UINT32_MAX);
	for (cgltf_size index = 0; index < data.textures_count; ++index) {
		const cgltf_texture& texture = data.textures[index];
		if (texture.image == nullptr)
			continue;
		const size_t imageIndex = static_cast<size_t>(texture.image - data.images);
		if (imageIndex < imageToTexture.size())
			textureToAsset[static_cast<size_t>(index)] = imageToTexture[imageIndex];
	}

	for (cgltf_size index = 0; index < data.materials_count; ++index) {
		const cgltf_material& source = data.materials[index];
		Material material;
		const auto& baseColor = source.pbr_metallic_roughness.base_color_factor;
		material.baseColor = {baseColor[0], baseColor[1], baseColor[2], baseColor[3]};
		material.emissive = {
			source.emissive_factor[0],
			source.emissive_factor[1],
			source.emissive_factor[2],
		};
		material.doubleSided = source.double_sided != 0;
		if (source.pbr_metallic_roughness.base_color_texture.texture != nullptr) {
			const size_t textureIndex =
				static_cast<size_t>(source.pbr_metallic_roughness.base_color_texture.texture - data.textures);
			if (textureIndex < textureToAsset.size())
				material.baseColorTexture = textureToAsset[textureIndex];
		}
		if (source.emissive_texture.texture != nullptr) {
			const size_t textureIndex = static_cast<size_t>(source.emissive_texture.texture - data.textures);
			if (textureIndex < textureToAsset.size())
				material.emissiveTexture = textureToAsset[textureIndex];
		}
		asset.materials.push_back(std::move(material));
	}

	std::vector<std::vector<uint32_t>> meshPrimitives(data.meshes_count);
	std::vector<uint32_t> primitiveMaterials;
	for (cgltf_size meshIndex = 0; meshIndex < data.meshes_count; ++meshIndex) {
		const cgltf_mesh& sourceMesh = data.meshes[meshIndex];
		for (cgltf_size primitiveIndex = 0; primitiveIndex < sourceMesh.primitives_count; ++primitiveIndex) {
			const cgltf_primitive& primitive = sourceMesh.primitives[primitiveIndex];
			const cgltf_accessor* positions = nullptr;
			const cgltf_accessor* normals = nullptr;
			const cgltf_accessor* texcoords = nullptr;
			for (cgltf_size attributeIndex = 0; attributeIndex < primitive.attributes_count; ++attributeIndex) {
				const cgltf_attribute& attribute = primitive.attributes[attributeIndex];
				if (attribute.type == cgltf_attribute_type_position)
					positions = attribute.data;
				else if (attribute.type == cgltf_attribute_type_normal)
					normals = attribute.data;
				else if (attribute.type == cgltf_attribute_type_texcoord && attribute.index == 0)
					texcoords = attribute.data;
			}
			if (positions == nullptr)
				continue;

			Mesh mesh;
			mesh.vertices.resize(positions->count);
			mesh.bounds = eos::math::AABB::empty();
			for (cgltf_size vertexIndex = 0; vertexIndex < positions->count; ++vertexIndex) {
				float position[3] = {0.0f, 0.0f, 0.0f};
				float normal[3] = {0.0f, 1.0f, 0.0f};
				float uv[2] = {0.0f, 0.0f};
				if (!readAccessorFloat(*positions, vertexIndex, position, 3))
					continue;
				if (normals != nullptr)
					(void)readAccessorFloat(*normals, vertexIndex, normal, 3);
				if (texcoords != nullptr)
					(void)readAccessorFloat(*texcoords, vertexIndex, uv, 2);

				MeshVertex& vertex = mesh.vertices[vertexIndex];
				vertex.position = {position[0], position[1], position[2]};
				vertex.normal = {normal[0], normal[1], normal[2]};
				vertex.uv = {uv[0], uv[1]};
				mesh.bounds = mesh.bounds.merged({vertex.position, vertex.position});
			}

			if (primitive.indices != nullptr) {
				mesh.indices.resize(primitive.indices->count);
				for (cgltf_size index = 0; index < primitive.indices->count; ++index)
					mesh.indices[index] = static_cast<uint32_t>(cgltf_accessor_read_index(primitive.indices, index));
			} else {
				mesh.indices.resize(mesh.vertices.size());
				for (size_t index = 0; index < mesh.indices.size(); ++index)
					mesh.indices[index] = static_cast<uint32_t>(index);
			}

			uint32_t materialIndex = UINT32_MAX;
			if (primitive.material != nullptr) {
				const size_t index = static_cast<size_t>(primitive.material - data.materials);
				if (index < asset.materials.size())
					materialIndex = static_cast<uint32_t>(index);
			}
			meshPrimitives[static_cast<size_t>(meshIndex)].push_back(static_cast<uint32_t>(asset.meshes.size()));
			primitiveMaterials.push_back(materialIndex);
			asset.meshes.push_back(std::move(mesh));
		}
	}

	for (cgltf_size nodeIndex = 0; nodeIndex < data.nodes_count; ++nodeIndex) {
		const cgltf_node& node = data.nodes[nodeIndex];
		if (node.mesh == nullptr)
			continue;
		const size_t meshIndex = static_cast<size_t>(node.mesh - data.meshes);
		if (meshIndex >= meshPrimitives.size())
			continue;

		float world[16] = {};
		cgltf_node_transform_world(&node, world);
		eos::math::Mat4f transform;
		for (size_t column = 0; column < 4; ++column)
			for (size_t row = 0; row < 4; ++row)
				transform(column, row) = world[column * 4 + row];

		for (uint32_t primitive : meshPrimitives[meshIndex]) {
			RenderNode renderNode;
			renderNode.transform = transform;
			renderNode.mesh = primitive;
			renderNode.material = primitiveMaterials[primitive];
			renderNode.name = node.name != nullptr ? node.name : "";
			asset.nodes.push_back(std::move(renderNode));
			asset.bounds = asset.bounds.merged(eos::math::transformed(asset.meshes[primitive].bounds, transform));
		}
	}

	if (asset.nodes.empty())
		return makeError("glTF contains no renderable nodes", "eos.assets");

	return asset;
}

} // namespace eos::assets
