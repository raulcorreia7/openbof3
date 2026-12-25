#version 450

// Virtual Shadow Maps (VSM) resolve pass with clipmap page-table lookup and 3x3 PCF.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oShadow;

layout(set = 0, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 0, binding = 1) uniform usampler2DArray uPageTable;
layout(set = 0, binding = 2) uniform sampler2D uPhysicalDepthPool;

layout(std140, set = 0, binding = 3) uniform VsmParams {
    mat4 invViewProj;
    vec4 lightDirAndBias;
    vec4 clipmapParams; // x: baseHalfExtent, y: pagesPerAxis, z: atlasPagesPerAxis, w: clipmapLevels
    vec4 poolParams;    // x: virtualRes, y: pageSizeTexels, z: pcfRadiusTexels, w: shadowStrength
} uVsm;

const uint kResidentBit = 1u << 31u;
const uint kPageMask = 0x0FFFu;
const uint kPageYShift = 12u;

vec3 reconstructWorldPos(vec2 uv, float depth) {
    vec4 clip = vec4(uv * 2.0 - 1.0, depth, 1.0);
    vec4 world = uVsm.invViewProj * clip;
    return world.xyz / max(world.w, 1e-6);
}

int selectClipmapLevel(vec2 worldXz, out vec2 pageUv) {
    int levels = int(uVsm.clipmapParams.w);
    float baseHalf = uVsm.clipmapParams.x;
    for (int lvl = 0; lvl < levels; ++lvl) {
        float halfExtent = baseHalf * float(1 << lvl);
        vec2 uv = (worldXz + vec2(halfExtent)) / (halfExtent * 2.0);
        if (all(greaterThanEqual(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0)))) {
            pageUv = uv;
            return lvl;
        }
    }
    pageUv = vec2(0.0);
    return -1;
}

float sampleVsmPcf(vec2 atlasUv, float receiverDepth, vec2 texelSize) {
    float lit = 0.0;
    float radius = uVsm.poolParams.z;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            vec2 offset = vec2(float(dx), float(dy)) * texelSize * radius;
            float storedDepth = texture(uPhysicalDepthPool, atlasUv + offset).r;
            lit += (receiverDepth <= storedDepth) ? 1.0 : 0.0;
        }
    }
    return lit / 9.0;
}

void main() {
    float sceneDepth = texture(uSceneDepth, vUv).r;
    if (sceneDepth >= 1.0) {
        oShadow = vec4(1.0);
        return;
    }

    vec3 worldPos = reconstructWorldPos(vUv, sceneDepth);
    vec2 levelUv = vec2(0.0);
    int level = selectClipmapLevel(worldPos.xz, levelUv);
    if (level < 0) {
        oShadow = vec4(1.0);
        return;
    }

    ivec2 pageCoord = ivec2(floor(levelUv * uVsm.clipmapParams.y));
    uint packedEntry = texelFetch(uPageTable, ivec3(pageCoord, level), 0).r;
    if ((packedEntry & kResidentBit) == 0u) {
        oShadow = vec4(1.0);
        return;
    }

    uvec2 physPage = uvec2(packedEntry & kPageMask, (packedEntry >> kPageYShift) & kPageMask);
    vec2 inPageUv = fract(levelUv * uVsm.clipmapParams.y);
    float invAtlas = 1.0 / max(uVsm.clipmapParams.z, 1.0);
    vec2 atlasUv = (vec2(physPage) + inPageUv) * invAtlas;

    float bias = uVsm.lightDirAndBias.w;
    float receiverDepth = clamp(sceneDepth - bias, 0.0, 1.0);
    vec2 poolTexel = vec2(1.0) / max(vec2(textureSize(uPhysicalDepthPool, 0)), vec2(1.0));
    float visibility = sampleVsmPcf(atlasUv, receiverDepth, poolTexel);
    float finalVis = mix(1.0, visibility, clamp(uVsm.poolParams.w, 0.0, 1.0));
    oShadow = vec4(vec3(finalVis), 1.0);
}
