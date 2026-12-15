#include "eos/render/render_passes.h"

namespace eos::render {

void ShadowPass::addToFrameGraph(FrameGraph& graph, PassResources& resources) {
	graph.addPass("shadow").sideEffect().execute(
		[&resources](PassContext& context) { ShadowPass{}.record(resources, context); });
}

void PrepassPass::addToFrameGraph(
	FrameGraph& graph,
	PassResources& resources,
	FrameTextureHandle depth,
	FrameTextureHandle normal,
	FrameTextureHandle id) {
	graph.addPass("prepass").write(depth).write(normal).write(id).execute(
		[&resources, depth, normal, id](PassContext& context) {
			PrepassPass{}.record(resources, context, depth, normal, id);
		});
}

void ForwardPass::addToFrameGraph(
	FrameGraph& graph,
	PassResources& resources,
	FrameTextureHandle color,
	FrameTextureHandle resolved,
	FrameTextureHandle depth) {
	graph.addPass("forward").write(color).write(resolved).write(depth).execute(
		[&resources, color, resolved, depth](PassContext& context) {
			ForwardPass{}.record(resources, context, color, resolved, depth);
		});
}

void EdgeMaskPass::addToFrameGraph(
	FrameGraph& graph,
	PassResources& resources,
	FrameTextureHandle depth,
	FrameTextureHandle normal,
	FrameTextureHandle id,
	FrameTextureHandle mask) {
	graph.addPass("edge mask")
		.read(depth)
		.read(normal)
		.read(id)
		.write(mask)
		.execute([&resources, mask](PassContext& context) { EdgeMaskPass{}.record(resources, context, mask); });
}

void EdgePass::addToFrameGraph(
	FrameGraph& graph,
	PassResources& resources,
	FrameTextureHandle target,
	FrameTextureHandle mask) {
	graph.addPass("edges").read(target).read(mask).write(target).execute(
		[&resources, target](PassContext& context) { EdgePass{}.record(resources, context, target); });
}

void BloomDownPass::addToFrameGraph(
	FrameGraph& graph,
	PassResources& resources,
	uint32_t index,
	FrameTextureHandle source,
	FrameTextureHandle target) {
	graph.addPass("bloom down").read(source).write(target).execute([&resources, index, target](PassContext& context) {
		BloomDownPass{}.record(resources, context, index, target);
	});
}

void BloomUpPass::addToFrameGraph(
	FrameGraph& graph,
	PassResources& resources,
	uint32_t index,
	FrameTextureHandle source,
	FrameTextureHandle target) {
	graph.addPass("bloom up")
		.read(source)
		.read(target)
		.write(target)
		.execute([&resources, index, target](PassContext& context) {
			BloomUpPass{}.record(resources, context, index, target);
		});
}

void OutputPass::addToFrameGraph(
	FrameGraph& graph,
	PassResources& resources,
	FrameTextureHandle resolved,
	FrameTextureHandle target) {
	graph.addPass("output").read(resolved).write(target).execute(
		[&resources, target](PassContext& context) { OutputPass{}.record(resources, context, target); });
}

void ShadowPass::record(PassResources& resources, PassContext& context) {
	for (uint32_t cascade = 0; cascade < kShadowCascadeCount; ++cascade) {
		wgpu::RenderPassDepthStencilAttachment depthAttachment{};
		depthAttachment.view = resources.shadowCascadeViews[cascade];
		depthAttachment.depthLoadOp = wgpu::LoadOp::Clear;
		depthAttachment.depthStoreOp = wgpu::StoreOp::Store;
		depthAttachment.depthClearValue = 0.0f;

		wgpu::RenderPassDescriptor descriptor{};
		descriptor.label = "shadow";
		descriptor.colorAttachmentCount = 0;
		descriptor.colorAttachments = nullptr;
		descriptor.depthStencilAttachment = &depthAttachment;

		wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
		pass.SetBindGroup(0, resources.shadowCastingBindGroup);
		pass.SetBindGroup(1, resources.passParamsBindGroup, 1, &resources.passParamsOffsets[4 + cascade]);
		pass.SetBindGroup(3, resources.objectBindGroup);
		resources.draw(pass, resources.shadowBatches, eos::material::PassKind::Shadow);
		pass.End();
	}
}

void PrepassPass::record(
	PassResources& resources,
	PassContext& context,
	FrameTextureHandle depth,
	FrameTextureHandle normal,
	FrameTextureHandle id) {
	wgpu::RenderPassColorAttachment colorAttachments[2]{};
	colorAttachments[0].view = context.view(normal);
	colorAttachments[0].loadOp = wgpu::LoadOp::Clear;
	colorAttachments[0].storeOp = wgpu::StoreOp::Store;
	colorAttachments[0].clearValue = {0.5, 0.5, 1.0, 1.0};
	colorAttachments[1].view = context.view(id);
	colorAttachments[1].loadOp = wgpu::LoadOp::Clear;
	colorAttachments[1].storeOp = wgpu::StoreOp::Store;
	colorAttachments[1].clearValue = {0.0, 0.0, 0.0, 0.0};

	wgpu::RenderPassDepthStencilAttachment depthAttachment{};
	depthAttachment.view = context.view(depth);
	depthAttachment.depthLoadOp = wgpu::LoadOp::Clear;
	depthAttachment.depthStoreOp = wgpu::StoreOp::Store;
	depthAttachment.depthClearValue = 0.0f;

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "prepass";
	descriptor.colorAttachmentCount = 2;
	descriptor.colorAttachments = colorAttachments;
	descriptor.depthStencilAttachment = &depthAttachment;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetBindGroup(0, resources.viewBindGroup);
	pass.SetBindGroup(1, resources.passParamsBindGroup, 1, &resources.passParamsOffsets[0]);
	pass.SetBindGroup(3, resources.objectBindGroup);
	++resources.stats->passes;
	resources.draw(pass, resources.prepassBatches, eos::material::PassKind::Prepass);
	pass.End();
}

void ForwardPass::record(
	PassResources& resources,
	PassContext& context,
	FrameTextureHandle color,
	FrameTextureHandle resolved,
	FrameTextureHandle depth) {
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(color);
	colorAttachment.resolveTarget = context.view(resolved);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	// The MSAA colour is resolved into hdrResolved and never read again.
	colorAttachment.storeOp = wgpu::StoreOp::Discard;
	colorAttachment.clearValue = {0.01, 0.01, 0.012, 1.0};

	wgpu::RenderPassDepthStencilAttachment depthAttachment{};
	depthAttachment.view = context.view(depth);
	depthAttachment.depthLoadOp = wgpu::LoadOp::Clear;
	// The forward MSAA depth/stencil is pass-local; screen-space edges use the
	// single-sample prepass depth target instead.
	depthAttachment.depthStoreOp = wgpu::StoreOp::Discard;
	depthAttachment.depthClearValue = 0.0f;
	depthAttachment.stencilLoadOp = wgpu::LoadOp::Clear;
	depthAttachment.stencilStoreOp = wgpu::StoreOp::Discard;
	depthAttachment.stencilClearValue = 0;

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "forward";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;
	descriptor.depthStencilAttachment = &depthAttachment;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetBindGroup(0, resources.viewBindGroup);
	pass.SetBindGroup(1, resources.passParamsBindGroup, 1, &resources.passParamsOffsets[1]);
	pass.SetBindGroup(3, resources.objectBindGroup);
	++resources.stats->passes;
	for (const ForwardDraw& draw : resources.forwardDraws) {
		const std::span<const Batch> batch(&draw.batch, 1);
		resources.draw(pass, batch, draw.kind);
	}
	pass.End();
}

void EdgeMaskPass::record(PassResources& resources, PassContext& context, FrameTextureHandle target) {
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(target);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.0, 0.0, 0.0, 0.0};

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "edge mask";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	if (!resources.edgeMaskPipeline || !resources.edgeMaskBindGroup) {
		++resources.stats->passes;
		return;
	}
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(resources.edgeMaskPipeline);
	pass.SetBindGroup(0, resources.edgeMaskBindGroup);
	pass.Draw(3);
	pass.End();

