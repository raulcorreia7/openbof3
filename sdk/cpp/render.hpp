#pragma once

// Public Engine SDK rendering, FrameGraph, shader, HD-2D submission, and interpolation surface.

#include <engine/client/render/frame_graph.hpp>
#include <engine/client/render/interpolation.hpp>
#include <engine/rhi/rhi.hpp>
#if defined(ENGINE_HAS_SLANG)
  #include <engine/rhi/shader_compiler.hpp>
#endif
#include <sdk/runtime.hpp>

namespace sdk {

using client::AgxTonemap;
using client::BuildHd2dPipeline;
using client::CapturePrevPoses;
using client::FGAccess;
using client::FGCompileResult;
using client::FGPassDesc;
using client::FGResourceHandle;
using client::FrameGraph;
using client::Hd2dSceneSubmission;
using client::InterpolateTransform;
using client::MeshInstance;
using client::PoseTrack;
using client::PresentedPose;
using client::PresentInterpolated;
using client::SpriteInstance;
using client::TransformPose;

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
using rhi::CompiledShader;
using rhi::ShaderCache;
using rhi::ShaderCompileRequest;
using rhi::ShaderTarget;
#endif

} // namespace sdk
