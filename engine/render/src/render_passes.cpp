#include "eos/render/render_passes.h"

#include <string>
#include <utility>

#include "eos/core/profile.h"

namespace eos::render {

void PreDeformPass::addToFrameGraph(FrameGraph& graph, PreDeformPassInputs inputs) {
	PassBuilder builder = graph.addComputePass("pre-deform");
	if (inputs.arena)
		builder.write(inputs.arena);
	builder.execute([inputs = std::move(inputs)](PassContext& context) { PreDeformPass{}.record(inputs, context); });
}

void DeformBoundsPass::addToFrameGraph(FrameGraph& graph, DeformBoundsPassInputs inputs) {
	PassBuilder builder = graph.addComputePass("deform bounds");
	if (inputs.arena)
		builder.read(inputs.arena);
	if (inputs.bounds)
		builder.write(inputs.bounds);
	builder.execute([inputs = std::move(inputs)](PassContext& context) { DeformBoundsPass{}.record(inputs, context); });
}

void ShadowPass::addToFrameGraph(FrameGraph& graph, ShadowPassInputs inputs) {
	for (uint32_t cascade = 0; cascade < kShadowCascadeCount; ++cascade) {
		if (!inputs.addCascade[cascade])
			continue;
		ShadowPassInputs single = inputs;
		single.cascade = cascade;
		single.batches = inputs.batchesByCascade[cascade];
		PassBuilder builder = graph.addPass("shadow " + std::to_string(cascade)).write(inputs.csm);
		if (inputs.deformArena)
			builder.read(inputs.deformArena);
		builder.execute([single = std::move(single)](PassContext& context) { ShadowPass{}.record(single, context); });
	}
}

void PrepassPass::addToFrameGraph(FrameGraph& graph, PrepassPassInputs inputs) {
	PassBuilder builder = graph.addPass("prepass").write(inputs.depth).write(inputs.normal).write(inputs.id);
	if (inputs.deformArena)
		builder.read(inputs.deformArena);
	builder.execute([inputs = std::move(inputs)](PassContext& context) { PrepassPass{}.record(inputs, context); });
}

void DepthPrepassPass::addToFrameGraph(FrameGraph& graph, DepthPrepassPassInputs inputs) {
	PassBuilder builder = graph.addPass("depth prepass").write(inputs.depth);
	if (inputs.deformArena)
		builder.read(inputs.deformArena);
	builder.execute([inputs = std::move(inputs)](PassContext& context) { DepthPrepassPass{}.record(inputs, context); });
}

void ForwardPass::addToFrameGraph(FrameGraph& graph, ForwardPassInputs inputs) {
	PassBuilder builder = graph.addPass("forward").read(inputs.csm).write(inputs.color).write(inputs.resolved);
	if (inputs.deformArena)
		builder.read(inputs.deformArena);
	if (inputs.depthPrepass)
		builder.read(inputs.depth);
	builder.write(inputs.depth).execute([inputs = std::move(inputs)](PassContext& context) {
		ForwardPass{}.record(inputs, context);
	});
}

void EdgeMaskPass::addToFrameGraph(FrameGraph& graph, EdgeMaskPassInputs inputs) {
	graph.addPass("edge mask")
		.read(inputs.depth)
		.read(inputs.normal)
		.read(inputs.id)
		.write(inputs.target)
		.execute([inputs = std::move(inputs)](PassContext& context) { EdgeMaskPass{}.record(inputs, context); });
}

void EdgePass::addToFrameGraph(FrameGraph& graph, EdgePassInputs inputs) {
	graph.addPass("edges")
		.read(inputs.target)
		.read(inputs.mask)
		.write(inputs.target)
		.execute([inputs = std::move(inputs)](PassContext& context) { EdgePass{}.record(inputs, context); });
}

void BloomDownPass::addToFrameGraph(FrameGraph& graph, BloomDownPassInputs inputs) {
	graph.addPass("bloom down")
		.read(inputs.source)
		.write(inputs.target)
		.execute([inputs = std::move(inputs)](PassContext& context) { BloomDownPass{}.record(inputs, context); });
}

void BloomUpPass::addToFrameGraph(FrameGraph& graph, BloomUpPassInputs inputs) {
	graph.addPass("bloom up")
		.read(inputs.source)
		.read(inputs.target)
		.write(inputs.target)
		.execute([inputs = std::move(inputs)](PassContext& context) { BloomUpPass{}.record(inputs, context); });
}

void OutputPass::addToFrameGraph(FrameGraph& graph, OutputPassInputs inputs) {
	graph.addPass("output")
		.read(inputs.resolved)
		.write(inputs.target)
		.execute([inputs = std::move(inputs)](PassContext& context) { OutputPass{}.record(inputs, context); });
}

void PreDeformPass::record(const PreDeformPassInputs& inputs, PassContext& context) {
	EOS_TRACY_ZONE("pass.pre-deform");
	if (!inputs.bindGroup || inputs.workgroupsX == 0)
		return;
	const wgpu::PassTimestampWrites timestamp = context.timestampWrites();
	wgpu::ComputePassDescriptor descriptor{};
	descriptor.label = "pre-deform";
	if (timestamp.querySet)
		descriptor.timestampWrites = &timestamp;
	wgpu::ComputePassEncoder pass = context.encoder.BeginComputePass(&descriptor);
	uint32_t wgpuCalls = 2;
	for (uint32_t variant = 1; variant <= 3; ++variant) {
		if (inputs.groupCounts[variant] == 0 || !inputs.pipelines[variant])
			continue;
		pass.SetPipeline(inputs.pipelines[variant]);
		pass.SetBindGroup(0, inputs.bindGroup, 1, &inputs.dispatchOffsets[variant]);
		pass.DispatchWorkgroups(inputs.workgroupsX, inputs.groupCounts[variant], 1);
		wgpuCalls += 3;
	}
	pass.End();
	++wgpuCalls;
	if (inputs.stats != nullptr)
		inputs.stats->wgpuCalls += wgpuCalls;
}

void DeformBoundsPass::record(const DeformBoundsPassInputs& inputs, PassContext& context) {
	EOS_TRACY_ZONE("pass.deform bounds");
	if (!inputs.bindGroup || !inputs.pipeline || inputs.instanceCount == 0)
		return;
	const wgpu::PassTimestampWrites timestamp = context.timestampWrites();
	wgpu::ComputePassDescriptor descriptor{};
	descriptor.label = "deform bounds";
	if (timestamp.querySet)
		descriptor.timestampWrites = &timestamp;
	wgpu::ComputePassEncoder pass = context.encoder.BeginComputePass(&descriptor);
	pass.SetPipeline(inputs.pipeline);
	pass.SetBindGroup(0, inputs.bindGroup, 1, &inputs.dispatchOffset);
	pass.DispatchWorkgroups(inputs.instanceCount, 1, 1);
	pass.End();
	if (inputs.stats != nullptr)
		inputs.stats->wgpuCalls += 6;
}

void ShadowPass::record(const ShadowPassInputs& inputs, PassContext& context) {
	EOS_TRACY_ZONE("pass.shadow");
	const uint32_t cascade = inputs.cascade;
	wgpu::RenderPassDepthStencilAttachment depthAttachment{};
	depthAttachment.view = inputs.cascadeViews[cascade];
	depthAttachment.depthLoadOp = wgpu::LoadOp::Clear;
	depthAttachment.depthStoreOp = wgpu::StoreOp::Store;
	depthAttachment.depthClearValue = 0.0f;

	const wgpu::PassTimestampWrites timestamp = context.timestampWrites();
	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "shadow";
	descriptor.colorAttachmentCount = 0;
	descriptor.colorAttachments = nullptr;
	descriptor.depthStencilAttachment = &depthAttachment;
	if (timestamp.querySet)
		descriptor.timestampWrites = &timestamp;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	DrawStateFilter filter(pass);
	++filter.wgpuCalls;
	if (!inputs.batches.empty()) {
		pass.SetBindGroup(0, inputs.shadowCastingBindGroup);
		pass.SetBindGroup(1, inputs.passParamsBindGroup, 1, &inputs.passParamsOffsets[4 + cascade]);
		pass.SetBindGroup(3, inputs.objectBindGroup);
		filter.wgpuCalls += 3;
		filter.bindGroups += 3;
		if (inputs.drawRecorder != nullptr)
			inputs.drawRecorder->drawBatches(inputs.batches, eos::material::PassKind::Shadow, filter);
	}
	pass.End();
	++filter.wgpuCalls;
	if (inputs.stats != nullptr)
		filter.commit(*inputs.stats);
}

void PrepassPass::record(const PrepassPassInputs& inputs, PassContext& context) {
	EOS_TRACY_ZONE("pass.prepass");
	wgpu::RenderPassColorAttachment colorAttachments[2]{};
	colorAttachments[0].view = context.view(inputs.normal);
	colorAttachments[0].loadOp = wgpu::LoadOp::Clear;
	colorAttachments[0].storeOp = wgpu::StoreOp::Store;
	colorAttachments[0].clearValue = {0.5, 0.5, 1.0, 1.0};
	colorAttachments[1].view = context.view(inputs.id);
	colorAttachments[1].loadOp = wgpu::LoadOp::Clear;
	colorAttachments[1].storeOp = wgpu::StoreOp::Store;
	colorAttachments[1].clearValue = {0.0, 0.0, 0.0, 0.0};

	wgpu::RenderPassDepthStencilAttachment depthAttachment{};
	depthAttachment.view = context.view(inputs.depth);
	depthAttachment.depthLoadOp = wgpu::LoadOp::Clear;
	depthAttachment.depthStoreOp = wgpu::StoreOp::Store;
	depthAttachment.depthClearValue = 0.0f;

	const wgpu::PassTimestampWrites timestamp = context.timestampWrites();
	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "prepass";
	descriptor.colorAttachmentCount = 2;
	descriptor.colorAttachments = colorAttachments;
	descriptor.depthStencilAttachment = &depthAttachment;
	if (timestamp.querySet)
		descriptor.timestampWrites = &timestamp;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	DrawStateFilter filter(pass);
	++filter.passes;
	++filter.wgpuCalls;
	pass.SetBindGroup(0, inputs.viewBindGroup);
	pass.SetBindGroup(1, inputs.passParamsBindGroup, 1, &inputs.passParamsOffsets[0]);
	pass.SetBindGroup(3, inputs.objectBindGroup);
	filter.wgpuCalls += 3;
	filter.bindGroups += 3;
	if (inputs.drawRecorder != nullptr)
		inputs.drawRecorder->drawBatches(inputs.batches, eos::material::PassKind::Prepass, filter);
	pass.End();
	++filter.wgpuCalls;
	if (inputs.stats != nullptr)
		filter.commit(*inputs.stats);
}

void DepthPrepassPass::record(const DepthPrepassPassInputs& inputs, PassContext& context) {
	EOS_TRACY_ZONE("pass.depth prepass");
	wgpu::RenderPassDepthStencilAttachment depthAttachment{};
	depthAttachment.view = context.view(inputs.depth);
	depthAttachment.depthLoadOp = wgpu::LoadOp::Clear;
	depthAttachment.depthStoreOp = wgpu::StoreOp::Store;
	depthAttachment.depthClearValue = 0.0f;
	depthAttachment.stencilLoadOp = wgpu::LoadOp::Clear;
	depthAttachment.stencilStoreOp = wgpu::StoreOp::Discard;
	depthAttachment.stencilClearValue = 0;

	const wgpu::PassTimestampWrites timestamp = context.timestampWrites();
	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "depth prepass";
	descriptor.colorAttachmentCount = 0;
	descriptor.colorAttachments = nullptr;
	descriptor.depthStencilAttachment = &depthAttachment;
	if (timestamp.querySet)
		descriptor.timestampWrites = &timestamp;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	DrawStateFilter filter(pass);
	++filter.passes;
	++filter.wgpuCalls;
	pass.SetBindGroup(0, inputs.viewBindGroup);
	pass.SetBindGroup(1, inputs.passParamsBindGroup, 1, &inputs.passParamsOffsets[0]);
	pass.SetBindGroup(3, inputs.objectBindGroup);
	filter.wgpuCalls += 3;
	filter.bindGroups += 3;
	if (inputs.drawRecorder != nullptr) {
		for (const ForwardDraw& draw : inputs.forwardDraws) {
			if (draw.kind != eos::material::PassKind::Forward)
				continue;
			const std::span<const Batch> batch(&draw.batch, 1);
			inputs.drawRecorder->drawBatches(batch, draw.kind, filter, ForwardDepthMode::DepthPrepass);
		}
	}
	pass.End();
	++filter.wgpuCalls;
	if (inputs.stats != nullptr)
		filter.commit(*inputs.stats);
}

void ForwardPass::record(const ForwardPassInputs& inputs, PassContext& context) {
	EOS_TRACY_ZONE("pass.forward");
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(inputs.color);
	colorAttachment.resolveTarget = context.view(inputs.resolved);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	// The MSAA colour is resolved into hdrResolved and never read again.
	colorAttachment.storeOp = wgpu::StoreOp::Discard;
	colorAttachment.clearValue = {0.01, 0.01, 0.012, 1.0};

	wgpu::RenderPassDepthStencilAttachment depthAttachment{};
	depthAttachment.view = context.view(inputs.depth);
	depthAttachment.depthLoadOp = inputs.depthPrepass ? wgpu::LoadOp::Load : wgpu::LoadOp::Clear;
	// The forward MSAA depth/stencil is pass-local; screen-space edges use the
	// single-sample prepass depth target instead.
	depthAttachment.depthStoreOp = wgpu::StoreOp::Discard;
	depthAttachment.depthClearValue = 0.0f;
	depthAttachment.stencilLoadOp = wgpu::LoadOp::Clear;
	depthAttachment.stencilStoreOp = wgpu::StoreOp::Discard;
	depthAttachment.stencilClearValue = 0;

	const wgpu::PassTimestampWrites timestamp = context.timestampWrites();
	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "forward";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;
	descriptor.depthStencilAttachment = &depthAttachment;
	if (timestamp.querySet)
		descriptor.timestampWrites = &timestamp;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	DrawStateFilter filter(pass);
	++filter.passes;
	++filter.wgpuCalls;
	pass.SetBindGroup(0, inputs.viewBindGroup);
	pass.SetBindGroup(1, inputs.passParamsBindGroup, 1, &inputs.passParamsOffsets[1]);
	pass.SetBindGroup(3, inputs.objectBindGroup);
	filter.wgpuCalls += 3;
	filter.bindGroups += 3;
	for (const ForwardDraw& draw : inputs.forwardDraws) {
		const std::span<const Batch> batch(&draw.batch, 1);
		if (inputs.drawRecorder != nullptr) {
			inputs.drawRecorder->drawBatches(
				batch,
				draw.kind,
				filter,
				inputs.depthPrepass ? ForwardDepthMode::ForwardEqual : ForwardDepthMode::Default);
		}
	}
	pass.End();
	++filter.wgpuCalls;
	if (inputs.stats != nullptr)
		filter.commit(*inputs.stats);
}

void EdgeMaskPass::record(const EdgeMaskPassInputs& inputs, PassContext& context) {
	EOS_TRACY_ZONE("pass.edge mask");
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(inputs.target);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.0, 0.0, 0.0, 0.0};

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "edge mask";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	const wgpu::BindGroup bindGroup = inputs.resolveBindGroup ? inputs.resolveBindGroup(context) : wgpu::BindGroup{};
	if (!inputs.pipeline || !bindGroup) {
		if (inputs.stats != nullptr)
			++inputs.stats->passes;
		return;
	}
	const wgpu::PassTimestampWrites timestamp = context.timestampWrites();
	if (timestamp.querySet)
		descriptor.timestampWrites = &timestamp;
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	DrawStateFilter filter(pass);
	filter.passes = 1;
	filter.draws = 1;
	filter.bindGroups = 1;
	filter.pipelineBinds = 1;
	filter.wgpuCalls = 5;
	pass.SetPipeline(inputs.pipeline);
	pass.SetBindGroup(0, bindGroup);
	pass.Draw(3);
	pass.End();
	if (inputs.stats != nullptr)
		filter.commit(*inputs.stats);
}

