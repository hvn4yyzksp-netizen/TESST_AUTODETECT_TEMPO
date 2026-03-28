#include <stdio.h>
#include "config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "audio_capture.h"
#include "tempo_detector.h"
#include "display.h"

static const char *TAG = "tempo_autodetect";
static tempo_detector_t detector;
static tempo_output_t latched_output;
static bool ui_locked = false;

static void tempo_frame_consumer(const int16_t *frame, size_t samples)
{
    tempo_detector_process(&detector, frame, samples);
}

void app_main(void)
{
    ESP_LOGI(TAG, "Tempo auto-detect starting");

    display_init();
    tempo_detector_init(&detector);
    latched_output.state = TEMPO_STATE_SEARCHING;
    audio_capture_init();
    audio_capture_register_consumer(tempo_frame_consumer);
    audio_capture_start();

    while (1) {
        tempo_output_t output;
        tempo_detector_get_status(&detector, &output);
        if (!ui_locked) {
            display_update_status(&output);
        } else {
            display_update_status(&latched_output);
        }

        if (tempo_detector_get_output(&detector, &output)) {
            ESP_LOGI(TAG, "BPM=%d confidence=%d%% state=%s level=%d noise=%d",
                     output.bpm,
                     output.confidence,
                     tempo_state_to_string(output.state),
                     output.input_level,
                     output.noise_level);

            if (!ui_locked &&
                output.state == TEMPO_STATE_LOCKED &&
                output.confidence >= UI_LOCK_CONFIDENCE) {
                latched_output = output;
                ui_locked = true;
                ESP_LOGI(TAG, "UI locked at BPM=%d confidence=%d%%",
                         latched_output.bpm,
                         latched_output.confidence);
                display_update_status(&latched_output);
            }

            tempo_detector_clear_output(&detector);
        }

        vTaskDelay(pdMS_TO_TICKS(OUTPUT_POLL_DELAY_MS));
    }
}
