#include "eos/assets/gltf.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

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

[[nodiscard]] int hexValue(char c) noexcept {
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

[[nodiscard]] std::string decodeUri(std::string_view text) {
	std::string result;
	result.reserve(text.size());
	for (size_t index = 0; index < text.size(); ++index) {
		if (text[index] == '%' && index + 2 < text.size()) {
			const int high = hexValue(text[index + 1]);
			const int low = hexValue(text[index + 2]);
			if (high >= 0 && low >= 0) {
				result.push_back(static_cast<char>(high * 16 + low));
				index += 2;
				continue;
			}
		}
		result.push_back(text[index]);
	}
	return result;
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
		if (view.buffer == nullptr || view.buffer->data == nullptr || view.buffer->size < view.offset ||
			view.buffer->size - view.offset < view.size)
			return {};
		const auto* data = static_cast<const uint8_t*>(view.buffer->data);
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
	if (!readFile(base + decodeUri(uri), bytes))
		return {};
	return bytes;
}

[[nodiscard]] bool readAccessorFloat(const cgltf_accessor& accessor, cgltf_size index, float* out, cgltf_size count) {
	return cgltf_accessor_read_float(&accessor, index, out, count) != 0;
}

[[nodiscard]] eos::math::Mat4f matrixFromColumnMajor(const float* values) {
	eos::math::Mat4f out;
	for (size_t column = 0; column < 4; ++column)
		for (size_t row = 0; row < 4; ++row)
			out(column, row) = values[column * 4 + row];
	return out;
}

[[nodiscard]] uint16_t toUnorm16(float value) noexcept {
	return static_cast<uint16_t>(std::clamp(value, 0.0f, 1.0f) * 65535.0f + 0.5f);
}

// Replaces one vertex normal and re-orthogonalizes its tangent, preserving the
// authored bitangent sign.
void setFaceNormal(Mesh& mesh, size_t vertex, const eos::math::Vec3f& normal) {
	const float normalLength = eos::math::length(normal);
	if (normalLength < 1.0e-8f)
		return;
	mesh.normals[vertex] = normal / normalLength;
	eos::math::Vec3f tangent{mesh.tangents[vertex].x, mesh.tangents[vertex].y, mesh.tangents[vertex].z};
	tangent = tangent - mesh.normals[vertex] * eos::math::dot(tangent, mesh.normals[vertex]);
	const float tangentLength = eos::math::length(tangent);
	if (tangentLength > 1.0e-8f) {
		tangent = tangent / tangentLength;
		mesh.tangents[vertex] = {tangent.x, tangent.y, tangent.z, mesh.tangents[vertex].w};
	}
	mesh.hasNormals = true;
}

[[nodiscard]] const boost::json::value* jsonMember(const boost::json::object& object, std::string_view key) noexcept {
	return object.if_contains(key);
}

[[nodiscard]] const boost::json::object* jsonObject(const boost::json::value* value) noexcept {
	if (value == nullptr || !value->is_object())
		return nullptr;
	return &value->as_object();
}

[[nodiscard]] const boost::json::array* jsonArray(const boost::json::value* value) noexcept {
	if (value == nullptr || !value->is_array())
		return nullptr;
	return &value->as_array();
}

[[nodiscard]] float jsonFloat(const boost::json::value* value, float fallback = 0.0f) noexcept {
	if (value == nullptr)
		return fallback;
	if (value->is_double())
		return static_cast<float>(value->as_double());
	if (value->is_int64())
		return static_cast<float>(value->as_int64());
	if (value->is_uint64())
		return static_cast<float>(value->as_uint64());
	return fallback;
}

[[nodiscard]] int64_t jsonInt(const boost::json::value* value, int64_t fallback = 0) noexcept {
	if (value == nullptr)
		return fallback;
	if (value->is_int64())
		return value->as_int64();
	if (value->is_uint64())
		return static_cast<int64_t>(value->as_uint64());
	if (value->is_double())
		return static_cast<int64_t>(value->as_double());
	return fallback;
}

[[nodiscard]] bool jsonBool(const boost::json::value* value, bool fallback = false) noexcept {
	if (value == nullptr || !value->is_bool())
		return fallback;
	return value->as_bool();
}

[[nodiscard]] std::string jsonString(const boost::json::value* value, std::string fallback = {}) {
	if (value == nullptr || !value->is_string())
		return fallback;
	return std::string(value->as_string());
}

[[nodiscard]] eos::math::Vec3f jsonVec3(const boost::json::value* value, eos::math::Vec3f fallback = {}) {
	const boost::json::array* array = jsonArray(value);
	if (array == nullptr || array->size() < 3)
		return fallback;
	return {
		jsonFloat(&(*array)[0], fallback.x), jsonFloat(&(*array)[1], fallback.y), jsonFloat(&(*array)[2], fallback.z)};
}

[[nodiscard]] eos::math::Vec4f jsonVec4(const boost::json::value* value, eos::math::Vec4f fallback = {}) {
	const boost::json::array* array = jsonArray(value);
	if (array == nullptr || array->size() < 3)
		return fallback;
	return {
		jsonFloat(&(*array)[0], fallback.x),
		jsonFloat(&(*array)[1], fallback.y),
		jsonFloat(&(*array)[2], fallback.z),
		array->size() > 3 ? jsonFloat(&(*array)[3], fallback.w) : fallback.w};
}

[[nodiscard]] std::vector<std::string> jsonStringArray(const boost::json::value* value) {
	std::vector<std::string> result;
	const boost::json::array* array = jsonArray(value);
	if (array == nullptr)
		return result;
	result.reserve(array->size());
	for (const boost::json::value& entry : *array)
		if (entry.is_string())
			result.push_back(std::string(entry.as_string()));
	return result;
}

[[nodiscard]] int32_t jsonI32(const boost::json::value* value, int32_t fallback = 0) noexcept {
	return static_cast<int32_t>(jsonInt(value, fallback));
}

[[nodiscard]] std::vector<uint32_t> jsonUintArray(const boost::json::value* value) {
	std::vector<uint32_t> result;
	const boost::json::array* array = jsonArray(value);
	if (array == nullptr)
		return result;
	result.reserve(array->size());
	for (const boost::json::value& entry : *array) {
		const int64_t parsed = jsonInt(&entry, -1);
		if (parsed >= 0)
			result.push_back(static_cast<uint32_t>(parsed));
	}
	return result;
}

[[nodiscard]] TextureSlot
parseVrmTextureSlot(const boost::json::value* value, const std::vector<uint32_t>& textureToAsset) {
	TextureSlot slot;
	const boost::json::object* object = jsonObject(value);
	if (object == nullptr)
		return slot;
	const int64_t index = jsonInt(jsonMember(*object, "index"), -1);
	if (index >= 0 && static_cast<size_t>(index) < textureToAsset.size())
		slot.texture = textureToAsset[static_cast<size_t>(index)];
	slot.texCoord = static_cast<uint32_t>(std::max<int64_t>(0, jsonInt(jsonMember(*object, "texCoord"), 0)));
	const boost::json::object* extensions = jsonObject(jsonMember(*object, "extensions"));
	const boost::json::object* transform =
		extensions != nullptr ? jsonObject(jsonMember(*extensions, "KHR_texture_transform")) : nullptr;
	if (transform != nullptr) {
		if (const boost::json::value* offset = jsonMember(*transform, "offset")) {
			const eos::math::Vec2f parsed = {
				jsonFloat(
					jsonArray(offset) != nullptr && jsonArray(offset)->size() > 0 ? &(*jsonArray(offset))[0] : nullptr,
					0.0f),
				jsonFloat(
					jsonArray(offset) != nullptr && jsonArray(offset)->size() > 1 ? &(*jsonArray(offset))[1] : nullptr,
					0.0f)};
			slot.transform.offset = parsed;
		}
		slot.transform.rotation = jsonFloat(jsonMember(*transform, "rotation"), slot.transform.rotation);
		if (const boost::json::value* scale = jsonMember(*transform, "scale")) {
			const boost::json::array* array = jsonArray(scale);
			if (array != nullptr && array->size() >= 2) {
				slot.transform.scale = {jsonFloat(&(*array)[0], 1.0f), jsonFloat(&(*array)[1], 1.0f)};
			}
		}
		if (const boost::json::value* texCoord = jsonMember(*transform, "texCoord"))
			slot.texCoord = static_cast<uint32_t>(std::max<int64_t>(0, jsonInt(texCoord, 0)));
	}
	return slot;
}

[[nodiscard]] MToonMaterial
parseMtoonMaterial(const boost::json::object& extension, const std::vector<uint32_t>& textureToAsset) {
	MToonMaterial material;
	material.present = true;
	material.transparentWithZWrite = jsonBool(jsonMember(extension, "transparentWithZWrite"), false);
	material.renderQueueOffsetNumber = jsonI32(jsonMember(extension, "renderQueueOffsetNumber"), 0);
	material.shadeColorFactor = jsonVec4(jsonMember(extension, "shadeColorFactor"), {0.0f, 0.0f, 0.0f, 1.0f});
	material.shadingShiftFactor = jsonFloat(jsonMember(extension, "shadingShiftFactor"), 0.0f);
	const boost::json::object* shiftTexture = jsonObject(jsonMember(extension, "shadingShiftTexture"));
	if (shiftTexture != nullptr) {
		material.shadingShiftTexture =
			parseVrmTextureSlot(jsonMember(extension, "shadingShiftTexture"), textureToAsset);
		material.shadingShiftTextureScale = jsonFloat(jsonMember(*shiftTexture, "scale"), 1.0f);
	}
	material.shadingToonyFactor = jsonFloat(jsonMember(extension, "shadingToonyFactor"), 0.9f);
	material.giEqualizationFactor = jsonFloat(jsonMember(extension, "giEqualizationFactor"), 0.9f);
	material.matcapFactor = jsonVec4(jsonMember(extension, "matcapFactor"), {1.0f, 1.0f, 1.0f, 1.0f});
	material.matcapTexture = parseVrmTextureSlot(jsonMember(extension, "matcapTexture"), textureToAsset);
	material.parametricRimColorFactor =
		jsonVec4(jsonMember(extension, "parametricRimColorFactor"), {0.0f, 0.0f, 0.0f, 1.0f});
	material.parametricRimFresnelPowerFactor =
		jsonFloat(jsonMember(extension, "parametricRimFresnelPowerFactor"), 5.0f);
	material.parametricRimLiftFactor = jsonFloat(jsonMember(extension, "parametricRimLiftFactor"), 0.0f);
	material.rimLightingMixFactor = jsonFloat(jsonMember(extension, "rimLightingMixFactor"), 1.0f);
	material.rimMultiplyTexture = parseVrmTextureSlot(jsonMember(extension, "rimMultiplyTexture"), textureToAsset);
	material.outlineColorFactor = jsonVec4(jsonMember(extension, "outlineColorFactor"), {0.0f, 0.0f, 0.0f, 1.0f});
	material.outlineWidthFactor = jsonFloat(jsonMember(extension, "outlineWidthFactor"), 0.0f);
	material.outlineLightingMixFactor = jsonFloat(jsonMember(extension, "outlineLightingMixFactor"), 1.0f);
	material.outlineWidthMultiplyTexture =
		parseVrmTextureSlot(jsonMember(extension, "outlineWidthMultiplyTexture"), textureToAsset);
	const std::string mode = jsonString(jsonMember(extension, "outlineWidthMode"), "none");
	if (mode == "worldCoordinates")
		material.outlineWidthMode = OutlineWidthMode::WorldCoordinates;
	else if (mode == "screenCoordinates")
		material.outlineWidthMode = OutlineWidthMode::ScreenCoordinates;
	else
		material.outlineWidthMode = OutlineWidthMode::None;
	material.shadeMultiplyTexture = parseVrmTextureSlot(jsonMember(extension, "shadeMultiplyTexture"), textureToAsset);
	return material;
}

[[nodiscard]] Result<VrmData> parseVrmDocument(const boost::json::value& document, size_t nodeCount) {
	VrmData vrm;
	const boost::json::value* rootValue = nullptr;
	if (document.is_object()) {
		const boost::json::object& root = document.as_object();
		rootValue = jsonMember(root, "extensions");
	}
	const boost::json::object* extensions = jsonObject(rootValue);
	if (extensions == nullptr)
		return vrm;

	const boost::json::object* vrmExtension = jsonObject(jsonMember(*extensions, "VRMC_vrm"));
	if (vrmExtension != nullptr) {
		vrm.present = true;
		vrm.specVersion = jsonString(jsonMember(*vrmExtension, "specVersion"));
		if (const boost::json::object* meta = jsonObject(jsonMember(*vrmExtension, "meta"))) {
			vrm.meta.name = jsonString(jsonMember(*meta, "name"));
			vrm.meta.authors = jsonStringArray(jsonMember(*meta, "authors"));
			vrm.meta.licenseUrl = jsonString(jsonMember(*meta, "licenseUrl"));
			vrm.meta.avatarPermission = jsonString(jsonMember(*meta, "avatarPermission"));
			vrm.meta.commercialUsage = jsonString(jsonMember(*meta, "commercialUsage"));
			vrm.meta.modification = jsonString(jsonMember(*meta, "modification"));
			vrm.meta.allowRedistribution = jsonBool(jsonMember(*meta, "allowRedistribution"), false);
		}
		const boost::json::object* humanoid = jsonObject(jsonMember(*vrmExtension, "humanoid"));
		const boost::json::object* humanBones =
			humanoid != nullptr ? jsonObject(jsonMember(*humanoid, "humanBones")) : nullptr;
		if (humanBones != nullptr) {
			for (const auto& entry : *humanBones) {
				const boost::json::object* bone = jsonObject(&entry.value());
				if (bone == nullptr)
					continue;
				const int64_t node = jsonInt(jsonMember(*bone, "node"), -1);
				if (node < 0 || static_cast<size_t>(node) >= nodeCount)
					return makeError("VRM humanoid bone references an invalid node", "eos.assets");
				vrm.humanoid.bones.push_back({std::string(entry.key()), static_cast<uint32_t>(node)});
			}
		}
	}

	const boost::json::object* spring = jsonObject(jsonMember(*extensions, "VRMC_springBone"));
	if (spring == nullptr)
		return vrm;
	if (const boost::json::array* colliders = jsonArray(jsonMember(*spring, "colliders"))) {
		for (const boost::json::value& entry : *colliders) {
			const boost::json::object* object = jsonObject(&entry);
			if (object == nullptr)
				continue;
			VrmSpringCollider collider;
			const int64_t node = jsonInt(jsonMember(*object, "node"), -1);
			if (node < 0 || static_cast<size_t>(node) >= nodeCount)
				return makeError("VRMC_springBone collider references an invalid node", "eos.assets");
			collider.node = static_cast<uint32_t>(node);
			const boost::json::object* shape = jsonObject(jsonMember(*object, "shape"));
			if (shape != nullptr) {
				if (const boost::json::object* sphere = jsonObject(jsonMember(*shape, "sphere"))) {
					collider.shape = VrmColliderShape::Sphere;
					collider.offset = jsonVec3(jsonMember(*sphere, "offset"), {});
					collider.radius = jsonFloat(jsonMember(*sphere, "radius"), 0.0f);
				} else if (const boost::json::object* capsule = jsonObject(jsonMember(*shape, "capsule"))) {
					collider.shape = VrmColliderShape::Capsule;
					collider.offset = jsonVec3(jsonMember(*capsule, "offset"), {});
					collider.tail = jsonVec3(jsonMember(*capsule, "tail"), {});
					collider.radius = jsonFloat(jsonMember(*capsule, "radius"), 0.0f);
				}
			}
			vrm.springBone.colliders.push_back(collider);
		}
	}
	if (const boost::json::array* groups = jsonArray(jsonMember(*spring, "colliderGroups"))) {
		for (const boost::json::value& entry : *groups) {
			VrmSpringColliderGroup group;
			if (const boost::json::object* object = jsonObject(&entry))
				group.colliders = jsonUintArray(jsonMember(*object, "colliders"));
			for (const uint32_t index : group.colliders) {
				if (index >= vrm.springBone.colliders.size())
					return makeError("VRMC_springBone group references an invalid collider", "eos.assets");
			}
			vrm.springBone.colliderGroups.push_back(std::move(group));
		}
	}
	if (const boost::json::array* springs = jsonArray(jsonMember(*spring, "springs"))) {
		for (const boost::json::value& entry : *springs) {
			const boost::json::object* object = jsonObject(&entry);
			if (object == nullptr)
				continue;
			VrmSpring springValue;
			springValue.name = jsonString(jsonMember(*object, "name"));
			const int64_t center = jsonInt(jsonMember(*object, "center"), -1);
			if (center >= 0 && static_cast<size_t>(center) < nodeCount)
				springValue.center = static_cast<uint32_t>(center);
			springValue.colliderGroups = jsonUintArray(jsonMember(*object, "colliderGroups"));
			for (const uint32_t index : springValue.colliderGroups) {
				if (index >= vrm.springBone.colliderGroups.size())
					return makeError("VRMC_springBone spring references an invalid collider group", "eos.assets");
			}
			if (const boost::json::array* joints = jsonArray(jsonMember(*object, "joints"))) {
				for (const boost::json::value& jointValue : *joints) {
					const boost::json::object* jointObject = jsonObject(&jointValue);
					if (jointObject == nullptr)
						continue;
					VrmSpringJoint joint;
					const int64_t node = jsonInt(jsonMember(*jointObject, "node"), -1);
					if (node < 0 || static_cast<size_t>(node) >= nodeCount)
						return makeError("VRMC_springBone joint references an invalid node", "eos.assets");
					joint.node = static_cast<uint32_t>(node);
					joint.hitRadius = jsonFloat(jsonMember(*jointObject, "hitRadius"), 0.0f);
					joint.stiffness = jsonFloat(jsonMember(*jointObject, "stiffness"), 1.0f);
					joint.gravityPower = jsonFloat(jsonMember(*jointObject, "gravityPower"), 0.0f);
					joint.gravityDir = jsonVec3(jsonMember(*jointObject, "gravityDir"), {0.0f, -1.0f, 0.0f});
					joint.dragForce = jsonFloat(jsonMember(*jointObject, "dragForce"), 0.4f);
					springValue.joints.push_back(joint);
				}
			}
			vrm.springBone.springs.push_back(std::move(springValue));
		}
	}
	return vrm;
}

} // namespace