void EdgePass::record(const EdgePassInputs& inputs, PassContext& context) {
	EOS_TRACY_ZONE("pass.edges");
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(inputs.target);
	colorAttachment.loadOp = wgpu::LoadOp::Load;
	colorAttachment.storeOp = wgpu::StoreOp::Store;

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "edges";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	const wgpu::BindGroup bindGroup = inputs.resolveBindGroup ? inputs.resolveBindGroup(context) : wgpu::BindGroup{};
	if (!inputs.pipeline || !bindGroup) {
		if (inputs.stats != nullptr)
			++inputs.stats->passes;
		return;
	}
	const wgpu::PassTimestampWrites timestamp = context.timestampWrites();
	if (timestamp.querySet)
		descriptor.timestampWrites = &timestamp;
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	DrawStateFilter filter(pass);
	filter.passes = 1;
	filter.draws = 1;
	filter.bindGroups = 1;
	filter.pipelineBinds = 1;
	filter.wgpuCalls = 5;
	pass.SetPipeline(inputs.pipeline);
	pass.SetBindGroup(0, bindGroup);
	pass.Draw(3);
	pass.End();
	if (inputs.stats != nullptr)
		filter.commit(*inputs.stats);
}

void BloomDownPass::record(const BloomDownPassInputs& inputs, PassContext& context) {
	EOS_TRACY_ZONE("pass.bloom down");
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(inputs.target);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.0, 0.0, 0.0, 0.0};

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "bloom down";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	const wgpu::BindGroup bindGroup = inputs.resolveBindGroup ? inputs.resolveBindGroup(context) : wgpu::BindGroup{};
	if (!inputs.pipeline || !bindGroup) {
		if (inputs.stats != nullptr)
			++inputs.stats->passes;
		return;
	}
	const wgpu::PassTimestampWrites timestamp = context.timestampWrites();
	if (timestamp.querySet)
		descriptor.timestampWrites = &timestamp;
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	DrawStateFilter filter(pass);
	filter.passes = 1;
	filter.draws = 1;
	filter.bindGroups = 1;
	filter.pipelineBinds = 1;
	filter.wgpuCalls = 5;
	pass.SetPipeline(inputs.pipeline);
	pass.SetBindGroup(0, bindGroup);
	pass.Draw(3);
	pass.End();
	if (inputs.stats != nullptr)
		filter.commit(*inputs.stats);
}

