#pragma once

// Runtime-dispatched SIMD batch math micro-kernels (Scalar/SSE2/AVX2/AVX2+FMA/NEON/WasmSimd128).

#include <engine/core/math/matrix.hpp>
#include <engine/core/math/primitives_3d.hpp>
#include <engine/core/scalars.hpp>

namespace core::math {

// Batch float32 linear interpolation: out[i] = a[i] + (b[i] - a[i]) * t.
void LerpF32Batch(const f32* a, const f32* b, f32* out, usize count, f32 t) noexcept;

// Batch affine/projective 3D point transform: out_pts[i] = (m * Vec4(in_pts[i], 1.0f)).xyz.
void TransformPointsMat4Batch(const Mat4& m, const Vec3* in_pts, Vec3* out_pts, usize count) noexcept;

// Batch SoA frustum-sphere visibility test: out_visible[i] = 1 if sphere intersects frustum, else 0.
void CullSpheresFrustumBatch(const Frustum& frustum, const f32* cx, const f32* cy, const f32* cz, const f32* radius,
                             u8* out_visible, usize count) noexcept;

// Name of the active runtime-selected SIMD implementation.
[[nodiscard]] cstr MathSimdTargetName() noexcept;

} // namespace core::math
