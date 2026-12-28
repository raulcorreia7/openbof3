module shader_noise;

// Pure procedural noise, hash, and 2D SDF primitives (zero uniform dependencies).

// Interleaved Gradient Noise (Jorge Jimenez, 2014).
public float interleavedGradientNoise(float2 p)
{
    return frac(52.9829189 * frac(dot(floor(p), float2(0.06711056, 0.00583715))));
}

// Triangular-PDF Interleaved Gradient Noise dither in [-1, 1].
public float ignDitherTriangular(float2 fragCoord)
{
    float u0 = interleavedGradientNoise(fragCoord);
    float u1 = interleavedGradientNoise(fragCoord + float2(17.0, 59.0));
    return (u0 + u1) - 1.0;
}

public float2 hash22(float2 cell)
{
    float3 p3 = frac(cell.xyx * float3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.xx + p3.yz) * p3.zy);
}

public float hash12(float2 cell)
{
    float3 p3 = frac(cell.xyx * float3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

public float sdSegment(float2 p, float2 a, float2 b)
{
    float2 pa = p - a;
    float2 ba = b - a;
    float h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-5), 0.0, 1.0);
    return length(pa - ba * h);
}