void BloomUpPass::record(const BloomUpPassInputs& inputs, PassContext& context) {
	EOS_TRACY_ZONE("pass.bloom up");
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(inputs.target);
	colorAttachment.loadOp = wgpu::LoadOp::Load;
	colorAttachment.storeOp = wgpu::StoreOp::Store;

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "bloom up";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	const wgpu::BindGroup bindGroup = inputs.resolveBindGroup ? inputs.resolveBindGroup(context) : wgpu::BindGroup{};
	if (!inputs.pipeline || !bindGroup) {
		if (inputs.stats != nullptr)
			++inputs.stats->passes;
		return;
	}
	const wgpu::PassTimestampWrites timestamp = context.timestampWrites();
	if (timestamp.querySet)
		descriptor.timestampWrites = &timestamp;
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	DrawStateFilter filter(pass);
	filter.passes = 1;
	filter.draws = 1;
	filter.bindGroups = 1;
	filter.pipelineBinds = 1;
	filter.wgpuCalls = 5;
	pass.SetPipeline(inputs.pipeline);
	pass.SetBindGroup(0, bindGroup);
	pass.Draw(3);
	pass.End();
	if (inputs.stats != nullptr)
		filter.commit(*inputs.stats);
}

void OutputPass::record(const OutputPassInputs& inputs, PassContext& context) {
	EOS_TRACY_ZONE("pass.output");
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(inputs.target);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.0f, 0.0f, 0.0f, 1.0f};

	const wgpu::PassTimestampWrites timestamp = context.timestampWrites();
	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "output";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;
	if (timestamp.querySet)
		descriptor.timestampWrites = &timestamp;

	const wgpu::BindGroup hdrBindGroup =
		inputs.resolveHdrBindGroup ? inputs.resolveHdrBindGroup(context) : wgpu::BindGroup{};
	const wgpu::BindGroup paramsBindGroup =
		inputs.resolveOutputParamsBindGroup ? inputs.resolveOutputParamsBindGroup(context) : wgpu::BindGroup{};
	if (!hdrBindGroup || !paramsBindGroup) {
		if (inputs.stats != nullptr)
			++inputs.stats->passes;
		return;
	}
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	DrawStateFilter filter(pass);
	filter.passes = 1;
	filter.draws = 1;
	filter.bindGroups = 2;
	filter.pipelineBinds = 1;
	filter.wgpuCalls = 6;
	pass.SetPipeline(inputs.pipeline);
	pass.SetBindGroup(0, hdrBindGroup);
	pass.SetBindGroup(1, paramsBindGroup);
	pass.Draw(3);
	pass.End();
	if (inputs.stats != nullptr)
		filter.commit(*inputs.stats);
}

} // namespace eos::render
