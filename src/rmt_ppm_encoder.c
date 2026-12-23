/**
 * @file
 * @brief RMT PPM encoder module.
 * @internal
 *
 * @copyright (C) 2025 Melexis N.V.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * @endinternal
 *
 * @ingroup lib_ppm_bootloader
 *
 * @details Implementations of the RMT PPM encoder module.
 *
 * @attention FOR DEMO PURPOSES ONLY!!
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/rmt_encoder.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"

#include "ppm_types.h"

#include "rmt_ppm_encoder.h"

static const char *TAG = "rmt_ppm_encoder";

/** Simple RMT encoder callback for PPM frames. */
static size_t IRAM_ATTR rmt_encode_ppm_cb(const void *data,
                                          size_t data_size,
                                          size_t symbols_written,
                                          size_t symbols_free,
                                          rmt_symbol_word_t *symbols,
                                          bool *done,
                                          void *arg) {
    (void)arg;
    const uint8_t *raw_data = (const uint8_t *)data;
    ppm_frame_type_t frame_type = (ppm_frame_type_t)raw_data[0];

    size_t total_symbols = 0;
    switch (frame_type) {
        case ftSession:
        case ftPage:
            total_symbols = 2 + (data_size * 4);
            break;
        case ftCalibration:
            total_symbols = 9;
            break;
        case ftEnter_Ppm:
            total_symbols = data_size;
            break;
        case ftUnknown:
        default:
            *done = true;
            return 0;
    }

    if (symbols_written >= total_symbols) {
        *done = true;
        return 0;
    }

    size_t remaining = total_symbols - symbols_written;
    size_t to_write = (remaining < symbols_free) ? remaining : symbols_free;

    for (size_t i = 0; i < to_write; i++) {
        size_t sym_idx = symbols_written + i;

        if (frame_type == ftEnter_Ppm) {
            uint32_t cur_pulse = ((uint32_t)raw_data[1 + sym_idx]) * (4000000 / 1000000);
            symbols[i].level0 = 1;
            symbols[i].duration0 = cur_pulse / 4;
            symbols[i].level1 = 0;
            symbols[i].duration1 = 3 * cur_pulse / 4;
        } else if (frame_type == ftCalibration) {
            symbols[i].level0 = 1;
            symbols[i].duration0 = PPM_PULSE_LOW_TIME;
            symbols[i].level1 = 0;
            symbols[i].duration1 = PPM_CALIB_PULSE_TIME - PPM_PULSE_LOW_TIME;
        } else if ((frame_type == ftSession) || (frame_type == ftPage)) {
            if (sym_idx == 0) {
                symbols[i].level0 = 0;
                symbols[i].duration0 = PPM_PULSE_LOW_TIME;
                symbols[i].level1 = 1;
                symbols[i].duration1 = PPM_PULSE_LOW_TIME;
            } else if (sym_idx == 1) {
                symbols[i].level0 = 0;
                if (frame_type == ftSession) {
                    symbols[i].duration0 = PPM_SESSION_PULSE_TIME - PPM_PULSE_LOW_TIME;
                } else {
                    symbols[i].duration0 = PPM_PAGE_PULSE_TIME - PPM_PULSE_LOW_TIME;
                }
                symbols[i].level1 = 1;
                symbols[i].duration1 = PPM_PULSE_LOW_TIME;
            } else {
                size_t data_sym = sym_idx - 2;
                size_t byte_index = 1 + (data_sym / 4);
                size_t bits_offset = (data_sym % 4) * 2;
                uint8_t two_bits = (raw_data[byte_index] >> (6 - bits_offset)) & 0x03;
                uint32_t total_time = 18 + (two_bits * PPM_BIT_DISTANCE);   /* 4.5us + (0~3*1.5us) */
                symbols[i].level0 = 0;
                symbols[i].duration0 = total_time - PPM_PULSE_LOW_TIME;
                symbols[i].level1 = 1;
                symbols[i].duration1 = PPM_PULSE_LOW_TIME;
            }
        }
    }

    if ((symbols_written + to_write) >= total_symbols) {
        *done = true;
    }

    return to_write;
}

esp_err_t rmt_ppm_encoder_new(const rmt_ppm_encoder_config_t *config, rmt_encoder_handle_t *ret_encoder) {
    ESP_RETURN_ON_FALSE(config && ret_encoder, ESP_ERR_INVALID_ARG, TAG, "invalid argument");
    const rmt_simple_encoder_config_t simple_cfg = {
        .callback = rmt_encode_ppm_cb,
        .arg = NULL,
        .min_chunk_size = 1,
    };
    return rmt_new_simple_encoder(&simple_cfg, ret_encoder);
}

esp_err_t rmt_ppm_encoder_delete(rmt_encoder_handle_t encoder) {
    return rmt_del_encoder(encoder);
}
