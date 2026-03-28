#include "audio_capture.h"

#include <limits.h>
#include <string.h>

#include "config.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_codec_dev_vol.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if AUDIO_USE_ADC
#include "esp_rom_sys.h"
#include "esp_timer.h"
#endif

static const char *TAG = "audio_capture";
static audio_frame_consumer_t s_consumer = NULL;

#if AUDIO_USE_ES8311
static i2s_chan_handle_t s_tx_handle = NULL;
static i2s_chan_handle_t s_rx_handle = NULL;
static esp_codec_dev_handle_t s_codec_handle = NULL;

static esp_err_t audio_capture_init_i2s(void)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(BOARD_CODEC_I2S_PORT, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_tx_handle, &s_rx_handle), TAG, "create i2s channel failed");

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BOARD_CODEC_I2S_MCLK,
            .bclk = BOARD_CODEC_I2S_BCLK,
            .ws = BOARD_CODEC_I2S_WS,
            .dout = BOARD_CODEC_I2S_DOUT,
            .din = BOARD_CODEC_I2S_DIN,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_384;

    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx_handle, &std_cfg), TAG, "init i2s tx failed");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx_handle, &std_cfg), TAG, "init i2s rx failed");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx_handle), TAG, "enable i2s tx failed");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_rx_handle), TAG, "enable i2s rx failed");

    return ESP_OK;
}

static esp_err_t audio_capture_init_codec(void)
{
    i2c_master_bus_handle_t i2c_bus_handle = NULL;
    i2c_master_bus_config_t i2c_cfg = {
        .i2c_port = BOARD_CODEC_I2C_PORT,
        .sda_io_num = BOARD_CODEC_I2C_SDA,
        .scl_io_num = BOARD_CODEC_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&i2c_cfg, &i2c_bus_handle), TAG, "init codec i2c failed");

    audio_codec_i2c_cfg_t codec_i2c_cfg = {
        .port = BOARD_CODEC_I2C_PORT,
        .addr = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = i2c_bus_handle,
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&codec_i2c_cfg);
    ESP_RETURN_ON_FALSE(ctrl_if != NULL, ESP_FAIL, TAG, "create codec i2c ctrl failed");

    audio_codec_i2s_cfg_t codec_i2s_cfg = {
        .port = BOARD_CODEC_I2S_PORT,
        .rx_handle = s_rx_handle,
        .tx_handle = s_tx_handle,
    };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&codec_i2s_cfg);
    ESP_RETURN_ON_FALSE(data_if != NULL, ESP_FAIL, TAG, "create codec i2s data failed");

    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    ESP_RETURN_ON_FALSE(gpio_if != NULL, ESP_FAIL, TAG, "create codec gpio failed");

    es8311_codec_cfg_t es8311_cfg = {
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH,
        .master_mode = false,
        .use_mclk = BOARD_CODEC_I2S_MCLK >= 0,
        .digital_mic = BOARD_CODEC_DIGITAL_MIC,
        .no_dac_ref = BOARD_CODEC_NO_DAC_REF,
        .pa_pin = -1,
        .pa_reverted = false,
        .hw_gain = {
            .pa_voltage = 5.0,
            .codec_dac_voltage = 3.3,
        },
        .mclk_div = 384,
    };
    const audio_codec_if_t *codec_if = es8311_codec_new(&es8311_cfg);
    ESP_RETURN_ON_FALSE(codec_if != NULL, ESP_FAIL, TAG, "create es8311 interface failed");

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN_OUT,
        .codec_if = codec_if,
        .data_if = data_if,
    };
    s_codec_handle = esp_codec_dev_new(&dev_cfg);
    ESP_RETURN_ON_FALSE(s_codec_handle != NULL, ESP_FAIL, TAG, "create codec device failed");

    esp_codec_dev_sample_info_t sample_cfg = {
        .bits_per_sample = I2S_DATA_BIT_WIDTH_16BIT,
        .channel = 2,
        .channel_mask = 0x03,
        .sample_rate = AUDIO_SAMPLE_RATE,
    };
    ESP_RETURN_ON_FALSE(esp_codec_dev_open(s_codec_handle, &sample_cfg) == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "open codec failed");
    ESP_RETURN_ON_FALSE(esp_codec_dev_set_in_gain(s_codec_handle, BOARD_CODEC_MIC_GAIN_DB) == ESP_CODEC_DEV_OK,
                        ESP_FAIL, TAG, "set mic gain failed");

    return ESP_OK;
}

