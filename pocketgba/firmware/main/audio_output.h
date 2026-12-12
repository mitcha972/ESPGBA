#pragma once

#include <stddef.h>
#include <stdint.h>

void audio_output_init(void);
void audio_output_submit(const int16_t *stereo_samples, size_t frames);
void audio_output_get_stats(uint64_t *played_frames, uint64_t *dropped_frames);
