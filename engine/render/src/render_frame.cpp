#include "eos/render/renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include "eos/core/log.h"
#include "eos/core/profile.h"
#include "eos/core/timing.h"
#include "eos/render/render_passes.h"

namespace eos::render {
namespace {
constexpr uint32_t kAutoPostFrameCap = 8;
}

Result<void> Renderer::updateFrameData(const View& view, uint32_t width, uint32_t height) {
	const world::Camera& camera = sceneExtractor_.camera();
	const float aspect = static_cast<float>(width) / static_cast<float>(height);
	const world::DirectionalLight& light = sceneExtractor_.lights().keyLight();

	const ShadowCascades& cascades = shadowSystem_.cascades();
	if (auto result = viewData_.update(
			upload_,
			viewBuffer_,
			passParamsBuffer_,
			passParamsOffsets_,
			camera,
			light,
			sceneExtractor_.lights().ambientFraction(),
			cascades,
			width,
			height,
			view.shadows);
		!result) {
		return result;
	}
	if (auto result = shadowSystem_.uploadCascadeParams(
			upload_, passParamsBuffer_, passParamsOffsets_, camera, aspect, width, height, cascades);
		!result) {
		return result;
	}

	characterData_.clear();
	characterData_.reserve(characters_.size());
	characters_.forEach([&](CharacterHandle, const CharacterResource& character) {
		const CharacterDesc& source = character.desc;
		CharacterData data;
		if (source.overrideKeyLight) {
			data.lightDirIntensity = {source.lightDirection, source.illuminance};
			data.lightColor = {source.lightColor, 1.0f};
		} else {
			data.lightDirIntensity = {eos::math::normalize(light.direction), light.illuminance};
			data.lightColor = {light.color, 0.0f};
		}
		data.settings = {
			source.keyLightNormalization,
			source.eyebrowDepthPush,
			source.outlineWidthScale,
			source.overrideKeyLight ? 1.0f : 0.0f};
		characterData_.push_back(data);
	});
	if (auto result = ensureCharacterBuffer(static_cast<uint32_t>(characterData_.size())); !result)
		return result;
	if (!characterData_.empty()) {
		if (auto result = upload_.write(
				characterBuffer_, 0, characterData_.data(), characterData_.size() * sizeof(CharacterData));
			!result) {
			return result;
		}
	}

	++objectFrame_;
	instanceIndices_.assign(drawList_.instanceCount(), 0);
	deform_.beginFrame();
	activeMorphTargets_.clear();
	deformDraws_.assign(drawList_.instanceCount(), DeformDrawInfo{});
	std::vector<PendingDeform> pendingDeforms;
	pendingDeforms.reserve(drawList_.entries().size());
	FlatMap<uint32_t, uint32_t> skinOffsets;
	for (const DrawListEntry& entry : drawList_.entries()) {
		const RenderItem& item = entry.item;
		uint32_t slot = 0;
		const auto found = objectSlots_.find(item.objectId);
		if (found == objectSlots_.end()) {
			if (!freeObjectSlots_.empty()) {
				slot = freeObjectSlots_.back();
				freeObjectSlots_.pop_back();
			} else {
				slot = static_cast<uint32_t>(objectSlotKeys_.size());
				objectSlotKeys_.push_back(0);
				objectSlotLastFrame_.push_back(0);
			}
			objectSlots_.emplace(item.objectId, slot);
			if (objectData_.size() <= slot)
				objectData_.resize(slot + 1);
		} else {
			slot = found->second;
		}
		objectSlotKeys_[slot] = item.objectId;
		objectSlotLastFrame_[slot] = objectFrame_;
		if (entry.instanceIndex >= instanceIndices_.size())
			instanceIndices_.resize(entry.instanceIndex + 1);
		instanceIndices_[entry.instanceIndex] = slot;

		ObjectData& object = objectData_[slot];
		const uint32_t skin = deform_.resolve(item.skin);
		const SkinResource* skinResource = deform_.get(item.skin);
		const Mesh* itemMesh = entry.mesh;
		const bool meshSkinned =
			itemMesh != nullptr &&
			(itemMesh->featureMask & eos::material::featureBit(eos::material::Feature::Skinning)) != 0;
		const bool paletteUsable = skin != 0 && skinResource != nullptr && !skinResource->palette.empty() &&
								   itemMesh != nullptr && itemMesh->maxJointIndex < skinResource->palette.size();
		const bool skinned = meshSkinned && paletteUsable;
		if (skinned) {
			object.model = eos::math::Mat4f::identity();
			object.normalMatrix = eos::math::Mat4f::identity();
		} else if (object.model.data != item.transform.data) {
			object.model = item.transform;
			object.normalMatrix = eos::math::normalMatrix4(item.transform);
		}
		object.id = item.objectId;
		object.edgeGroup = edgeGroups_.resolve(item.edgeGroup);
		object.characterIndex = characters_.resolve(item.character);
		uint32_t skinOffset = 0;
		if (skinned) {
			const auto existing = skinOffsets.find(skin);
			if (existing != skinOffsets.end()) {
				skinOffset = existing->second;
			} else {
				const uint32_t offset = deform_.appendSkinPalette(skinResource->palette);
				skinOffsets.emplace(skin, offset);
				skinOffset = offset;
			}
		}

		uint32_t activeMorphOffset = 0;
		uint32_t activeMorphCount = 0;
		if (itemMesh != nullptr && itemMesh->morphTargetCount != 0) {
			const std::span<const float> weights =
				item.morphWeights.empty() ? std::span<const float>(itemMesh->morphWeights) : item.morphWeights;
			const uint32_t targetCount = std::min(itemMesh->morphTargetCount, static_cast<uint32_t>(weights.size()));
			activeMorphOffset = static_cast<uint32_t>(activeMorphTargets_.size());
			for (uint32_t target = 0; target < targetCount; ++target) {
				const float weight = weights[target];
				if (weight == 0.0f || !std::isfinite(weight))
					continue;
				ActiveMorphTarget active;
				active.runIndex = itemMesh->morphRunOffset + target;
				active.weight = weight;
				activeMorphTargets_.push_back(active);
			}
			activeMorphCount = static_cast<uint32_t>(activeMorphTargets_.size()) - activeMorphOffset;
		}

		const uint32_t variant = (skinned ? kDeformFlagSkinning : 0u) | (activeMorphCount != 0 ? kDeformFlagMorph : 0u);
		if (itemMesh != nullptr && variant != 0) {
			if (entry.instanceIndex < deformDraws_.size())
				deformDraws_[entry.instanceIndex].requiresDeform = true;
			PendingDeform pending;
			pending.instanceIndex = entry.instanceIndex;
			pending.objectId = item.objectId;
			pending.mesh = itemMesh;
			pending.variant = variant;
			pending.paletteBase = skinned ? skinOffset : 0;
			pending.activeMorphOffset = activeMorphOffset;
			pending.activeMorphCount = activeMorphCount;
			pending.skinned = skinned;
			pending.hasOutline = itemMesh->hasOutlineNormals;
			pending.transform = skinned ? eos::math::Mat4f::identity() : item.transform;
			pendingDeforms.push_back(pending);
		}
	}
	for (size_t slot = 0; slot < objectSlotKeys_.size(); ++slot) {
		if (objectSlotKeys_[slot] == 0 || objectSlotLastFrame_[slot] == objectFrame_)
			continue;
		objectSlots_.erase(objectSlotKeys_[slot]);
		objectSlotKeys_[slot] = 0;
		objectData_[slot] = {};
		freeObjectSlots_.push_back(static_cast<uint32_t>(slot));
	}
	if (objectData_.empty())
		objectData_.emplace_back();
	if (auto result = ensureObjectBuffer(static_cast<uint32_t>(objectData_.size())); !result)
		return result;
	const std::span<const eos::math::Mat4f> skinData = deform_.skinData();
	if (auto result = ensureSkinBuffer(static_cast<uint32_t>(skinData.size())); !result)
		return result;
	if (auto result = ensureInstanceIndexBuffer(static_cast<uint32_t>(instanceIndices_.size())); !result)
		return result;
	if (!skinData.empty()) {
		if (auto result = upload_.write(skinBuffer_, 0, skinData.data(), skinData.size() * sizeof(eos::math::Mat4f));
			!result)
			return result;
	}
	if (!instanceIndices_.empty()) {
		if (auto result = upload_.write(
				instanceIndexBuffer_, 0, instanceIndices_.data(), instanceIndices_.size() * sizeof(uint32_t));
			!result)
			return result;
	}
	if (!objectData_.empty()) {
		if (auto result = upload_.write(objectBuffer_, 0, objectData_.data(), objectData_.size() * sizeof(ObjectData));
			!result)
			return result;
	}
	if (auto result = updateDeformFrame(pendingDeforms); !result)
		return result;

	if (auto result = post_.updateFrameData(view, width, height, edgeGroups_, upload_); !result)
		return result;
	return {};
}

Result<void> Renderer::render(
	world::Scene& scene,
	const View& view,
	const wgpu::TextureView& target,
	wgpu::TextureFormat targetFormat,
	uint32_t width,
	uint32_t height) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	if (!target)
		return makeError("render target is null", "eos.render");
	if (width == 0 || height == 0)
		return makeError("render target has zero size", "eos.render");
	stats_.reset();
	timings_.reset();
	const auto phaseTimer = [&](double* slot) { return eos::core::ScopedTimer(timingsEnabled_ ? slot : nullptr); };
	const eos::core::ScopedTimer renderTimer = phaseTimer(&timings_.renderMs);
	const uint64_t frameNumber = ++renderFrame_;
	if (rendersSincePostFrame_ >= kAutoPostFrameCap) {
		post_.beginFrame();
		frameGraph_.advancePoolEpoch();
		++applicationFrame_;
		rendersSincePostFrame_ = 0;
	}
	++rendersSincePostFrame_;
	if (view.depthPrepass && !depthPrepassRequested_) {
		// Depth-prepss pipelines are opt-in and compiled lazily the first time
		// a view enables the flag. Invalidate the cached snapshot so resolve
		// requests the optional pipeline pair.
		depthPrepassRequested_ = true;
		sceneSnapshotValid_ = false;
	}
	{
		EOS_TRACY_ZONE("render.prepare");
		const eos::core::ScopedTimer timer = phaseTimer(&timings_.prepareMs);
		if (auto result = prepareScene(scene, targetFormat, false); !result)
			return result;
	}
	const float aspect = static_cast<float>(width) / static_cast<float>(height);
	const bool cullingEnabled = !debugDisableCulling_;
	const world::Camera& camera = sceneExtractor_.camera();
	const world::DirectionalLight& light = sceneExtractor_.lights().keyLight();
	ShadowCameraCull shadowCameraCull;
	double cullPhaseMs = 0.0;
	double shadowBatchPhaseMs = 0.0;
	{
		EOS_TRACY_ZONE("render.cull");
		const eos::core::ScopedTimer timer(timingsEnabled_ ? &cullPhaseMs : nullptr);
		drawList_.cull(camera, aspect, view.drawDistance, cullingEnabled);
		stats_.culledItems = drawList_.stats().culledItems;
		stats_.unresolvedItems = drawList_.stats().unresolvedItems;
		if (view.shadows) {
			float receiverDistance = camera.shadowDistance;
			if (view.drawDistance > 0.0f)
				receiverDistance = std::min(receiverDistance, view.drawDistance);
			shadowCameraCull.initialize(camera, light, aspect, receiverDistance);
		}
		shadowSystem_.beginFrame();
		shadowSystem_.collectCasters(drawList_.entries(), shadowCameraCull, view.shadows, cullingEnabled);
		world::Camera fitCamera = camera;
		if (view.drawDistance > 0.0f)
			fitCamera.shadowDistance = std::min(fitCamera.shadowDistance, view.drawDistance);
		(void)shadowSystem_.fitCascades(fitCamera, light, aspect, view.shadows);
	}
	{
		EOS_TRACY_ZONE("render.sort");
		const eos::core::ScopedTimer timer = phaseTimer(&timings_.sortMs);
		drawList_.sort();
	}
	{
		const eos::core::ScopedTimer timer(timingsEnabled_ ? &shadowBatchPhaseMs : nullptr);
		drawList_.buildShadowBatches(
			shadowSystem_.cascades(), shadowSystem_.extrusionHits(), view.shadows, cullingEnabled);
		stats_.culledCasters = drawList_.stats().culledCasters;
		stats_.culledCastersPerCascade = drawList_.stats().culledCastersPerCascade;
	}
	if (timingsEnabled_)
		timings_.cullMs = cullPhaseMs + shadowBatchPhaseMs;
	{
		EOS_TRACY_ZONE("render.batch");
		const eos::core::ScopedTimer timer = phaseTimer(&timings_.batchMs);
		drawList_.batch(post_.edgesActive(edgeGroups_), [&](const PipelineRef& depth, const PipelineRef& equal) {
			if (pipelineRegistry_.generation(depth.pipelineId) != depth.generation ||
				pipelineRegistry_.generation(equal.pipelineId) != equal.generation) {
				return false;
			}
			return static_cast<bool>(pipelines_.get(depth.pipelineId)) &&
				   static_cast<bool>(pipelines_.get(equal.pipelineId));
		});
	}
	{
		EOS_TRACY_ZONE("render.upload");
		const eos::core::ScopedTimer timer = phaseTimer(&timings_.uploadMs);
		if (auto result = updateFrameData(view, width, height); !result)
			return result;
	}
	if (!objectBindGroup_)
		return makeError("object bind group is not ready", "eos.render");