	++resources.stats->passes;
	++resources.stats->draws;
	resources.stats->bindGroups += 1;
	++resources.stats->pipelineBinds;
}

void EdgePass::record(PassResources& resources, PassContext& context, FrameTextureHandle target) {
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(target);
	colorAttachment.loadOp = wgpu::LoadOp::Load;
	colorAttachment.storeOp = wgpu::StoreOp::Store;

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "edges";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	if (!resources.edgePipeline || !resources.edgeBindGroup) {
		++resources.stats->passes;
		return;
	}
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(resources.edgePipeline);
	pass.SetBindGroup(0, resources.edgeBindGroup);
	pass.Draw(3);
	pass.End();

	++resources.stats->passes;
	++resources.stats->draws;
	resources.stats->bindGroups += 1;
	++resources.stats->pipelineBinds;
}

void BloomDownPass::record(PassResources& resources, PassContext& context, uint32_t index, FrameTextureHandle target) {
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(target);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.0, 0.0, 0.0, 0.0};

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "bloom down";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	if (!resources.bloomDownPipeline || index >= resources.bloomDownBindGroups.size() ||
		!resources.bloomDownBindGroups[index]) {
		++resources.stats->passes;
		return;
	}
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(resources.bloomDownPipeline);
	pass.SetBindGroup(0, resources.bloomDownBindGroups[index]);
	pass.Draw(3);
	pass.End();

	++resources.stats->passes;
	++resources.stats->draws;
	resources.stats->bindGroups += 1;
	++resources.stats->pipelineBinds;
}

void BloomUpPass::record(PassResources& resources, PassContext& context, uint32_t index, FrameTextureHandle target) {
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(target);
	colorAttachment.loadOp = wgpu::LoadOp::Load;
	colorAttachment.storeOp = wgpu::StoreOp::Store;

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "bloom up";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	if (!resources.bloomUpPipeline || index >= resources.bloomUpBindGroups.size() ||
		!resources.bloomUpBindGroups[index]) {
		++resources.stats->passes;
		return;
	}
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(resources.bloomUpPipeline);
	pass.SetBindGroup(0, resources.bloomUpBindGroups[index]);
	pass.Draw(3);
	pass.End();

	++resources.stats->passes;
	++resources.stats->draws;
	resources.stats->bindGroups += 1;
	++resources.stats->pipelineBinds;
}

void OutputPass::record(PassResources& resources, PassContext& context, FrameTextureHandle target) {
	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(target);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.0f, 0.0f, 0.0f, 1.0f};

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "output";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(resources.outputPipeline);
	pass.SetBindGroup(0, resources.hdrBindGroup);
	pass.SetBindGroup(1, resources.outputParamsBindGroup);
	pass.Draw(3);
	pass.End();

	++resources.stats->passes;
	++resources.stats->draws;
	resources.stats->bindGroups += 2;
	++resources.stats->pipelineBinds;
}

} // namespace eos::render