std::vector<eos::math::Vec3f>
computeSmoothedNormals(std::span<const eos::math::Vec3f> positions, std::span<const uint32_t> indices) {
	std::vector<eos::math::Vec3f> normals(positions.size());
	if (positions.empty())
		return normals;

	eos::math::Vec3f minimum = positions.front();
	eos::math::Vec3f maximum = positions.front();
	for (const eos::math::Vec3f& position : positions) {
		minimum.x = std::min(minimum.x, position.x);
		minimum.y = std::min(minimum.y, position.y);
		minimum.z = std::min(minimum.z, position.z);
		maximum.x = std::max(maximum.x, position.x);
		maximum.y = std::max(maximum.y, position.y);
		maximum.z = std::max(maximum.z, position.z);
	}
	const float diagonal = eos::math::length(maximum - minimum);
	const float epsilon = std::max(diagonal * 1.0e-5f, 1.0e-6f);
	const float inverseEpsilon = 1.0f / epsilon;
	const float epsilonSquared = epsilon * epsilon;

	std::vector<uint32_t> parent(positions.size());
	std::vector<uint8_t> rank(positions.size(), 0);
	std::iota(parent.begin(), parent.end(), 0u);
	const auto findRoot = [&](uint32_t index) {
		uint32_t root = index;
		while (parent[root] != root)
			root = parent[root];
		while (parent[index] != index) {
			const uint32_t next = parent[index];
			parent[index] = root;
			index = next;
		}
		return root;
	};
	const auto unite = [&](uint32_t a, uint32_t b) {
		a = findRoot(a);
		b = findRoot(b);
		if (a == b)
			return;
		if (rank[a] < rank[b])
			std::swap(a, b);
		parent[b] = a;
		if (rank[a] == rank[b])
			++rank[a];
	};

	const auto cellFor = [inverseEpsilon](const eos::math::Vec3f& position) {
		return std::array<int64_t, 3>{
			static_cast<int64_t>(std::floor(static_cast<double>(position.x) * inverseEpsilon)),
			static_cast<int64_t>(std::floor(static_cast<double>(position.y) * inverseEpsilon)),
			static_cast<int64_t>(std::floor(static_cast<double>(position.z) * inverseEpsilon)),
		};
	};
	std::map<std::array<int64_t, 3>, std::vector<uint32_t>> cells;
	for (uint32_t index = 0; index < positions.size(); ++index) {
		const auto cell = cellFor(positions[index]);
		// Insert every vertex and union all nearby candidates. Stopping at the
		// first match would make the equivalence classes depend on vertex order:
		// A-B and B-C can be within epsilon while A-C is not.
		for (int64_t z = -1; z <= 1; ++z) {
			for (int64_t y = -1; y <= 1; ++y) {
				for (int64_t x = -1; x <= 1; ++x) {
					const auto found = cells.find({cell[0] + x, cell[1] + y, cell[2] + z});
					if (found == cells.end())
						continue;
					for (const uint32_t candidate : found->second) {
						const eos::math::Vec3f delta = positions[index] - positions[candidate];
						if (eos::math::dot(delta, delta) <= epsilonSquared)
							unite(index, candidate);
					}
				}
			}
		}
		cells[cell].push_back(index);
	}

	const auto cornerAngle = [](const eos::math::Vec3f& a, const eos::math::Vec3f& b) {
		const float lengthA = eos::math::length(a);
		const float lengthB = eos::math::length(b);
		if (lengthA < 1.0e-8f || lengthB < 1.0e-8f)
			return 0.0f;
		const float cosine = eos::math::dot(a, b) / (lengthA * lengthB);
		return std::acos(std::clamp(cosine, -1.0f, 1.0f));
	};

	std::map<uint32_t, eos::math::Vec3f> accumulated;
	const auto addTriangle = [&](uint32_t i0, uint32_t i1, uint32_t i2) {
		if (i0 >= positions.size() || i1 >= positions.size() || i2 >= positions.size())
			return;
		const eos::math::Vec3f& p0 = positions[i0];
		const eos::math::Vec3f& p1 = positions[i1];
		const eos::math::Vec3f& p2 = positions[i2];
		const eos::math::Vec3f e01 = p1 - p0;
		const eos::math::Vec3f e02 = p2 - p0;
		eos::math::Vec3f face = eos::math::cross(e01, e02);
		const float length = eos::math::length(face);
		if (length < 1.0e-8f)
			return;
		face = face / length;
		accumulated[findRoot(i0)] += face * cornerAngle(e01, e02);
		accumulated[findRoot(i1)] += face * cornerAngle(p0 - p1, p2 - p1);
		accumulated[findRoot(i2)] += face * cornerAngle(p0 - p2, p1 - p2);
	};

	if (indices.empty()) {
		for (size_t index = 0; index + 2 < positions.size(); index += 3)
			addTriangle(
				static_cast<uint32_t>(index), static_cast<uint32_t>(index + 1), static_cast<uint32_t>(index + 2));
	} else {
		for (size_t index = 0; index + 2 < indices.size(); index += 3)
			addTriangle(indices[index], indices[index + 1], indices[index + 2]);
	}

	for (size_t index = 0; index < positions.size(); ++index) {
		const auto found = accumulated.find(findRoot(static_cast<uint32_t>(index)));
		if (found == accumulated.end())
			continue;
		const float length = eos::math::length(found->second);
		if (length > 1.0e-8f)
			normals[index] = found->second / length;
	}
	return normals;
}