	wgpu::CommandBuffer commands;
	{
		EOS_TRACY_ZONE("render.encode");
		const eos::core::ScopedTimer timer = phaseTimer(&timings_.encodeMs);
		frameGraph_.beginFrame(false);

		const auto createTexture = [&](wgpu::TextureFormat format,
									   uint32_t textureWidth,
									   uint32_t textureHeight,
									   uint32_t samples,
									   wgpu::TextureUsage usage,
									   const char* label) {
			TextureDesc descriptor{};
			descriptor.label = label;
			descriptor.format = format;
			descriptor.width = textureWidth;
			descriptor.height = textureHeight;
			descriptor.sampleCount = samples;
			descriptor.usage = usage;
			return frameGraph_.createTexture(descriptor);
		};

		const auto prepassDepth = createTexture(
			wgpu::TextureFormat::Depth32Float,
			width,
			height,
			1,
			wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
			"prepass depth");
		const auto prepassNormal = createTexture(
			wgpu::TextureFormat::RGBA16Float,
			width,
			height,
			1,
			wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
			"prepass normal");
		const auto prepassId = createTexture(
			wgpu::TextureFormat::R32Uint,
			width,
			height,
			1,
			wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
			"prepass id");
		const auto hdrMsaa = createTexture(
			wgpu::TextureFormat::RGBA16Float, width, height, 4, wgpu::TextureUsage::RenderAttachment, "hdr msaa");
		const auto hdrResolved = createTexture(
			wgpu::TextureFormat::RGBA16Float,
			width,
			height,
			1,
			wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
			"hdr resolved");
		const auto depthMsaa =
			createTexture(depthStencilFormat_, width, height, 4, wgpu::TextureUsage::RenderAttachment, "depth msaa");
		const auto finalTarget = frameGraph_.importTexture({}, target, "final");
		const auto csm =
			frameGraph_.importTexture(shadowSystem_.arrayTexture(), shadowSystem_.arrayView(), "shadow cascades");
		FrameBufferHandle deformArena;
		FrameBufferHandle deformBounds;
		if (deformFrameActive_) {
			deformArena = frameGraph_.importBuffer(deformArena_, "deformed vertex arena");
			deformBounds = frameGraph_.importBuffer(deformBoundsBuffer_, "deform bounds");
		}

		const bool edgesActive = post_.edgesActive(edgeGroups_);
		if (edgesActive) {
			// The prepass exists for the screen-space edge mask. When no edge group
			// is enabled its producers are dead and the frame graph culls the pass.
			frameGraph_.preserve(prepassNormal);
			frameGraph_.preserve(prepassId);
			frameGraph_.preserve(prepassDepth);
		}

		DrawRecorder* const drawRecorder = this;
		const std::span<const uint32_t> passOffsets(passParamsOffsets_.data(), passParamsOffsets_.size());
		if (deformFrameActive_) {
			PreDeformPassInputs inputs;
			inputs.arena = deformArena;
			inputs.bindGroup = deformBindGroup_;
			inputs.workgroupsX = deformMaxWorkgroups_;
			inputs.stats = &stats_;
			for (uint32_t variant = 1; variant <= 3; ++variant) {
				inputs.pipelines[variant] = deformPipelines_.get(variant);
				inputs.groupCounts[variant] = deformGroupCounts_[variant];
				inputs.dispatchOffsets[variant] = deformDispatchOffsets_[variant];
			}
			PreDeformPass{}.addToFrameGraph(frameGraph_, std::move(inputs));
			DeformBoundsPassInputs boundsInputs;
			boundsInputs.arena = deformArena;
			boundsInputs.bounds = deformBounds;
			boundsInputs.bindGroup = deformBindGroup_;
			boundsInputs.pipeline = deformPipelines_.get(4);
			boundsInputs.dispatchOffset = deformDispatchOffsets_[0];
			boundsInputs.instanceCount = static_cast<uint32_t>(deformInstances_.size());
			boundsInputs.stats = &stats_;
			DeformBoundsPass{}.addToFrameGraph(frameGraph_, std::move(boundsInputs));
		}
		if (view.shadows) {
			std::array<std::span<const Batch>, kShadowCascadeCount> shadowBatches{};
			for (uint32_t cascade = 0; cascade < kShadowCascadeCount; ++cascade)
				shadowBatches[cascade] = drawList_.shadowBatches(cascade);
			if (auto result = shadowSystem_.addPasses(
					frameGraph_,
					csm,
					passParamsBindGroup_,
					passOffsets,
					objectBindGroup_,
					shadowBatches,
					drawRecorder,
					&stats_,
					deformArena);
				!result) {
				return result;
			}
		}
		{
			PrepassPassInputs inputs;
			inputs.deformArena = deformArena;
			inputs.depth = prepassDepth;
			inputs.normal = prepassNormal;
			inputs.id = prepassId;
			inputs.viewBindGroup = viewBindGroup_;
			inputs.passParamsBindGroup = passParamsBindGroup_;
			inputs.passParamsOffsets = passOffsets;
			inputs.objectBindGroup = objectBindGroup_;
			inputs.batches = drawList_.prepassBatches();
			inputs.stats = &stats_;
			inputs.drawRecorder = drawRecorder;
			PrepassPass{}.addToFrameGraph(frameGraph_, std::move(inputs));
		}
		PostFrameInputs postInputs;
		postInputs.width = width;
		postInputs.height = height;
		postInputs.view = &view;
		postInputs.hdrResolved = hdrResolved;
		postInputs.finalTarget = finalTarget;
		postInputs.prepassDepth = prepassDepth;
		postInputs.prepassNormal = prepassNormal;
		postInputs.prepassId = prepassId;
		postInputs.edgeGroups = &edgeGroups_;
		postInputs.stats = &stats_;
		auto postPasses = post_.addPrepassPasses(frameGraph_, postInputs, pipelines_);
		if (!postPasses)
			return makeError(postPasses.error().message, postPasses.error().code);
		if (view.depthPrepass) {
			DepthPrepassPassInputs inputs;
			inputs.deformArena = deformArena;
			inputs.depth = depthMsaa;
			inputs.viewBindGroup = viewBindGroup_;
			inputs.passParamsBindGroup = passParamsBindGroup_;
			inputs.passParamsOffsets = passOffsets;
			inputs.objectBindGroup = objectBindGroup_;
			inputs.forwardDraws = drawList_.forwardDraws();
			inputs.stats = &stats_;
			inputs.drawRecorder = drawRecorder;
			DepthPrepassPass{}.addToFrameGraph(frameGraph_, std::move(inputs));
		}
		{
			ForwardPassInputs inputs;
			inputs.deformArena = deformArena;
			inputs.color = hdrMsaa;
			inputs.resolved = hdrResolved;
			inputs.depth = depthMsaa;
			inputs.csm = csm;
			inputs.depthPrepass = view.depthPrepass;
			inputs.viewBindGroup = viewBindGroup_;
			inputs.passParamsBindGroup = passParamsBindGroup_;
			inputs.passParamsOffsets = passOffsets;
			inputs.objectBindGroup = objectBindGroup_;
			inputs.forwardDraws = drawList_.forwardDraws();
			inputs.stats = &stats_;
			inputs.drawRecorder = drawRecorder;
			ForwardPass{}.addToFrameGraph(frameGraph_, std::move(inputs));
		}
		if (auto result = post_.addPasses(frameGraph_, postInputs, *postPasses, pipelines_); !result)
			return result;

		++stats_.wgpuCalls;
		wgpu::CommandEncoder encoder = device_.CreateCommandEncoder();
		frameGraph_.compile();
		(void)timestamps_.beginFrame(frameNumber);
		frameGraph_.execute(encoder);
		if (deformFrameActive_)
			issueBoundsReadback(encoder, static_cast<uint32_t>(deformInstances_.size()));
		++stats_.wgpuCalls;
		commands = encoder.Finish();
	}
	{
		EOS_TRACY_ZONE("render.submit");
		const eos::core::ScopedTimer timer = phaseTimer(&timings_.submitMs);
		queue_.Submit(1, &commands);
		++stats_.wgpuCalls;
		shadowSystem_.commitPasses();
		timestamps_.afterSubmit(queue_);
		if (deformFrameActive_)
			afterBoundsSubmit();
	}
	return {};
}

} // namespace eos::render
