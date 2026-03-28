#include "tempo_detector.h"
#include <string.h>

// All detection configuration is centralized in config.h

static void reset_bpm_histogram(tempo_detector_t *detector)
{
    memset(detector->bpm_histogram, 0, sizeof(detector->bpm_histogram));
}

static void push_onset(tempo_detector_t *detector, uint32_t sample_position)
{
    if (detector->onset_count < sizeof(detector->onset_times) / sizeof(detector->onset_times[0])) {
        detector->onset_times[detector->onset_count++] = sample_position;
    } else {
        memmove(detector->onset_times,
                detector->onset_times + 1,
                (sizeof(detector->onset_times) - sizeof(detector->onset_times[0])));
        detector->onset_times[detector->onset_count - 1] = sample_position;
    }
}

static int32_t average_energy(const tempo_detector_t *detector)
{
    if (ENERGY_HISTORY_SIZE == 0) return 0;
    return (int32_t)(detector->energy_sum / ENERGY_HISTORY_SIZE);
}

static void push_energy(tempo_detector_t *detector, int32_t current_energy)
{
    detector->energy_sum -= detector->energy_history[detector->energy_index];
    detector->energy_history[detector->energy_index] = current_energy;
    detector->energy_sum += current_energy;
    detector->energy_index = (detector->energy_index + 1) % ENERGY_HISTORY_SIZE;
}

static void push_novelty(tempo_detector_t *detector, int32_t novelty)
{
    detector->novelty_sum -= detector->novelty_history[detector->novelty_index];
    detector->novelty_history[detector->novelty_index] = novelty;
    detector->novelty_sum += novelty;
    detector->novelty_index = (detector->novelty_index + 1) % NOVELTY_HISTORY_SIZE;
}

static int32_t average_novelty(const tempo_detector_t *detector)
{
    if (NOVELTY_HISTORY_SIZE == 0) return 0;
    return (int32_t)(detector->novelty_sum / NOVELTY_HISTORY_SIZE);
}

static void update_bpm_candidates(tempo_detector_t *detector)
{
    reset_bpm_histogram(detector);

    for (size_t i = 1; i < detector->onset_count; ++i) {
        size_t lookback_start = (i > 8) ? (i - 8) : 0;
        for (size_t j = i; j-- > lookback_start;) {
            uint32_t interval = detector->onset_times[i] - detector->onset_times[j];
            if (interval < MIN_ONSET_INTERVAL_SAMPLES || interval > MAX_IOI_SAMPLES) {
                continue;
            }

            uint32_t bpm = (TEMPO_SAMPLE_RATE * 60 + interval / 2) / interval;
            while (bpm < TEMPO_BPM_MIN) {
                bpm *= 2;
            }
            while (bpm > TEMPO_BPM_MAX) {
                bpm /= 2;
            }

            if (bpm >= TEMPO_BPM_MIN && bpm <= TEMPO_BPM_MAX) {
                uint8_t score = detector->bpm_histogram[bpm];
                uint8_t increment = (j + 1 == i) ? 3 : 1;
                detector->bpm_histogram[bpm] = score + increment;
            }
        }
    }
}

static int select_best_bpm(const tempo_detector_t *detector)
{
    int best_bpm = 0;
    uint8_t best_score = 0;
    int second_score = 0;

    for (int bpm = TEMPO_BPM_MIN; bpm <= TEMPO_BPM_MAX; ++bpm) {
        uint16_t score = detector->bpm_histogram[bpm];
        if (bpm > TEMPO_BPM_MIN) {
            score += detector->bpm_histogram[bpm - 1] / 2;
        }
        if (bpm < TEMPO_BPM_MAX) {
            score += detector->bpm_histogram[bpm + 1] / 2;
        }
        if (score > best_score) {
            second_score = best_score;
            best_score = (uint8_t)score;
            best_bpm = bpm;
        } else if (score > second_score) {
            second_score = score;
        }
    }

    if (best_score < BPM_CANDIDATE_MIN_SCORE || best_score < second_score + 2) {
        return 0;
    }
    return best_bpm;
}

