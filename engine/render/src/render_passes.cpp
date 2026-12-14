#include "eos/render/render_passes.h"

#include "eos/render/renderer.h"

namespace eos::render {

void ShadowPass::addToFrameGraph(Renderer& renderer, FrameGraph& graph) {
	graph.addPass("shadow").sideEffect().execute(
		[&renderer](PassContext& context) { ShadowPass{}.record(renderer, context); });
}

void PrepassPass::addToFrameGraph(
	Renderer& renderer,
	FrameGraph& graph,
	FrameTextureHandle depth,
	FrameTextureHandle normal,
	FrameTextureHandle id) {
	graph.addPass("prepass").write(depth).write(normal).write(id).execute(
		[&renderer, depth, normal, id](PassContext& context) {
			PrepassPass{}.record(renderer, context, depth, normal, id);
		});
}

void ForwardPass::addToFrameGraph(
	Renderer& renderer,
	FrameGraph& graph,
	FrameTextureHandle color,
	FrameTextureHandle resolved,
	FrameTextureHandle depth) {
	graph.addPass("forward").write(color).write(resolved).write(depth).execute(
		[&renderer, color, resolved, depth](PassContext& context) {
			ForwardPass{}.record(renderer, context, color, resolved, depth);
		});
}

void EdgeMaskPass::addToFrameGraph(
	Renderer& renderer,
	FrameGraph& graph,
	FrameTextureHandle depth,
	FrameTextureHandle normal,
	FrameTextureHandle id,
	FrameTextureHandle mask) {
	graph.addPass("edge mask")
		.read(depth)
		.read(normal)
		.read(id)
		.write(mask)
		.execute([&renderer, mask](PassContext& context) { EdgeMaskPass{}.record(renderer, context, mask); });
}

void EdgePass::addToFrameGraph(
	Renderer& renderer,
	FrameGraph& graph,
	FrameTextureHandle target,
	FrameTextureHandle mask) {
	graph.addPass("edges").read(target).read(mask).write(target).execute(
		[&renderer, target](PassContext& context) { EdgePass{}.record(renderer, context, target); });
}

void OutputPass::addToFrameGraph(
	Renderer& renderer,
	FrameGraph& graph,
	FrameTextureHandle resolved,
	FrameTextureHandle target,
	const wgpu::RenderPipeline& pipeline) {
	graph.addPass("output").read(resolved).write(target).execute([&renderer, target, pipeline](PassContext& context) {
		OutputPass{}.record(renderer, context, target, pipeline);
	});
}

void ShadowPass::record(Renderer& renderer, PassContext& context) {

	for (uint32_t cascade = 0; cascade < kShadowCascadeCount; ++cascade) {
		wgpu::RenderPassDepthStencilAttachment depthAttachment{};
		depthAttachment.view = renderer.shadowCascadeViews_[cascade];
		depthAttachment.depthLoadOp = wgpu::LoadOp::Clear;
		depthAttachment.depthStoreOp = wgpu::StoreOp::Store;
		depthAttachment.depthClearValue = 0.0f;

		wgpu::RenderPassDescriptor descriptor{};
		descriptor.label = "shadow";
		descriptor.colorAttachmentCount = 0;
		descriptor.colorAttachments = nullptr;
		descriptor.depthStencilAttachment = &depthAttachment;

		wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
		pass.SetBindGroup(0, renderer.shadowCastingBindGroup_);
		pass.SetBindGroup(1, renderer.passParamsBindGroup_, 1, &renderer.passParamsOffsets_[4 + cascade]);
		pass.SetBindGroup(3, renderer.objectBindGroup_);
		renderer.drawBatches(pass, renderer.shadowBatches_, eos::material::PassKind::Shadow, renderer.stats_);
		pass.End();
	}
}

void PrepassPass::record(
	Renderer& renderer,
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
	pass.SetBindGroup(0, renderer.viewBindGroup_);
	pass.SetBindGroup(1, renderer.passParamsBindGroup_, 1, &renderer.passParamsOffsets_[0]);
	pass.SetBindGroup(3, renderer.objectBindGroup_);
	++renderer.stats_.passes;
	renderer.drawBatches(pass, renderer.prepassBatches_, eos::material::PassKind::Prepass, renderer.stats_);
	pass.End();
}

void ForwardPass::record(
	Renderer& renderer,
	PassContext& context,
	FrameTextureHandle color,
	FrameTextureHandle resolved,
	FrameTextureHandle depth) {

	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(color);
	colorAttachment.resolveTarget = context.view(resolved);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.01, 0.01, 0.012, 1.0};

