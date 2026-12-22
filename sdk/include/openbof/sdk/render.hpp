#pragma once

// Public OpenBOF3 SDK rendering, FrameGraph, shader, HD-2D submission, and interpolation surface.

#include <engine/client/frame_graph.hpp>
#include <engine/client/interpolation.hpp>
#include <engine/rhi/rhi.hpp>
#if defined(ENGINE_HAS_SLANG)
  #include <engine/slang/shader_compiler.hpp>
#endif
#include <openbof/sdk/ecs.hpp>

namespace openbof {

using client::agx_tonemap;
using client::build_hd2d_pipeline;
using client::capture_prev_transforms;
using client::FGAccess;
using client::FGCompileResult;
using client::FGPassDesc;
using client::FGResourceHandle;
using client::FrameGraph;
using client::Hd2dSceneSubmission;
using client::interpolate_transform;
using client::InterpolatedTransform;
using client::MeshInstance;
using client::present_interpolated;
using client::SpriteInstance;

using rhi::Barrier;
using rhi::BufferDesc;
using rhi::BufferHandle;
using rhi::CommandListHandle;
using rhi::Device;
using rhi::FrameStats;
using rhi::PipelineDesc;
using rhi::PipelineHandle;
using rhi::PsoCacheEntry;
using rhi::RenderPassDesc;
using rhi::ResourceState;
using rhi::RHIBackendKind;
using rhi::SamplerDesc;
using rhi::SamplerHandle;
using rhi::TextureDesc;
using rhi::TextureFormat;
using rhi::TextureHandle;

#if defined(ENGINE_HAS_SLANG)
using slang::CompiledShader;
using slang::ShaderCache;
using slang::ShaderCompileRequest;
using slang::ShaderTarget;
#endif

} // namespace openbof
