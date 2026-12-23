#version 450

// Sky Light IBL & Skylight Occlusion pass: 3-band L2 Spherical Harmonics diffuse irradiance,
// roughness-aware procedural sky specular IBL, bent-normal cone aperture, and multi-bounce AO.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oSkyLighting;

layout(set = 0, binding = 0) uniform sampler2D uNormalRoughness;
layout(set = 0, binding = 1) uniform sampler2D uAlbedoAo;
layout(set = 0, binding = 2) uniform sampler2D uBentNormalCone;
layout(set = 0, binding = 3) uniform sampler2D uSceneDepth;

layout(std140, set = 0, binding = 4) uniform SkyLightParams {
    vec4 sh[9];
    vec4 sunDirIntensity;
    vec4 zenithColor;
    vec4 horizonColor;
    vec4 groundColor;
    vec4 sunColorOvercast;
    vec4 viewOriginSkyScale;
} uSky;

const float kHalfPi = 1.5707963;
const float kShC0 = 0.28209479;
const float kShC1 = 0.48860251;
const float kShC2 = 1.09254843;
const float kShC3 = 0.31539157;
const float kShC4 = 0.54627421;

vec3 evaluateShIrradiance(vec3 n) {
    vec3 irr = uSky.sh[0].rgb * kShC0;
    irr += uSky.sh[1].rgb * (kShC1 * n.y * (2.0 / 3.0));
    irr += uSky.sh[2].rgb * (kShC1 * n.z * (2.0 / 3.0));
    irr += uSky.sh[3].rgb * (kShC1 * n.x * (2.0 / 3.0));
    irr += uSky.sh[4].rgb * (kShC2 * n.x * n.y * 0.25);
    irr += uSky.sh[5].rgb * (kShC2 * n.y * n.z * 0.25);
    irr += uSky.sh[6].rgb * (kShC3 * (3.0 * n.z * n.z - 1.0) * 0.25);
    irr += uSky.sh[7].rgb * (kShC2 * n.x * n.z * 0.25);
    irr += uSky.sh[8].rgb * (kShC4 * (n.x * n.x - n.y * n.y) * 0.25);
    return max(irr, vec3(0.0));
}

vec3 evaluateProceduralSky(vec3 d) {
    vec3 col = (d.y >= 0.0)
        ? mix(uSky.horizonColor.rgb, uSky.zenithColor.rgb, pow(d.y, 0.45))
        : mix(uSky.horizonColor.rgb * 0.55, uSky.groundColor.rgb, pow(-d.y, 0.45));
    float sunDot = max(dot(d, normalize(uSky.sunDirIntensity.xyz)), 0.0);
    float glow = pow(sunDot, 8.0) * 0.18;
    float disk = (sunDot > 0.996) ? pow(sunDot, 256.0) : 0.0;
    float overcast = clamp(uSky.sunColorOvercast.w, 0.0, 1.0);
    col += uSky.sunColorOvercast.rgb * uSky.sunDirIntensity.w * (glow + disk * (1.0 - overcast));
    return max(col * uSky.viewOriginSkyScale.w, vec3(0.0));
}

float multiBounceAo(float ao, float albedo) {
    float a = 2.0404 * albedo - 0.3324;
    float b = -4.7951 * albedo + 0.6417;
    float c = 2.7552 * albedo + 0.6903;
    float bounced = ((ao * a + b) * ao + c) * ao;
    return clamp(max(ao, bounced), 0.0, 1.0);
}

float bentNormalVisibility(vec3 queryDir, vec3 bentNormal, float ao, float coneAperture) {
    float ratio = clamp(coneAperture / kHalfPi, 0.01, 1.0);
    float alignment = max(dot(queryDir, bentNormal), 0.0);
    float directional = mix(alignment, 1.0, ratio * 0.35);
    return clamp(ao * (ratio * directional + (1.0 - ratio) * alignment), 0.0, 1.0);
}

void main() {
    float depth = texture(uSceneDepth, vUv).r;
    if (depth >= 1.0) {
        oSkyLighting = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    vec4 normRough = texture(uNormalRoughness, vUv);
    vec4 albedoAo = texture(uAlbedoAo, vUv);
    vec4 bentCone = texture(uBentNormalCone, vUv);

    vec3 normal = normalize(normRough.xyz * 2.0 - 1.0);
    float roughness = clamp(normRough.w, 0.0, 1.0);
    vec3 albedo = max(albedoAo.rgb, vec3(0.0));
    float singleAo = clamp(albedoAo.w, 0.0, 1.0);
    vec3 bentNormal = normalize(bentCone.xyz * 2.0 - 1.0);
    float coneAperture = clamp(bentCone.w * kHalfPi, 0.01, kHalfPi);

    float avgAlbedo = dot(albedo, vec3(0.2126, 0.7152, 0.0722));
    float mbAo = multiBounceAo(singleAo, avgAlbedo);
    float skyVis = bentNormalVisibility(normal, bentNormal, singleAo, coneAperture);
    float combinedOcc = clamp(mbAo * mix(skyVis, 1.0, 0.5), 0.0, 1.0);

    vec3 irrDir = normalize(mix(normal, bentNormal, 1.0 - singleAo));
    vec3 diffuse = evaluateShIrradiance(irrDir) * albedo * combinedOcc;

    vec3 viewDir = normalize(vec3(0.0, 0.0, 1.0));
    vec3 reflDir = reflect(-viewDir, normal);
    vec3 sharpSpec = evaluateProceduralSky(reflDir);
    vec3 blurrySpec = evaluateShIrradiance(reflDir);
    float gloss = 1.0 - roughness;
    float specFade = mix(0.04, 1.0, gloss * gloss);
    float specOcc = bentNormalVisibility(reflDir, bentNormal, singleAo, coneAperture);
    vec3 specular = mix(sharpSpec, blurrySpec, roughness * roughness) * specFade * specOcc;

    oSkyLighting = vec4(diffuse + specular, combinedOcc);
}
