module color_space;

public static const float kPi = 3.14159265358979323846;
public static const float kTwoPi = 6.28318530717958647692;
public static const float kLog2E = 1.4426950408889634;

// GLSL-compatible modulo (always matches the sign of y, unlike HLSL/Slang fmod).
public float glslMod(float x, float y)
{
    return x - y * floor(x / y);
}

public float2 glslMod(float2 x, float y)
{
    return x - y * floor(x / y);
}

public float2 glslMod(float2 x, float2 y)
{
    return x - y * floor(x / y);
}

public float3 glslMod(float3 x, float y)
{
    return x - y * floor(x / y);
}

public int2 texSize2D(Sampler2D tex)
{
    uint w, h;
    tex.GetDimensions(w, h);
    return int2(int(w), int(h));
}

public uint packUnorm4x8Bits(float4 c)
{
    uint4 q = uint4(clamp(c, 0.0, 1.0) * 255.0 + 0.5);
    return q.r | (q.g << 8u) | (q.b << 16u) | (q.a << 24u);
}

public float4 unpackUnorm4x8Bits(uint p)
{
    return float4(
        float(p & 255u),
        float((p >> 8u) & 255u),
        float((p >> 16u) & 255u),
        float((p >> 24u) & 255u)) / 255.0;
}

public struct FragmentInput
{
    [[vk::location(0)]] public float2 vUv : LOCATION0;
    public float4 fragCoord : SV_Position;
};

public float luma709(float3 c)
{
    return dot(c, float3(0.2126, 0.7152, 0.0722));
}

public float luma601(float3 c)
{
    return dot(c, float3(0.299, 0.587, 0.114));
}

// Fast 1:2:1 luminance approximation used by edge-adaptive upscalers (FSR EASU/RCAS).
public float lumaFast(float3 c)
{
    return 0.5 * c.g + 0.25 * (c.r + c.b);
}

public float max3(float3 c)
{
    return max(c.r, max(c.g, c.b));
}

public float3 saturate3(float3 v)
{
    return clamp(v, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0));
}