Result<GltfAsset> loadGltf(std::string_view path) { return loadGltf(path, {}); }

Result<GltfAsset> loadGltf(std::string_view path, const GltfLoadOptions& loadOptions) {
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
	result = cgltf_validate(guard.data);
	if (result != cgltf_result_success) {
		return makeError(
			"cgltf_validate failed (" + std::to_string(static_cast<int>(result)) + "): " + pathString, "eos.assets");
	}

	const cgltf_data& data = *guard.data;
	GltfAsset asset;

	const auto findExtension =
		[](const cgltf_extension* extensions, size_t count, std::string_view name) -> const cgltf_extension* {
		for (size_t index = 0; index < count; ++index) {
			if (extensions[index].name != nullptr && extensions[index].data != nullptr &&
				std::string_view(extensions[index].name) == name) {
				return &extensions[index];
			}
		}
		return nullptr;
	};
	const auto parseExtension = [](const cgltf_extension& extension) -> Result<boost::json::value> {
		std::error_code error;
		boost::json::value parsed = boost::json::parse(std::string_view(extension.data), error);
		if (error)
			return makeError("failed to parse glTF extension JSON", "eos.assets");
		return parsed;
	};

	boost::json::object rootExtensions;
	for (const std::string_view name : {"VRMC_vrm", "VRMC_springBone"}) {
		const cgltf_extension* extension = findExtension(data.data_extensions, data.data_extensions_count, name);
		if (extension == nullptr)
			continue;
		auto parsed = parseExtension(*extension);
		if (!parsed)
			return makeError(parsed.error().message, parsed.error().code);
		rootExtensions[std::string(name)] = std::move(*parsed);
	}
	boost::json::value rootDocument = boost::json::object{};
	rootDocument.as_object()["extensions"] = std::move(rootExtensions);
	if (auto parsedVrm = parseVrmDocument(rootDocument, data.nodes_count); !parsedVrm)
		return makeError(parsedVrm.error().message, parsedVrm.error().code);
	else
		asset.vrm = std::move(*parsedVrm);

	std::vector<bool> srgbImages(data.images_count, false);
	std::vector<std::optional<boost::json::value>> mtoonExtensions(data.materials_count);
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
		const cgltf_extension* extension =
			findExtension(material.extensions, material.extensions_count, "VRMC_materials_mtoon");
		if (extension == nullptr)
			continue;
		auto parsed = parseExtension(*extension);
		if (!parsed)
			return makeError(parsed.error().message, parsed.error().code);
		mtoonExtensions[static_cast<size_t>(index)] = std::move(*parsed);
		const boost::json::object* mtoon = jsonObject(&*mtoonExtensions[static_cast<size_t>(index)]);
		if (mtoon == nullptr)
			continue;
		const auto markRawTexture = [&](const boost::json::value* info) {
			const boost::json::object* object = jsonObject(info);
			if (object == nullptr)
				return;
			const int64_t textureIndex = jsonInt(jsonMember(*object, "index"), -1);
			if (textureIndex < 0 || static_cast<size_t>(textureIndex) >= data.textures_count)
				return;
			const cgltf_texture& texture = data.textures[textureIndex];
			if (texture.image != nullptr)
				srgbImages[static_cast<size_t>(texture.image - data.images)] = true;
		};
		markRawTexture(jsonMember(*mtoon, "shadeMultiplyTexture"));
		markRawTexture(jsonMember(*mtoon, "rimMultiplyTexture"));
		markRawTexture(jsonMember(*mtoon, "matcapTexture"));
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
	const auto slotFromView = [&](const cgltf_texture_view& view) {
		TextureSlot slot;
		if (view.texture != nullptr) {
			const size_t textureIndex = static_cast<size_t>(view.texture - data.textures);
			if (textureIndex < textureToAsset.size())
				slot.texture = textureToAsset[textureIndex];
		}
		slot.texCoord = static_cast<uint32_t>(std::max(0, view.texcoord));
		if (view.has_transform) {
			slot.transform.offset = {view.transform.offset[0], view.transform.offset[1]};
			slot.transform.rotation = view.transform.rotation;
			slot.transform.scale = {view.transform.scale[0], view.transform.scale[1]};
			if (view.transform.has_texcoord)
				slot.texCoord = static_cast<uint32_t>(std::max(0, view.transform.texcoord));
		}
		return slot;
	};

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
		if (source.has_emissive_strength)
			material.emissive = material.emissive * source.emissive_strength.emissive_strength;
		material.doubleSided = source.double_sided != 0;
		material.unlit = source.unlit != 0;
		switch (source.alpha_mode) {
		case cgltf_alpha_mode_mask:
			material.alphaMode = AlphaMode::Mask;
			break;
		case cgltf_alpha_mode_blend:
			material.alphaMode = AlphaMode::Blend;
			break;
		default:
			material.alphaMode = AlphaMode::Opaque;
			break;
		}
		material.alphaCutoff = source.alpha_cutoff;
		material.baseColorSlot = slotFromView(source.pbr_metallic_roughness.base_color_texture);
		material.emissiveSlot = slotFromView(source.emissive_texture);
		material.normalSlot = slotFromView(source.normal_texture);
		if (source.normal_texture.texture != nullptr)
			material.normalScale = source.normal_texture.scale;
		material.occlusionSlot = slotFromView(source.occlusion_texture);
		if (source.occlusion_texture.texture != nullptr)
			material.occlusionStrength = source.occlusion_texture.scale;
		if (static_cast<size_t>(index) < mtoonExtensions.size() && mtoonExtensions[static_cast<size_t>(index)]) {
			const boost::json::object* mtoon = jsonObject(&*mtoonExtensions[static_cast<size_t>(index)]);
			if (mtoon != nullptr)
				material.mtoon = parseMtoonMaterial(*mtoon, textureToAsset);
		}
		const auto validateSlot = [&](const TextureSlot& slot, std::string_view name) -> Result<void> {
			if (slot.texCoord > 1) {
				return makeError(
					"material '" + std::string(source.name != nullptr ? source.name : "") + "' texture '" +
						std::string(name) + "' uses TEXCOORD_" + std::to_string(slot.texCoord) +
						"; only TEXCOORD_0 and TEXCOORD_1 are supported",
					"eos.assets");
			}
			return {};
		};
		const std::pair<const TextureSlot*, std::string_view> slots[] = {
			{&material.baseColorSlot, "baseColor"},
			{&material.normalSlot, "normal"},
			{&material.occlusionSlot, "occlusion"},
			{&material.emissiveSlot, "emissive"},
			{&material.mtoon.shadeMultiplyTexture, "shadeMultiply"},
			{&material.mtoon.shadingShiftTexture, "shadingShift"},
			{&material.mtoon.matcapTexture, "matcap"},
			{&material.mtoon.rimMultiplyTexture, "rimMultiply"},
			{&material.mtoon.outlineWidthMultiplyTexture, "outlineWidthMultiply"},
		};
		for (const auto& [slot, name] : slots) {
			if (auto validated = validateSlot(*slot, name); !validated)
				return makeError(validated.error().message, validated.error().code);
		}
		asset.materials.push_back(std::move(material));
	}

	// Retain the full node hierarchy. Skins reference these indices, and the
	// VRM humanoid mapping in M2.8 needs the names and parent links.
	asset.nodeHierarchy.resize(data.nodes_count);
	for (cgltf_size index = 0; index < data.nodes_count; ++index) {
		const cgltf_node& node = data.nodes[index];
		Node& target = asset.nodeHierarchy[index];
		target.name = node.name != nullptr ? node.name : "";
		for (cgltf_size child = 0; child < node.children_count; ++child) {
			const size_t childIndex = static_cast<size_t>(node.children[child] - data.nodes);
			if (childIndex < asset.nodeHierarchy.size())
				asset.nodeHierarchy[childIndex].parent = static_cast<uint32_t>(index);
		}
		float local[16] = {};
		float world[16] = {};
		cgltf_node_transform_local(&node, local);
		cgltf_node_transform_world(&node, world);
		target.local = matrixFromColumnMajor(local);
		target.world = matrixFromColumnMajor(world);
	}

	for (cgltf_size index = 0; index < data.skins_count; ++index) {
		const cgltf_skin& source = data.skins[index];
		Skin skin;
		skin.name = source.name != nullptr ? source.name : "";
		skin.joints.reserve(source.joints_count);
		for (cgltf_size joint = 0; joint < source.joints_count; ++joint) {
			const size_t nodeIndex = static_cast<size_t>(source.joints[joint] - data.nodes);
			if (nodeIndex >= asset.nodeHierarchy.size())
				return makeError("glTF skin references an invalid joint node", "eos.assets");
			skin.joints.push_back(static_cast<uint32_t>(nodeIndex));
		}
		skin.inverseBindMatrices.reserve(skin.joints.size());
		if (source.inverse_bind_matrices != nullptr) {
			if (source.inverse_bind_matrices->is_sparse)
				return makeError("sparse glTF inverse bind matrices are not supported", "eos.assets");
			if (source.inverse_bind_matrices->count != skin.joints.size())
				return makeError("glTF inverse bind matrix count does not match the joint count", "eos.assets");
			for (cgltf_size joint = 0; joint < skin.joints.size(); ++joint) {
				float values[16] = {};
				if (!readAccessorFloat(*source.inverse_bind_matrices, joint, values, 16))
					return makeError("failed to read a glTF inverse bind matrix", "eos.assets");
				skin.inverseBindMatrices.push_back(matrixFromColumnMajor(values));
			}
		} else {
			for (size_t joint = 0; joint < skin.joints.size(); ++joint)
				skin.inverseBindMatrices.push_back(eos::math::Mat4f::identity());
		}
		asset.skins.push_back(std::move(skin));
	}

	for (cgltf_size animationIndex = 0; animationIndex < data.animations_count; ++animationIndex) {
		const cgltf_animation& source = data.animations[animationIndex];
		eos::world::AnimationClip animation;
		animation.name = source.name != nullptr ? source.name : "";
		animation.samplers.resize(source.samplers_count);
		for (cgltf_size samplerIndex = 0; samplerIndex < source.samplers_count; ++samplerIndex) {
			const cgltf_animation_sampler& sourceSampler = source.samplers[samplerIndex];
			if (sourceSampler.input == nullptr || sourceSampler.output == nullptr)
				return makeError("glTF animation sampler is missing input or output", "eos.assets");
			eos::world::AnimationSampler& sampler = animation.samplers[samplerIndex];
			switch (sourceSampler.interpolation) {
			case cgltf_interpolation_type_step:
				sampler.interpolation = eos::world::AnimationInterpolation::Step;
				break;
			case cgltf_interpolation_type_cubic_spline:
				sampler.interpolation = eos::world::AnimationInterpolation::CubicSpline;
				break;
			default:
				sampler.interpolation = eos::world::AnimationInterpolation::Linear;
				break;
			}
			sampler.times.resize(sourceSampler.input->count);
			for (cgltf_size time = 0; time < sourceSampler.input->count; ++time) {
				if (!readAccessorFloat(*sourceSampler.input, time, &sampler.times[time], 1))
					return makeError("failed to read an animation time", "eos.assets");
			}
			sampler.components = static_cast<uint32_t>(cgltf_num_components(sourceSampler.output->type));
			sampler.values.resize(static_cast<size_t>(sourceSampler.output->count) * sampler.components);
			if (!sampler.values.empty() &&
				cgltf_accessor_unpack_floats(sourceSampler.output, sampler.values.data(), sampler.values.size()) !=
					sampler.values.size()) {
				return makeError("failed to read animation sampler values", "eos.assets");
			}
			if (!sampler.times.empty())
				animation.duration = std::max(animation.duration, sampler.times.back());
		}
		for (cgltf_size channelIndex = 0; channelIndex < source.channels_count; ++channelIndex) {
			const cgltf_animation_channel& sourceChannel = source.channels[channelIndex];
			if (sourceChannel.target_node == nullptr || sourceChannel.sampler == nullptr)
				continue;
			eos::world::AnimationChannel channel;
			channel.node = static_cast<uint32_t>(sourceChannel.target_node - data.nodes);
			channel.sampler = static_cast<uint32_t>(sourceChannel.sampler - source.samplers);
			switch (sourceChannel.target_path) {
			case cgltf_animation_path_type_translation:
				channel.path = eos::world::AnimationPath::Translation;
				break;
			case cgltf_animation_path_type_rotation:
				channel.path = eos::world::AnimationPath::Rotation;
				break;
			case cgltf_animation_path_type_scale:
				channel.path = eos::world::AnimationPath::Scale;
				break;
			case cgltf_animation_path_type_weights:
				channel.path = eos::world::AnimationPath::Weights;
				break;
			default:
				continue;
			}
			eos::world::AnimationSampler& sampler = animation.samplers[channel.sampler];
			if (channel.path == eos::world::AnimationPath::Weights && !sampler.times.empty()) {
				const uint64_t records =
					sampler.times.size() *
					(sampler.interpolation == eos::world::AnimationInterpolation::CubicSpline ? 3u : 1u);
				sampler.weightCount = static_cast<uint32_t>((sampler.values.size() / sampler.components) / records);
			}
			animation.channels.push_back(channel);
		}
		for (eos::world::AnimationSampler& sampler : animation.samplers) {
			if (sampler.interpolation != eos::world::AnimationInterpolation::CubicSpline)
				continue;
			const size_t keys = sampler.times.size();
			const uint32_t stride = sampler.weightCount != 0 ? sampler.weightCount : sampler.components;
			if (keys == 0 || stride == 0 || sampler.values.size() != keys * 3 * stride)
				return makeError("glTF cubic animation sampler has an invalid value count", "eos.assets");
			std::vector<float> values(keys * stride);
			for (size_t key = 0; key < keys; ++key)
				for (uint32_t component = 0; component < stride; ++component)
					values[key * stride + component] = sampler.values[(key * 3 + 1) * stride + component];
			sampler.values = std::move(values);
			sampler.interpolation = eos::world::AnimationInterpolation::Linear;
		}
		asset.animations.push_back(std::move(animation));
	}

	std::vector<std::vector<uint32_t>> meshPrimitives(data.meshes_count);
	std::vector<std::vector<float>> meshWeights(data.meshes_count);
	std::vector<uint32_t> primitiveMaterials;
	for (cgltf_size meshIndex = 0; meshIndex < data.meshes_count; ++meshIndex) {
		const cgltf_mesh& sourceMesh = data.meshes[meshIndex];
		for (cgltf_size weight = 0; weight < sourceMesh.weights_count; ++weight)
			meshWeights[static_cast<size_t>(meshIndex)].push_back(sourceMesh.weights[weight]);
	}
	for (cgltf_size meshIndex = 0; meshIndex < data.meshes_count; ++meshIndex) {
		const cgltf_mesh& sourceMesh = data.meshes[meshIndex];
		for (cgltf_size primitiveIndex = 0; primitiveIndex < sourceMesh.primitives_count; ++primitiveIndex) {
			const cgltf_primitive& primitive = sourceMesh.primitives[primitiveIndex];
			if (primitive.type != cgltf_primitive_type_triangles)
				return makeError("unsupported glTF primitive type (only triangles are supported)", "eos.assets");

			const cgltf_accessor* positions = nullptr;
			const cgltf_accessor* normals = nullptr;
			const cgltf_accessor* texcoords = nullptr;
			const cgltf_accessor* texcoords1 = nullptr;
			const cgltf_accessor* tangents = nullptr;
			const cgltf_accessor* outlineNormals = nullptr;
			const cgltf_accessor* faceNormals = nullptr;
			const cgltf_accessor* colors = nullptr;
			const cgltf_accessor* joints = nullptr;
			const cgltf_accessor* weights = nullptr;
			for (cgltf_size attributeIndex = 0; attributeIndex < primitive.attributes_count; ++attributeIndex) {
				const cgltf_attribute& attribute = primitive.attributes[attributeIndex];
				if (attribute.type == cgltf_attribute_type_position)
					positions = attribute.data;
				else if (attribute.type == cgltf_attribute_type_normal)
					normals = attribute.data;
				else if (attribute.type == cgltf_attribute_type_tangent)
					tangents = attribute.data;
				else if (attribute.type == cgltf_attribute_type_color && attribute.index == 0)
					colors = attribute.data;
				else if (attribute.type == cgltf_attribute_type_joints && attribute.index == 0)
					joints = attribute.data;
				else if (attribute.type == cgltf_attribute_type_weights && attribute.index == 0)
					weights = attribute.data;
				else if (attribute.type == cgltf_attribute_type_custom && attribute.name != nullptr) {
					const std::string_view name(attribute.name);
					if (name == "_OUTLINE_NORMAL" || name == "_SMOOTHNORMAL")
						outlineNormals = attribute.data;
					else if (name == "_FACE_NORMAL")
						faceNormals = attribute.data;
				} else if (attribute.type == cgltf_attribute_type_texcoord) {
					if (attribute.index == 0)
						texcoords = attribute.data;
					else if (attribute.index == 1)
						texcoords1 = attribute.data;
				}
			}
			if (positions == nullptr)
				return makeError("glTF primitive has no POSITION attribute", "eos.assets");
			if (positions->is_sparse || (normals != nullptr && normals->is_sparse) ||
				(texcoords != nullptr && texcoords->is_sparse) || (texcoords1 != nullptr && texcoords1->is_sparse) ||
				(tangents != nullptr && tangents->is_sparse) ||
				(outlineNormals != nullptr && outlineNormals->is_sparse) ||
				(faceNormals != nullptr && faceNormals->is_sparse) || (colors != nullptr && colors->is_sparse) ||
				(joints != nullptr && joints->is_sparse) || (weights != nullptr && weights->is_sparse) ||
				(primitive.indices != nullptr && primitive.indices->is_sparse)) {
				return makeError("sparse glTF accessors are not supported", "eos.assets");
			}

			Mesh mesh;
			mesh.positions.resize(positions->count);
			mesh.normals.resize(positions->count);
			mesh.tangents.resize(positions->count);
			mesh.uvs.resize(positions->count);
			mesh.uv1s.resize(positions->count);
			mesh.outlineNormals.resize(positions->count);
			mesh.colors.resize(positions->count);
			if (joints != nullptr || weights != nullptr) {
				if (joints == nullptr || weights == nullptr)
					return makeError("glTF primitive must provide JOINTS_0 and WEIGHTS_0 together", "eos.assets");
				mesh.joints.resize(positions->count);
				mesh.weights.resize(positions->count);
			}
			mesh.hasNormals = normals != nullptr;
			mesh.authoredOutlineNormals = outlineNormals != nullptr;
			mesh.bounds = eos::math::AABB::empty();
			for (cgltf_size vertexIndex = 0; vertexIndex < positions->count; ++vertexIndex) {
				float position[3] = {0.0f, 0.0f, 0.0f};
				float normal[3] = {0.0f, 1.0f, 0.0f};
				float uv[2] = {0.0f, 0.0f};
				float uv1[2] = {0.0f, 0.0f};
				float tangent[4] = {0.0f, 0.0f, 0.0f, 1.0f};
				float outlineNormal[3] = {0.0f, 0.0f, 0.0f};
				float faceNormal[3] = {0.0f, 0.0f, 0.0f};
				float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
				if (!readAccessorFloat(*positions, vertexIndex, position, 3))
					return makeError("failed to read a glTF position accessor", "eos.assets");
				if (normals != nullptr && !readAccessorFloat(*normals, vertexIndex, normal, 3))
					return makeError("failed to read a glTF normal accessor", "eos.assets");
				if (texcoords != nullptr && !readAccessorFloat(*texcoords, vertexIndex, uv, 2))
					return makeError("failed to read a glTF texcoord accessor", "eos.assets");
				if (texcoords1 != nullptr && !readAccessorFloat(*texcoords1, vertexIndex, uv1, 2))
					return makeError("failed to read a glTF texcoord1 accessor", "eos.assets");
				if (tangents != nullptr && !readAccessorFloat(*tangents, vertexIndex, tangent, 4))
					return makeError("failed to read a glTF tangent accessor", "eos.assets");
				if (outlineNormals != nullptr && !readAccessorFloat(*outlineNormals, vertexIndex, outlineNormal, 3))
					return makeError("failed to read a glTF outline normal accessor", "eos.assets");
				if (faceNormals != nullptr && !readAccessorFloat(*faceNormals, vertexIndex, faceNormal, 3))
					return makeError("failed to read a glTF face normal accessor", "eos.assets");
				if (colors != nullptr) {
					const cgltf_size components = colors->type == cgltf_type_vec4 ? 4 : 3;
					if (!readAccessorFloat(*colors, vertexIndex, color, components))
						return makeError("failed to read a glTF colour accessor", "eos.assets");
				}

				mesh.positions[vertexIndex] = {position[0], position[1], position[2]};
				mesh.normals[vertexIndex] = {normal[0], normal[1], normal[2]};
				mesh.uvs[vertexIndex] = {uv[0], uv[1]};
				mesh.uv1s[vertexIndex] = {uv1[0], uv1[1]};
				mesh.tangents[vertexIndex] = {tangent[0], tangent[1], tangent[2], tangent[3]};
				mesh.outlineNormals[vertexIndex] = {outlineNormal[0], outlineNormal[1], outlineNormal[2]};
				mesh.colors[vertexIndex] = {color[0], color[1], color[2], color[3]};
				if (joints != nullptr && weights != nullptr) {
					float joint[4] = {0.0f, 0.0f, 0.0f, 0.0f};
					float weight[4] = {0.0f, 0.0f, 0.0f, 0.0f};
					if (!readAccessorFloat(*joints, vertexIndex, joint, 4))
						return makeError("failed to read a glTF joint accessor", "eos.assets");
					if (!readAccessorFloat(*weights, vertexIndex, weight, 4))
						return makeError("failed to read a glTF weight accessor", "eos.assets");
					for (size_t component = 0; component < 4; ++component) {
						mesh.joints[vertexIndex][component] =
							static_cast<uint16_t>(std::clamp(joint[component], 0.0f, 65535.0f));
						mesh.weights[vertexIndex][component] = toUnorm16(weight[component]);
					}
				}
				if (faceNormals != nullptr)
					setFaceNormal(mesh, vertexIndex, {faceNormal[0], faceNormal[1], faceNormal[2]});
				mesh.bounds = mesh.bounds.merged({mesh.positions[vertexIndex], mesh.positions[vertexIndex]});
			}

			if (primitive.indices != nullptr) {
				mesh.indices.resize(primitive.indices->count);
				for (cgltf_size index = 0; index < primitive.indices->count; ++index)
					mesh.indices[index] = static_cast<uint32_t>(cgltf_accessor_read_index(primitive.indices, index));
			} else {
				mesh.indices.resize(mesh.positions.size());
				for (size_t index = 0; index < mesh.indices.size(); ++index)
					mesh.indices[index] = static_cast<uint32_t>(index);
			}

			for (cgltf_size targetIndex = 0; targetIndex < primitive.targets_count; ++targetIndex) {
				const cgltf_morph_target& target = primitive.targets[targetIndex];
				const cgltf_accessor* targetPositions = nullptr;
				const cgltf_accessor* targetNormals = nullptr;
				const cgltf_accessor* targetTangents = nullptr;
				for (cgltf_size attributeIndex = 0; attributeIndex < target.attributes_count; ++attributeIndex) {
					const cgltf_attribute& attribute = target.attributes[attributeIndex];
					if (attribute.type == cgltf_attribute_type_position)
						targetPositions = attribute.data;
					else if (attribute.type == cgltf_attribute_type_normal)
						targetNormals = attribute.data;
					else if (attribute.type == cgltf_attribute_type_tangent)
						targetTangents = attribute.data;
				}
				if (targetPositions != nullptr && targetPositions->count != positions->count)
					return makeError("glTF morph target vertex count does not match the primitive", "eos.assets");
				const auto unpack = [&](const cgltf_accessor& accessor, std::vector<float>& out) {
					out.resize(static_cast<size_t>(accessor.count) * 3);
					if (cgltf_accessor_unpack_floats(&accessor, out.data(), out.size()) != out.size())
						return false;
					return true;
				};
				std::vector<float> positionDeltas(static_cast<size_t>(positions->count) * 3, 0.0f);
				if (targetPositions != nullptr && !unpack(*targetPositions, positionDeltas))
					return makeError("failed to read morph position deltas", "eos.assets");
				std::vector<float> normalDeltas;
				if (targetNormals != nullptr &&
					(targetNormals->count != positions->count || !unpack(*targetNormals, normalDeltas))) {
					return makeError("glTF morph normal target is invalid", "eos.assets");
				}
				std::vector<float> tangentDeltas;
				if (targetTangents != nullptr &&
					(targetTangents->count != positions->count || !unpack(*targetTangents, tangentDeltas))) {
					return makeError("glTF morph tangent target is invalid", "eos.assets");
				}
				MorphTarget morph;
				morph.positions.resize(positions->count);
				if (targetNormals != nullptr)
					morph.normals.resize(positions->count);
				if (targetTangents != nullptr)
					morph.tangents.resize(positions->count);
				for (cgltf_size vertexIndex = 0; vertexIndex < positions->count; ++vertexIndex) {
					const size_t offset = static_cast<size_t>(vertexIndex) * 3;
					morph.positions[vertexIndex] = {
						positionDeltas[offset], positionDeltas[offset + 1], positionDeltas[offset + 2]};
					if (targetNormals != nullptr)
						morph.normals[vertexIndex] = {
							normalDeltas[offset], normalDeltas[offset + 1], normalDeltas[offset + 2]};
					if (targetTangents != nullptr)
						morph.tangents[vertexIndex] = {
							tangentDeltas[offset], tangentDeltas[offset + 1], tangentDeltas[offset + 2]};
				}
				mesh.morphTargets.push_back(std::move(morph));
			}
			mesh.morphWeights = meshWeights[static_cast<size_t>(meshIndex)];

			uint32_t materialIndex = UINT32_MAX;
			std::string_view materialName;
			if (primitive.material != nullptr) {
				const size_t index = static_cast<size_t>(primitive.material - data.materials);
				if (index < asset.materials.size())
					materialIndex = static_cast<uint32_t>(index);
				if (primitive.material->name != nullptr)
					materialName = primitive.material->name;
			}

			if (faceNormals == nullptr && loadOptions.faceNormalProvider != nullptr) {
				const std::string_view meshName = sourceMesh.name != nullptr ? sourceMesh.name : "";
				auto provided = loadOptions.faceNormalProvider(
					loadOptions.faceNormalContext,
					{mesh.positions,
					 mesh.indices,
					 static_cast<uint32_t>(meshIndex),
					 static_cast<uint32_t>(primitiveIndex),
					 materialIndex,
					 meshName,
					 materialName});
				if (!provided)
					return makeError(provided.error().message, provided.error().code);
				if (!provided->empty()) {
					if (provided->size() != mesh.positions.size())
						return makeError("face-normal provider returned the wrong vertex count", "eos.assets");
					for (size_t vertexIndex = 0; vertexIndex < provided->size(); ++vertexIndex)
						setFaceNormal(mesh, vertexIndex, (*provided)[vertexIndex]);
				}
			}
			meshPrimitives[static_cast<size_t>(meshIndex)].push_back(static_cast<uint32_t>(asset.meshes.size()));
			primitiveMaterials.push_back(materialIndex);
			asset.meshes.push_back(std::move(mesh));
		}
	}

	// Smoothed outline normals weld across every primitive of a glTF mesh, not
	// per primitive, so inverted-hull outlines do not crack at material seams.
	for (const std::vector<uint32_t>& group : meshPrimitives) {
		if (group.empty())
			continue;
		struct Source {
			uint32_t mesh = 0;
			uint32_t vertex = 0;
		};
		std::vector<eos::math::Vec3f> positions;
		std::vector<uint32_t> indices;
		std::vector<Source> sources;
		for (const uint32_t meshIndex : group) {
			const Mesh& mesh = asset.meshes[meshIndex];
			const uint32_t vertexBase = static_cast<uint32_t>(positions.size());
			for (uint32_t vertexIndex = 0; vertexIndex < mesh.positions.size(); ++vertexIndex) {
				positions.push_back(mesh.positions[vertexIndex]);
				sources.push_back({meshIndex, vertexIndex});
			}
			for (const uint32_t index : mesh.indices)
				indices.push_back(vertexBase + index);
		}
		const std::vector<eos::math::Vec3f> smoothedNormals = computeSmoothedNormals(positions, indices);
		for (size_t index = 0; index < sources.size(); ++index) {
			Mesh& mesh = asset.meshes[sources[index].mesh];
			const uint32_t vertex = sources[index].vertex;
			if (mesh.authoredOutlineNormals)
				continue;
			eos::math::Vec3f normal = smoothedNormals[index];
			if (eos::math::length(normal) < 1.0e-8f)
				continue;
			if (mesh.hasNormals && eos::math::dot(normal, mesh.normals[vertex]) < 0.0f)
				normal = normal * -1.0f;
			mesh.outlineNormals[vertex] = normal;
		}
	}

	for (cgltf_size nodeIndex = 0; nodeIndex < data.nodes_count; ++nodeIndex) {
		const cgltf_node& node = data.nodes[nodeIndex];
		if (node.mesh == nullptr)
			continue;
		const size_t meshIndex = static_cast<size_t>(node.mesh - data.meshes);
		if (meshIndex >= meshPrimitives.size())
			continue;

		uint32_t skin = UINT32_MAX;
		if (node.skin != nullptr) {
			const size_t skinIndex = static_cast<size_t>(node.skin - data.skins);
			if (skinIndex < asset.skins.size())
				skin = static_cast<uint32_t>(skinIndex);
		}
		const eos::math::Mat4f transform = asset.nodeHierarchy[static_cast<size_t>(nodeIndex)].world;
		// glTF says a skinned mesh node's transform is ignored: joint matrices
		// already place the vertices in scene space.
		const eos::math::Mat4f meshTransform = skin != UINT32_MAX ? eos::math::Mat4f::identity() : transform;

		for (uint32_t primitive : meshPrimitives[meshIndex]) {
			RenderNode renderNode;
			renderNode.transform = meshTransform;
			renderNode.node = static_cast<uint32_t>(nodeIndex);
			renderNode.mesh = primitive;
			renderNode.material = primitiveMaterials[primitive];
			renderNode.skin = skin;
			if (node.weights_count != 0) {
				renderNode.morphWeights.reserve(node.weights_count);
				for (cgltf_size weight = 0; weight < node.weights_count; ++weight)
					renderNode.morphWeights.push_back(node.weights[weight]);
			} else {
				renderNode.morphWeights = meshWeights[meshIndex];
			}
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
