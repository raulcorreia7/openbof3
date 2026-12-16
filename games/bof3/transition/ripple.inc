// The bounded native shift omits the oldest sample. The original stored it
// over the adjacent camera slot and padding, low byte first.
{
    extern u8 scena08_00_data[SCENE_RODATA_FILL_BYTES];
    const u16 oldest = g_SceneRippleWaves[SCENA08_RIPPLE_WAVES_COUNT - 1];
    scena08_00_data[0] = (u8)oldest;
    scena08_00_data[1] = (u8)(oldest >> 8);
}
