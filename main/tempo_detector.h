#pragma once

#include "config.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef enum {
    TEMPO_STATE_SEARCHING,
    TEMPO_STATE_CANDIDATE,
    TEMPO_STATE_LOCKED,
    TEMPO_STATE_NO_TEMPO
} tempo_state_t;

typedef struct {
    int bpm;
    int confidence;
    tempo_state_t state;
    int input_level;
    int noise_level;
} tempo_output_t;

typedef struct {
    uint32_t sample_position;
    int32_t prev_energy;
    int32_t energy_history[32];
    size_t energy_index;
    int32_t novelty_history[16];
    size_t novelty_index;
    uint32_t onset_times[80];
    size_t onset_count;
    uint8_t bpm_histogram[TEMPO_BPM_MAX + 1];
    int reported_bpm;
    int reported_confidence;
    int current_input_level;
    int current_noise_level;
    tempo_state_t state;
    tempo_state_t pending_state;
    uint32_t last_onset_sample;
    uint32_t last_report_sample;
    uint32_t lock_consistency_frames;
    uint32_t no_tempo_frame_count;
    tempo_output_t latest_output;
    bool output_ready;
} tempo_detector_t;

void tempo_detector_init(tempo_detector_t *detector);
void tempo_detector_process(tempo_detector_t *detector, const int16_t *samples, size_t count);
bool tempo_detector_get_output(const tempo_detector_t *detector, tempo_output_t *output);
void tempo_detector_get_status(const tempo_detector_t *detector, tempo_output_t *output);
void tempo_detector_clear_output(tempo_detector_t *detector);
const char *tempo_state_to_string(tempo_state_t state);
