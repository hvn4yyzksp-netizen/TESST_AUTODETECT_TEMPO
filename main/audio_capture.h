#pragma once

#include <stdint.h>
#include <stddef.h>

typedef void (*audio_frame_consumer_t)(const int16_t *frame, size_t samples);

void audio_capture_init(void);
void audio_capture_start(void);
void audio_capture_register_consumer(audio_frame_consumer_t consumer);