static int compute_confidence(const tempo_detector_t *detector, int candidate_bpm)
{
    if (candidate_bpm == 0) {
        return 0;
    }

    int score = detector->bpm_histogram[candidate_bpm];
    if (candidate_bpm > TEMPO_BPM_MIN) {
        score += detector->bpm_histogram[candidate_bpm - 1] / 2;
    }
    if (candidate_bpm < TEMPO_BPM_MAX) {
        score += detector->bpm_histogram[candidate_bpm + 1] / 2;
    }
    int confidence = score * BPM_CONFIDENCE_SCALE;
    if (confidence > 100) {
        confidence = 100;
    }
    return confidence;
}

static int limit_bpm_change(int current_bpm, int target_bpm)
{
    if (current_bpm == 0) {
        return target_bpm;
    }
    int max_step = MAX_BPM_STEP_PER_SECOND * OUTPUT_RATE_HZ;
    int diff = target_bpm - current_bpm;
    if (diff > max_step) {
        return current_bpm + max_step;
    }
    if (diff < -max_step) {
        return current_bpm - max_step;
    }
    return target_bpm;
}

static int resolve_tempo_ambiguity(const tempo_detector_t *detector, int candidate_bpm)
{
    int best_bpm = candidate_bpm;
    int half = candidate_bpm / 2;
    int twice = candidate_bpm * 2;

    if (half >= TEMPO_BPM_MIN && half <= TEMPO_BPM_MAX) {
        if (detector->bpm_histogram[half] > detector->bpm_histogram[best_bpm]) {
            best_bpm = half;
        }
    }

    if (twice >= TEMPO_BPM_MIN && twice <= TEMPO_BPM_MAX) {
        if (detector->bpm_histogram[twice] > detector->bpm_histogram[best_bpm]) {
            best_bpm = twice;
        }
    }

    return best_bpm;
}

static void update_state(tempo_detector_t *detector, int best_bpm)
{
    if (best_bpm == 0) {
        detector->pending_state = TEMPO_STATE_SEARCHING;
        detector->lock_consistency_frames = 0;
        detector->no_tempo_frame_count++;
        if (detector->no_tempo_frame_count * TEMPO_HOP_SIZE >= NO_TEMPO_TIMEOUT_SAMPLES) {
            detector->pending_state = TEMPO_STATE_NO_TEMPO;
        }
        return;
    }

    detector->no_tempo_frame_count = 0;

    if (detector->reported_bpm == best_bpm) {
        detector->lock_consistency_frames++;
    } else {
        detector->lock_consistency_frames = 1;
    }

    if (detector->lock_consistency_frames >= BPM_LOCK_REPORTS) {
        detector->pending_state = TEMPO_STATE_LOCKED;
    } else {
        detector->pending_state = TEMPO_STATE_CANDIDATE;
    }
}

static void push_output(tempo_detector_t *detector, int best_bpm)
{
    if (detector->reported_bpm && detector->pending_state == TEMPO_STATE_LOCKED && best_bpm != detector->reported_bpm) {
        best_bpm = limit_bpm_change(detector->reported_bpm, best_bpm);
    }

    detector->latest_output.bpm = best_bpm;
    detector->latest_output.confidence = compute_confidence(detector, best_bpm);
    detector->latest_output.state = detector->pending_state;
    detector->latest_output.input_level = detector->current_input_level;
    detector->latest_output.noise_level = detector->current_noise_level;
    detector->state = detector->pending_state;
    detector->reported_bpm = best_bpm;
    detector->reported_confidence = detector->latest_output.confidence;
    detector->output_ready = true;
}

