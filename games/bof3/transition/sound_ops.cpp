#include <bof3/sound_ops.hpp>

extern "C" {

void SpuQuit();

void SND_QuitSPU() {
    bof3::sound_ops::quit_spu(&SpuQuit);
}

} // extern "C"
