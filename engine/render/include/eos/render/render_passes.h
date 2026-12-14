#pragma once

#include <webgpu/webgpu_cpp.h>

#include "eos/render/frame_graph.h"

namespace eos::render {

class Renderer;

// One class per frame-graph pass. Each registers its own frame-graph pass and
// records its commands into the shared renderer resources.
class ShadowPass {
public:
	void addToFrameGraph(Renderer& renderer, FrameGraph& graph);

private:
	void record(Renderer& renderer, PassContext& context);
};

class PrepassPass {
public:
	void addToFrameGraph(
		Renderer& renderer,
		FrameGraph& graph,
		FrameTextureHandle depth,
		FrameTextureHandle normal,
		FrameTextureHandle id);

private:
	void record(
		Renderer& renderer,
		PassContext& context,
		FrameTextureHandle depth,
		FrameTextureHandle normal,
		FrameTextureHandle id);
};

class ForwardPass {
public:
	void addToFrameGraph(
		Renderer& renderer,
		FrameGraph& graph,
		FrameTextureHandle color,
		FrameTextureHandle resolved,
		FrameTextureHandle depth);

private:
	void record(
		Renderer& renderer,
		PassContext& context,
		FrameTextureHandle color,
		FrameTextureHandle resolved,
		FrameTextureHandle depth);
};

class EdgeMaskPass {
public:
	void addToFrameGraph(
		Renderer& renderer,
		FrameGraph& graph,
		FrameTextureHandle depth,
		FrameTextureHandle normal,
		FrameTextureHandle id,
		FrameTextureHandle mask);

private:
	void record(Renderer& renderer, PassContext& context, FrameTextureHandle mask);
};

class EdgePass {
public:
	void addToFrameGraph(Renderer& renderer, FrameGraph& graph, FrameTextureHandle target, FrameTextureHandle mask);

private:
	void record(Renderer& renderer, PassContext& context, FrameTextureHandle target);
};

class OutputPass {
public:
	void addToFrameGraph(
		Renderer& renderer,
		FrameGraph& graph,
		FrameTextureHandle resolved,
		FrameTextureHandle target,
		const wgpu::RenderPipeline& pipeline);

private:
	void
	record(Renderer& renderer, PassContext& context, FrameTextureHandle target, const wgpu::RenderPipeline& pipeline);
};

} // namespace eos::render