	wgpu::RenderPassDepthStencilAttachment depthAttachment{};
	depthAttachment.view = context.view(depth);
	depthAttachment.depthLoadOp = wgpu::LoadOp::Clear;
	depthAttachment.depthStoreOp = wgpu::StoreOp::Store;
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
	pass.SetBindGroup(0, renderer.viewBindGroup_);
	pass.SetBindGroup(1, renderer.passParamsBindGroup_, 1, &renderer.passParamsOffsets_[1]);
	pass.SetBindGroup(3, renderer.objectBindGroup_);
	++renderer.stats_.passes;
	for (const Renderer::ForwardDraw& draw : renderer.forwardDraws_) {
		const std::span<const Renderer::Batch> batch(&draw.batch, 1);
		renderer.drawBatches(pass, batch, draw.kind, renderer.stats_);
	}
	pass.End();
}

void EdgeMaskPass::record(Renderer& renderer, PassContext& context, FrameTextureHandle target) {

	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(target);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.0, 0.0, 0.0, 0.0};

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "edge mask";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	const wgpu::RenderPipeline pipeline = renderer.preparedEdgeMask_
											  ? renderer.pipelines_.get(renderer.preparedEdgeMask_.pipelineId)
											  : wgpu::RenderPipeline{};
	if (!pipeline || !renderer.edgeMaskBindGroup_) {
		++renderer.stats_.passes;
		return;
	}
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(pipeline);
	pass.SetBindGroup(0, renderer.edgeMaskBindGroup_);
	pass.Draw(3);
	pass.End();

	++renderer.stats_.passes;
	++renderer.stats_.draws;
	renderer.stats_.bindGroups += 1;
	++renderer.stats_.pipelineBinds;
}

void EdgePass::record(Renderer& renderer, PassContext& context, FrameTextureHandle target) {

	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(target);
	colorAttachment.loadOp = wgpu::LoadOp::Load;
	colorAttachment.storeOp = wgpu::StoreOp::Store;

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "edges";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	const wgpu::RenderPipeline pipeline =
		renderer.preparedEdge_ ? renderer.pipelines_.get(renderer.preparedEdge_.pipelineId) : wgpu::RenderPipeline{};
	if (!pipeline || !renderer.edgeBindGroup_) {
		++renderer.stats_.passes;
		return;
	}
	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(pipeline);
	pass.SetBindGroup(0, renderer.edgeBindGroup_);
	pass.Draw(3);
	pass.End();

	++renderer.stats_.passes;
	++renderer.stats_.draws;
	renderer.stats_.bindGroups += 1;
	++renderer.stats_.pipelineBinds;
}

void OutputPass::record(
	Renderer& renderer,
	PassContext& context,
	FrameTextureHandle target,
	const wgpu::RenderPipeline& pipeline) {

	wgpu::RenderPassColorAttachment colorAttachment{};
	colorAttachment.view = context.view(target);
	colorAttachment.loadOp = wgpu::LoadOp::Clear;
	colorAttachment.storeOp = wgpu::StoreOp::Store;
	colorAttachment.clearValue = {0.0, 0.0, 0.0, 1.0};

	wgpu::RenderPassDescriptor descriptor{};
	descriptor.label = "output";
	descriptor.colorAttachmentCount = 1;
	descriptor.colorAttachments = &colorAttachment;

	wgpu::RenderPassEncoder pass = context.encoder.BeginRenderPass(&descriptor);
	pass.SetPipeline(pipeline);
	pass.SetBindGroup(0, renderer.hdrBindGroup_);
	pass.SetBindGroup(1, renderer.outputParamsBindGroup_);
	pass.Draw(3);
	pass.End();

	++renderer.stats_.passes;
	++renderer.stats_.draws;
	renderer.stats_.bindGroups += 2;
	++renderer.stats_.pipelineBinds;
}

} // namespace eos::render