static void audio_capture_task(void *arg)
{
    static int16_t mono_frame[AUDIO_FRAME_SIZE];
    static int16_t stereo_samples[AUDIO_HOP_SIZE * 2];
    size_t mono_index = 0;
    uint32_t stats_frame_count = 0;

    while (1) {
        size_t bytes_read = 0;
        esp_err_t err = i2s_channel_read(s_rx_handle, stereo_samples, sizeof(stereo_samples), &bytes_read, pdMS_TO_TICKS(1000));
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "i2s read failed: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        size_t stereo_count = bytes_read / sizeof(int16_t);
        int32_t left_peak = 0;
        int32_t right_peak = 0;
        int32_t mono_peak = 0;
        for (size_t i = 0; i + 1 < stereo_count; i += 2) {
            int32_t left = stereo_samples[i];
            int32_t right = stereo_samples[i + 1];
            int32_t left_abs = left < 0 ? -left : left;
            int32_t right_abs = right < 0 ? -right : right;
            int32_t selected = (left_abs >= right_abs) ? left : right;
            int32_t selected_abs = selected < 0 ? -selected : selected;

            if (left_abs > left_peak) {
                left_peak = left_abs;
            }
            if (right_abs > right_peak) {
                right_peak = right_abs;
            }
            if (selected_abs > mono_peak) {
                mono_peak = selected_abs;
            }

            mono_frame[mono_index++] = (int16_t)selected;
            if (mono_index >= AUDIO_FRAME_SIZE) {
                if (s_consumer) {
                    s_consumer(mono_frame, AUDIO_FRAME_SIZE);
                }
                memmove(mono_frame,
                        mono_frame + AUDIO_HOP_SIZE,
                        (AUDIO_FRAME_SIZE - AUDIO_HOP_SIZE) * sizeof(int16_t));
                mono_index = AUDIO_FRAME_SIZE - AUDIO_HOP_SIZE;
            }
        }

        stats_frame_count++;
        if (stats_frame_count >= AUDIO_SAMPLE_RATE / AUDIO_HOP_SIZE) {
            ESP_LOGI(TAG, "ES8311 frame peaks: L=%ld R=%ld M=%ld bytes=%u",
                     (long)left_peak,
                     (long)right_peak,
                     (long)mono_peak,
                     (unsigned)bytes_read);
            stats_frame_count = 0;
        }

        vTaskDelay(0);
    }
}

void audio_capture_init(void)
{
    ESP_ERROR_CHECK(audio_capture_init_i2s());
    ESP_ERROR_CHECK(audio_capture_init_codec());
    ESP_LOGI(TAG,
             "Audio capture initialized on ES8311/I2S (i2c=%d sda=%d scl=%d i2s=%d mclk=%d bclk=%d ws=%d din=%d gain=%d dmic=%d no_dac_ref=%d)",
             BOARD_CODEC_I2C_PORT,
             BOARD_CODEC_I2C_SDA,
             BOARD_CODEC_I2C_SCL,
             BOARD_CODEC_I2S_PORT,
             BOARD_CODEC_I2S_MCLK,
             BOARD_CODEC_I2S_BCLK,
             BOARD_CODEC_I2S_WS,
             BOARD_CODEC_I2S_DIN,
             BOARD_CODEC_MIC_GAIN_DB,
             BOARD_CODEC_DIGITAL_MIC,
             BOARD_CODEC_NO_DAC_REF);
}

#elif AUDIO_USE_ADC
static void audio_capture_task(void *arg)
{
    static int16_t frame_buffer[AUDIO_FRAME_SIZE];
    static int32_t dc_average = 0;
    static int32_t lowpass_state = 0;
    size_t frame_index = 0;
    uint32_t sample_budget = 0;
    uint64_t next_sample_time = esp_timer_get_time();

    while (1) {
        int raw = adc1_get_raw(ONBOARD_MIC_ADC_CHANNEL);
        int32_t sample = (int32_t)raw - AUDIO_ADC_RAW_MIDPOINT;

        dc_average += (sample - dc_average) >> DC_REMOVE_SHIFT;
        int32_t hpf = sample - dc_average;

        lowpass_state += ((hpf - lowpass_state) * LPF_ALPHA_NUM) / LPF_ALPHA_DEN;
        int32_t filtered_value = lowpass_state;

        if (filtered_value > INT16_MAX) {
            filtered_value = INT16_MAX;
        } else if (filtered_value < INT16_MIN) {
            filtered_value = INT16_MIN;
        }
        int16_t filtered = (int16_t)filtered_value;

        frame_buffer[frame_index++] = filtered;
        sample_budget++;

        if (frame_index >= AUDIO_FRAME_SIZE) {
            if (s_consumer) {
                s_consumer(frame_buffer, AUDIO_FRAME_SIZE);
            }
            memmove(frame_buffer,
                    frame_buffer + AUDIO_HOP_SIZE,
                    (AUDIO_FRAME_SIZE - AUDIO_HOP_SIZE) * sizeof(int16_t));
            frame_index = AUDIO_FRAME_SIZE - AUDIO_HOP_SIZE;
            vTaskDelay(pdMS_TO_TICKS(1));
        }

        next_sample_time += MICROSECONDS_PER_SECOND / AUDIO_SAMPLE_RATE;
        int64_t delay_us = (int64_t)(next_sample_time - esp_timer_get_time());
        if (delay_us > 0) {
            esp_rom_delay_us((uint32_t)delay_us);
        }

        if (sample_budget >= AUDIO_HOP_SIZE) {
            sample_budget = 0;
            vTaskDelay(0);
        }
    }
}

void audio_capture_init(void)
{
    adc1_config_width(ADC_WIDTH_BIT_12);
    adc1_config_channel_atten(ONBOARD_MIC_ADC_CHANNEL, AUDIO_ADC_ATTENUATION);
    ESP_LOGI(TAG, "Audio capture initialized on ADC channel %d", ONBOARD_MIC_ADC_CHANNEL);
}
#else
#error "No microphone capture path enabled. Configure a supported audio input in menuconfig."
#endif

void audio_capture_register_consumer(audio_frame_consumer_t consumer)
{
    s_consumer = consumer;
}

void audio_capture_start(void)
{
    xTaskCreate(audio_capture_task,
                "audio_capture",
                AUDIO_CAPTURE_STACK_SIZE,
                NULL,
                6,
                NULL);
}
