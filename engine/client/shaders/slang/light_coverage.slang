module light_coverage;

import scene_surface;

// Reserved light-mask coverage codes separating actors, ground, authored emission, and effects.
// Delegates signed height encoding/decoding to scene_surface so tall and wide poses preserve
// below-anchor stance rows without clamping to [0, 60] or [0, 256].

public static const int kFootCode = kLegacyFootCode;
public static const float kMaxActorHeight = kLegacyMaxActorHeight;
public static const float kStanceRows = kLegacyStanceRows;
public static const int kSpellCoverage = kLegacySpellCoverage;

public bool weightedEmission(float coverage)
{
    int code = int(coverage * 255.0 + 0.5);
    return (code >= 26 && code < 64) ||
           (code >= kFootCode + 38 && code <= 229) ||
           code == 241 || code == kSpellCoverage || code == 254;
}

public float actorTag(float height)
{
    return encodeLegacyActorTag(height);
}

public float actorHeight(float tag)
{
    return decodeLegacyActorHeight(tag);
}

public float stanceOffset(float tag)
{
    return decodeLegacyStanceOffset(tag);
}

public float actorCoverage(float tag)
{
    return (tag >= 0.1 && tag < 0.9) ? 1.0 : 0.0;
}
