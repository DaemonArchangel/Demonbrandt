#pragma once
#include <stdint.h>
int nx_audio_init(void);
void nx_audio_shutdown(void);
int nx_audio_submit(const float* stereo,uint32_t frames,int mute);
int nx_audio_queued(void);
