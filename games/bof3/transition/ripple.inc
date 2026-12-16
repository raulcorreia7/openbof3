// The original shift writes the oldest sample over the following camera slot
// and its padding. Native overlay objects need not be adjacent.
MATCH static void Scene_PushRippleWave(u16 value) {
    extern u8 scena08_00_data[SCENE_RODATA_FILL_BYTES];
    unsigned index = SCENA08_RIPPLE_WAVES_COUNT - 1;
    const u16 oldest = g_SceneRippleWaves[index];
    scena08_00_data[0] = (u8)oldest;
    scena08_00_data[1] = (u8)(oldest >> 8);
    for (; index; --index) g_SceneRippleWaves[index] = g_SceneRippleWaves[index - 1];
    g_SceneRippleWaves[0] = value;
}