// Quadratic soft-knee highlight extraction gain in [0, 1].
public float softKneeFactor(float value, float threshold, float knee)
{
    float soft = clamp(value - threshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / (4.0 * knee + 1e-5);
    float contrib = max(value - threshold, soft) / max(value, 1e-5);
    return saturate(contrib);
}

// Ignore empty depth and reject a single foreground post crossing a ground anchor.
public float groundDepth(float left, float center, float right)
{
    if (center <= 0.0)
        return max(left, right);
    if (left <= 0.0 || right <= 0.0)
        return center;
    return clamp(center, min(left, right), max(left, right));
}

// Exact IEC 61966-2-1 piecewise sRGB EOTF/OETF. Floating scene values can exceed paper white.
public float3 sceneLinear(float3 rgb)
{
    float3 s = max(rgb, float3(0.0, 0.0, 0.0));
    return lerp(s / 12.92, pow((s + 0.055) / 1.055, float3(2.4, 2.4, 2.4)),
                step(float3(0.04045, 0.04045, 0.04045), s));
}

public float3 sceneRgb(float3 linear)
{
    float3 l = max(linear, float3(0.0, 0.0, 0.0));
    return lerp(12.92 * l, 1.055 * pow(l, float3(1.0 / 2.4, 1.0 / 2.4, 1.0 / 2.4)) - 0.055,
                step(float3(0.0031308, 0.0031308, 0.0031308), l));
}

public float3 srgbToLinear(float3 c)
{
    return sceneLinear(clamp(c, 0.0, 1.0));
}

public float3 linearToSrgb(float3 c)
{
    return sceneRgb(clamp(c, 0.0, 1.0));
}

// Brian Karis firefly suppression weight (SIGGRAPH 2014).
public float karisWeight(float3 c)
{
    return 1.0 / (1.0 + luma709(max(c, float3(0.0, 0.0, 0.0))));
}

public float fresnelSchlick(float cosTheta, float f0)
{
    float m = 1.0 - saturate(cosTheta);
    float m2 = m * m;
    return f0 + (1.0 - f0) * (m2 * m2 * m);
}

public float3 safeNormalize(float3 v, float3 fallback)
{
    float len2 = dot(v, v);
    return len2 > 1e-8 ? (v * rsqrt(len2)) : fallback;
}

public float3 linearToOklab(float3 c)
{
    // Row-major Oklab matrices (Bjorn Ottosson).
    float l = 0.4122214708 * c.r + 0.5363325363 * c.g + 0.0514459929 * c.b;
    float m = 0.2119034982 * c.r + 0.6806995451 * c.g + 0.1073969566 * c.b;
    float s = 0.0883024619 * c.r + 0.2817188376 * c.g + 0.6299787005 * c.b;
    float3 lms_ = pow(max(float3(l, m, s), float3(0.0, 0.0, 0.0)),
                      float3(1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0));
    return float3(
        0.2104542553 * lms_.x + 0.7936177850 * lms_.y - 0.0040720468 * lms_.z,
        1.9779984951 * lms_.x - 2.4285922050 * lms_.y + 0.4505937099 * lms_.z,
        0.0259040371 * lms_.x + 0.7827717662 * lms_.y - 0.8086757660 * lms_.z);
}

public float3 oklabToLinear(float3 lab)
{
    float l_ = lab.x + 0.3963377774 * lab.y + 0.2158037573 * lab.z;
    float m_ = lab.x - 0.1055613458 * lab.y - 0.0638541728 * lab.z;
    float s_ = lab.x - 0.0894841775 * lab.y - 1.2914855480 * lab.z;
    float l = l_ * l_ * l_;
    float m = m_ * m_ * m_;
    float s = s_ * s_ * s_;
    return float3(
        +4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s,
        -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s,
        -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s);
}

// Smooth Kelvin blackbody approximation (Tanner Helland curve normalized at 6500K).
public float3 kelvinBalance(float kelvin)
{
    float t = clamp(kelvin, 2200.0, 12000.0) * 0.01;
    float3 rgb;
    if (t <= 66.0)
    {
        rgb.r = 1.0;
        rgb.g = clamp(0.3900815787 * log(max(t, 1.0)) - 0.6318414437, 0.0, 1.0);
        rgb.b = t <= 19.0 ? 0.0 : clamp(0.5432067891 * log(t - 10.0) - 1.1962540891, 0.0, 1.0);
    }
    else
    {
        float x = t - 60.0;
        rgb.r = clamp(1.2929361861 * pow(x, -0.1332047592), 0.0, 1.0);
        rgb.g = clamp(1.1298908609 * pow(x, -0.0755148492), 0.0, 1.0);
        rgb.b = 1.0;
    }
    float3 lin = srgbToLinear(rgb);
    float norm = max(luma709(lin), 1e-4);
    return lin / norm;
}

// Unified energy-conserving soft-knee additive ceiling preserving darkened shading (litLin < baseLin).
public float3 applySoftKneeAdditiveLimit(float3 baseLin, float3 litLin, float baseCap,
                                         float hdrHeadroom, bool hdrActive)
{
    float3 shadedBase = min(litLin, baseLin);
    float3 added = max(litLin - baseLin, float3(0.0, 0.0, 0.0));
    float peak = max3(added);
    if (peak <= 1e-5)
        return shadedBase;
    float highlight = max3(baseLin) / hdrHeadroom;
    float gain = 1.0 - smoothstep(0.45, 0.95, highlight);
    float cap = max((baseCap * (hdrActive ? hdrHeadroom : 1.0)) * gain, 0.0);
    float limited = (peak * cap) / max(peak + cap, 1e-5);
    return shadedBase + added * (limited / peak);
}

// Palette-preserving Khronos-shoulder derivative: omits the 0.04 glTF dielectric dark-toe subtraction
// so darks and midtones below 0.80 linear remain strictly 1:1 (CIEDE2000 = 0.000) with smooth HDR roll-off.
public float3 tonemapKhronosPbrNeutral(float3 rgb, float headroom)
{
    float h = max(headroom, 1.0);
    float3 color = max(rgb, float3(0.0, 0.0, 0.0)) / h;
    static const float startCompression = 0.80;
    float peak = max3(color);
    if (peak < startCompression)
        return clamp(color, 0.0, 1.0) * h;
    static const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    // OKLab(k * RGB) = cbrt(k) * OKLab(RGB). Restoring the original
    // linear chromaticity at the mapped peak preserves OKLCH hue exactly.
    return color * (newPeak / peak) * h;
}

float3 TonemapReinhard(float3 rgb, float headroom)
{
    float h = max(headroom, 1.0);
    float wp = h * 2.0;
    float wp2 = wp * wp;
    float3 v = max(rgb, float3(0.0, 0.0, 0.0));
    return min((v * (1.0 + v / wp2)) / (1.0 + v), float3(h, h, h));
}

float3 TonemapAces(float3 rgb, float headroom)
{
    float h = max(headroom, 1.0);
    float3 v = max(rgb, float3(0.0, 0.0, 0.0)) / h;
    float3 num = v * (2.51 * v + 0.03);
    float3 den = v * (2.43 * v + 0.59) + 0.14;
    return clamp(num / max(den, float3(1e-6, 1e-6, 1e-6)), 0.0, 1.0) * h;
}

float3 AgxContrastApprox(float3 x)
{
    float3 v = clamp(x, 0.0, 1.0);
    float3 x2 = v * v;
    float3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * v + 31.96 * x4 - 6.868 * x2 * v + 0.4298 * x2 +
           0.1191 * v - 0.00232;
}

float3 TonemapAgx(float3 rgb, float headroom)
{
    float h = max(headroom, 1.0);
    float3 scaled = max(rgb, float3(0.0, 0.0, 0.0)) / h;
    float3 inset = float3(
        dot(scaled, float3(0.842479, 0.0784336, 0.0792237)),
        dot(scaled, float3(0.0423282, 0.8784686, 0.0791661)),
        dot(scaled, float3(0.0423756, 0.0784336, 0.8791430)));
    float3 ev = clamp(log2(max(inset, float3(1e-6, 1e-6, 1e-6))), -12.47393, 4.026069);
    float3 curved = max(AgxContrastApprox((ev - (-12.47393)) / (4.026069 - (-12.47393))),
                        float3(0.0, 0.0, 0.0));
    float3 outset = float3(
        dot(curved, float3(1.1968790, -0.0980208, -0.0990297)),
        dot(curved, float3(-0.0528968, 1.1519031, -0.0989611)),
        dot(curved, float3(-0.0529716, -0.0980434, 1.1510736)));
    return clamp(pow(max(outset, float3(0.0, 0.0, 0.0)), float3(2.2, 2.2, 2.2)), 0.0, 1.0) * h;
}

// Neutral 18%-grey midtone pre-exposure anchors for alternate tonemappers (zero SDR white-point inflation).
static const float kReinhardMidtoneAnchor = 1.14728;
static const float kAcesMidtoneAnchor = 0.723;
static const float kAgxMidtoneAnchor = 0.84;

// Scene curves operate on linear light. UI is composed at paper white after this transform.
public float3 sceneTone(float3 lin, int toneMode, float headroom, bool sdr)
{
    float3 pigment = max(lin, 0.0);
    if (toneMode == 1)
    {
        lin = TonemapReinhard(lin * (sdr ? kReinhardMidtoneAnchor : 1.0), headroom);
    }
    else if (toneMode == 2)
    {
        lin = TonemapAces(lin * (sdr ? kAcesMidtoneAnchor : 1.0), headroom);
    }
    else if (toneMode == 3)
    {
        lin = TonemapAgx(lin * (sdr ? kAgxMidtoneAnchor : 1.0), headroom);
    }
    else if (toneMode == 4)
    {
        return tonemapKhronosPbrNeutral(lin, headroom);
    }
    else
    {
        return clamp(lin, 0.0, headroom);
    }
    float3 mapped = clamp(lin, 0.0, headroom);
    // Keep the alternate curve's peak but restore the OKLCH hue above the HDR shoulder.
    float peak = max3(pigment);
    if (peak > headroom)
        return pigment * (max3(mapped) / peak);
    return mapped;
}
