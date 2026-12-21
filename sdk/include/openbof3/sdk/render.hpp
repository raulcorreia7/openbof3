#pragma once

// Public OpenBOF3 SDK rendering, FrameGraph, shader, HD-2D submission, and interpolation surface.

#include <engine/client/frame_graph.hpp>
#include <engine/client/interpolation.hpp>
#include <engine/rhi/rhi.hpp>
#if defined(ENGINE_HAS_SLANG)
  #include <engine/slang/shader_compiler.hpp>
#endif
#include <openbof3/sdk/ecs.hpp>

namespace openbof3::sdk {

using engine::client::agx_tonemap;
using engine::client::build_hd2d_pipeline;
using engine::client::capture_prev_transforms;
using engine::client::FGAccess;
using engine::client::FGCompileResult;
using engine::client::FGPassDesc;
using engine::client::FGResourceHandle;
using engine::client::FrameGraph;
using engine::client::Hd2dSceneSubmission;
using engine::client::interpolate_transform;
using engine::client::InterpolatedTransform;
using engine::client::MeshInstance;
using engine::client::present_interpolated;
using engine::client::SpriteInstance;

using engine::rhi::Barrier;
using engine::rhi::BufferDesc;
using engine::rhi::BufferHandle;
using engine::rhi::CommandListHandle;
using engine::rhi::Device;
using engine::rhi::FrameStats;
using engine::rhi::PipelineDesc;
using engine::rhi::PipelineHandle;
using engine::rhi::PsoCacheEntry;
using engine::rhi::RenderPassDesc;
using engine::rhi::ResourceState;
using engine::rhi::RhiBackendKind;
using engine::rhi::SamplerDesc;
using engine::rhi::SamplerHandle;
using engine::rhi::TextureDesc;
using engine::rhi::TextureFormat;
using engine::rhi::TextureHandle;

#if defined(ENGINE_HAS_SLANG)
using engine::slang::CompiledShader;
using engine::slang::ShaderCache;
using engine::slang::ShaderCompileRequest;
using engine::slang::ShaderTarget;
#endif

} // namespace openbof3::sdk
