#pragma once

// Core engine shorthand types: re-exports foundation::types and GLM math aliases.
// Headers never pollute the global namespace; .cpp files may opt in with `using namespace engine::types;`.

#include <foundation/base/types.hpp>

#include <concepts>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace engine {
namespace types {

using namespace foundation::types;

using Vec2 = glm::vec2;
using Vec3 = glm::vec3;
using Vec4 = glm::vec4;

using IVec2 = glm::ivec2;
using IVec3 = glm::ivec3;
using IVec4 = glm::ivec4;

using UVec2 = glm::uvec2;
using UVec3 = glm::uvec3;
using UVec4 = glm::uvec4;

using Mat3 = glm::mat3;
using Mat4 = glm::mat4;
using Quat = glm::quat;

static_assert(sizeof(Vec2) == 8 && sizeof(Vec3) == 12 && sizeof(Vec4) == 16);
static_assert(sizeof(IVec2) == 8 && sizeof(IVec3) == 12 && sizeof(IVec4) == 16);
static_assert(sizeof(UVec2) == 8 && sizeof(UVec3) == 12 && sizeof(UVec4) == 16);
static_assert(sizeof(Mat3) == 36 && sizeof(Mat4) == 64 && sizeof(Quat) == 16);

template <std::floating_point T> inline constexpr T kEpsilon = T(1e-9);
template <> inline constexpr f32 kEpsilon<f32> = 1e-5f;
template <> inline constexpr f64 kEpsilon<f64> = 1e-9;

// Pure constexpr comparison; returns false for NaN without depending on <cmath>.
template <std::floating_point T> [[nodiscard]] constexpr bool near_zero(T value, T eps = kEpsilon<T>) noexcept {
    return value >= -eps && value <= eps;
}

template <std::floating_point T> [[nodiscard]] constexpr bool nearly_equal(T a, T b, T eps = kEpsilon<T>) noexcept {
    return near_zero(a - b, eps);
}

} // namespace types

using namespace types;

} // namespace engine