void tempo_detector_init(tempo_detector_t *detector)
{
    memset(detector, 0, sizeof(*detector));
    detector->prev_energy = 0;
    detector->last_onset_sample = 0;
    detector->pending_state = TEMPO_STATE_SEARCHING;
    detector->latest_output.bpm = 0;
    detector->latest_output.confidence = 0;
    detector->latest_output.state = TEMPO_STATE_SEARCHING;
    detector->output_ready = false;
}

void tempo_detector_process(tempo_detector_t *detector, const int16_t *samples, size_t count)
{
    if (count != TEMPO_FRAME_SIZE) {
        return;
    }

    detector->sample_position += TEMPO_HOP_SIZE;
    int64_t energy = 0;
    for (size_t i = 0; i < count; ++i) {
        int32_t value = samples[i];
        energy += value < 0 ? -value : value;
    }

    int32_t current_energy = (int32_t)(energy / TEMPO_FRAME_SIZE);
    detector->current_input_level = current_energy * 100 / 2400;
    if (detector->current_input_level > 100) {
        detector->current_input_level = 100;
    } else if (detector->current_input_level < 0) {
        detector->current_input_level = 0;
    }

    push_energy(detector, current_energy);

    int32_t avg_energy = average_energy(detector);
    int32_t novelty = current_energy - avg_energy;
    if (novelty < 0) {
        novelty = 0;
    }
    detector->current_noise_level = avg_energy * 100 / 2400;
    if (detector->current_noise_level > 100) {
        detector->current_noise_level = 100;
    } else if (detector->current_noise_level < 0) {
        detector->current_noise_level = 0;
    }
    push_novelty(detector, novelty);

    bool valid_signal = current_energy >= MIN_ENERGY_FOR_SIGNAL;
    if (!valid_signal) {
        detector->pending_state = TEMPO_STATE_SEARCHING;
        detector->no_tempo_frame_count++;
    }

    int32_t novelty_threshold = NOVELTY_BASE_THRESHOLD + (average_novelty(detector) / NOVELTY_FACTOR);
    bool can_register_onset = detector->onset_count == 0 || detector->sample_position > detector->last_onset_sample + MIN_ONSET_INTERVAL_SAMPLES;
    if (valid_signal && novelty > novelty_threshold && can_register_onset) {
        push_onset(detector, detector->sample_position);
        detector->last_onset_sample = detector->sample_position;
        update_bpm_candidates(detector);
    }

    if (detector->sample_position - detector->last_report_sample >= OUTPUT_INTERVAL_SAMPLES) {
        detector->last_report_sample = detector->sample_position;
        int best_bpm = select_best_bpm(detector);
        if (best_bpm != 0) {
            best_bpm = resolve_tempo_ambiguity(detector, best_bpm);
        }
        update_state(detector, best_bpm);
        push_output(detector, best_bpm);
    }
}

bool tempo_detector_get_output(const tempo_detector_t *detector, tempo_output_t *output)
{
    if (!detector->output_ready) {
        return false;
    }
    if (output) {
        *output = detector->latest_output;
    }
    return true;
}

void tempo_detector_get_status(const tempo_detector_t *detector, tempo_output_t *output)
{
    if (!output) {
        return;
    }

    *output = detector->latest_output;
    output->state = detector->pending_state;
    output->input_level = detector->current_input_level;
    output->noise_level = detector->current_noise_level;
    if (output->state == TEMPO_STATE_SEARCHING || output->state == TEMPO_STATE_NO_TEMPO) {
        output->bpm = 0;
        output->confidence = 0;
    }
}

void tempo_detector_clear_output(tempo_detector_t *detector)
{
    detector->output_ready = false;
}

const char *tempo_state_to_string(tempo_state_t state)
{
    switch (state) {
        case TEMPO_STATE_SEARCHING:
            return "Searching";
        case TEMPO_STATE_CANDIDATE:
            return "Candidate";
        case TEMPO_STATE_LOCKED:
            return "Locked";
        case TEMPO_STATE_NO_TEMPO:
            return "No Tempo Detected";
        default:
            return "Unknown";
    }
}
