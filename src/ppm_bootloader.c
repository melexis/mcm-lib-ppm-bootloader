/**
 * @file
 * @brief PPM bootloader module.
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
 * @details Implementations of the PPM bootloader module.
 *
 * @attention FOR DEMO PURPOSES ONLY!!
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "sdkconfig.h"

#include "esp_err.h"
#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "intelhex.h"
#include "mlx_chip.h"
#include "mlx_crc.h"

#include "ppm_bootloader_err.h"
#include "ppm_session.h"
#include "rmt_ppm.h"

#include "ppm_bootloader.h"

static const char *TAG = "ppm_btl";


/** Get a pointer to the flash crc calculation method for a specific memory type
 *
 * @param[in]  type  type of memory to calculate crc for.
 *
 * @return  flash crc calculation method.
 */
static flash_crc_func_t ppmbtl_getFlashCrcFunc(mlx_memory_type_t type);

/** Get a pointer to the eeprom crc calculation method for a specific memory type
 *
 * @param[in]  type  type of memory to calculate crc for.
 *
 * @return  eeprom crc calculation method.
 */
static eeprom_crc_func_t ppmbtl_getEepromCrcFunc(mlx_memory_type_t type);

/** Request the ic to enter into programming mode
 *
 * @param[in]  broadcast  en/disable broadcast mode during upload.
 * @param[in]  bitrate  bitrate to be used [bps].
 * @param[in]  pattern_time  time to transmit enter ppm mode pattern (in ms).
 * @param[out]  chip_info  information about the connected chip.
 * @return  an error code representing the result of the operation.
 */
static ppm_err_t ppmbtl_enterProgrammingMode(bool broadcast,
                                             uint32_t bitrate,
                                             uint32_t pattern_time,
                                             const mlx_chip_t ** chip_info);

/** Request to unlock the chip memories
 *
 * @remark  function passes silently for chips not supporting seed/key sessions.
 * @param[in]  chip_info  information about the connected chip as returned by enter_programming_mode().
 * @param[in]  flash_keys  flash protection keys for the chip (NULL or all 0's for chip default key).
 * @return  an error code representing the result of the operation.
 */
static ppm_err_t ppmbtl_unlockMemories(const mlx_chip_t * chip_info,
                                       const uint32_t flash_keys[4]);

/** Request the ic to exit from programming mode
 *
 * @param[in]  chip_info  information about the connected chip as returned by enter_programming_mode().
 * @param[in]  broadcast  en/disable broadcast mode during upload.
 * @return  an error code representing the result of the operation.
 */
static ppm_err_t ppmbtl_exitProgrammingMode(const mlx_chip_t * chip_info,
                                            bool broadcast);

/** Program the flash memory of the connected ic
 *
 * @param[in]  chip_info  information about the connected chip as returned by enter_programming_mode().
 * @param[in]  broadcast  en/disable broadcast mode during upload.
 * @param[in]  ihex  intel hex container to be programmed.
 * @return  an error code representing the result of the operation.
 */
static ppm_err_t ppmbtl_programFlashMemory(const mlx_chip_t * chip_info,
                                           bool broadcast,
                                           ihexContainer_t * ihex);

/** Verify the flash memory of the connected ic
 *
 * @param[in]  chip_info  information about the connected chip as returned by enter_programming_mode().
 * @param[in]  ihex  intel hex container to be verified.
 * @return  an error code representing the result of the operation.
 */
static ppm_err_t ppmbtl_verifyFlashMemory(const mlx_chip_t * chip_info,
                                          ihexContainer_t * ihex);

/** Program the flash cs memory of the connected ic
 *
 * @param[in]  chip_info  information about the connected chip as returned by enter_programming_mode().
 * @param[in]  broadcast  en/disable broadcast mode during upload.
 * @param[in]  ihex  intel hex container to be programmed.
 * @return  an error code representing the result of the operation.
 */
static ppm_err_t ppmbtl_programFlashCsMemory(const mlx_chip_t * chip_info,
                                             bool broadcast,
                                             ihexContainer_t * ihex);

/** Verify the flash cs memory of the connected ic
 *
 * @param[in]  chip_info  information about the connected chip as returned by enter_programming_mode().
 * @param[in]  ihex  intel hex container to be verified.
 * @return  an error code representing the result of the operation.
 */
static ppm_err_t ppmbtl_verifyFlashCsMemory(const mlx_chip_t * chip_info,
                                            ihexContainer_t * ihex);

/** Program the eeprom memory of the connected ic
 *
 * @param[in]  chip_info  information about the connected chip as returned by enter_programming_mode().
 * @param[in]  broadcast  en/disable broadcast mode during upload.
 * @param[in]  ihex  intel hex container to be programmed.
 * @return  an error code representing the result of the operation.
 */
static ppm_err_t ppmbtl_programEepromMemory(const mlx_chip_t * chip_info,
                                            bool broadcast,
                                            ihexContainer_t * ihex);

/** Verify the eeprom memory of the connected ic
 *
 * @param[in]  chip_info  information about the connected chip as returned by enter_programming_mode().
 * @param[in]  ihex  intel hex container to be verified.
 * @return  an error code representing the result of the operation.
 */
static ppm_err_t ppmbtl_verifyEepromMemory(const mlx_chip_t * chip_info,
                                           ihexContainer_t * ihex);

/** Check and if needed execute a programming keys session
 *
 * @param[in]  chip_info  information about the connected chip as returned by enter_programming_mode().
 * @param[in]  broadcast  en/disable broadcast mode during upload.
 * @return  an error code representing the result of the operation.
 */
static ppm_err_t ppmbtl_checkAndDoProgKeysSession(const mlx_chip_t * chip_info,
                                                  bool broadcast);


/** Mapping to link memory type with their respective crc calculation function */
const struct {
    mlx_memory_type_t type;       /**< memory type */
    flash_crc_func_t func;        /**< crc calculation function */
} flash_crc_funcs[] = {
    {MEM_TYPE_GANYMEDE_XFE, crc_calcGanyXfeCrc},
    {MEM_TYPE_GANYMEDE_KF, crc_calcGanyKfCrc},
    {MEM_TYPE_GANYMEDE_KF2, crc_calcGanyKf2FlashCrc},
    {MEM_TYPE_AMALTHEA_XFE, crc_calc24bitCrc},
    {MEM_TYPE_AMALTHEA_KF, crc_calc24bitCrc},
    {MEM_TYPE_AMALTHEA_XFE2, crc_calc24bitCrc},
};

/** Mapping to link memory type with their respective eeprom crc calculation function */
const struct {
    mlx_memory_type_t type;       /**< memory type */
    eeprom_crc_func_t func;       /**< crc calculation function */
} eeprom_crc_funcs[] = {
    {MEM_TYPE_GANYMEDE_KF2, crc_calcGanyKf2Crc},
    {MEM_TYPE_GANYMEDE_XFE, crc_calc16bitCrcCcit},
    {MEM_TYPE_GANYMEDE_KF, crc_calc16bitCrcCcit},
    {MEM_TYPE_AMALTHEA_XFE, crc_calc16bitCrcCcit},
    {MEM_TYPE_AMALTHEA_KF, crc_calc16bitCrcCcit},
    {MEM_TYPE_AMALTHEA_XFE2, crc_calc16bitCrcCcit},
};

static uint32_t keyCalculation(uint32_t seed, const uint32_t flash_prot_key[4]) {
    uint32_t hashed = seed;

    hashed ^= flash_prot_key[0];
    for (uint8_t i = 0u; i < 7u; i++) {
        uint32_t carry = (hashed >> 31) & 1u;
        hashed = (hashed << 1) + carry;
        if (carry == 1u) {
            hashed -= flash_prot_key[1];
            hashed ^= flash_prot_key[2];
        }
        hashed += flash_prot_key[3];
    }

    return hashed;
}

static flash_crc_func_t ppmbtl_getFlashCrcFunc(mlx_memory_type_t type) {
    for (int i = 0; i < sizeof(flash_crc_funcs) / sizeof(flash_crc_funcs[0]); i++) {
        if (flash_crc_funcs[i].type == type) {
            return flash_crc_funcs[i].func;
        }
    }
    return NULL;
}

static eeprom_crc_func_t ppmbtl_getEepromCrcFunc(mlx_memory_type_t type) {
    for (int i = 0; i < sizeof(eeprom_crc_funcs) / sizeof(eeprom_crc_funcs[0]); i++) {
        if (eeprom_crc_funcs[i].type == type) {
            return eeprom_crc_funcs[i].func;
        }
    }
    return NULL;
}

static ppm_err_t ppmbtl_enterProgrammingMode(bool broadcast,
                                             uint32_t bitrate,
                                             uint32_t pattern_time,
                                             const mlx_chip_t ** chip_info) {
    ppm_err_t result = PPM_OK;

    if (chip_info != NULL) {
        if (rmt_ppm_send_enter_ppm_pattern(pattern_time) != ESP_OK) {
            result = PPM_FAIL_BTL_ENTER_PPM_MODE;
        }

        esp_rom_delay_us(5000);

        if (result == PPM_OK) {
            if (rmt_ppm_set_bitrate(bitrate) != ESP_OK) {
                result = PPM_FAIL_SET_BAUD;
            }
        }

        if (result == PPM_OK) {
            if (rmt_ppm_send_calibration_frame() != ESP_OK) {
                result = PPM_FAIL_CALIBRATION;
            }
        }

        uint16_t project_id;
        if (result == PPM_OK) {
            ppm_session_config_t unlock_cfg = PPM_SESSION_UNLOCK_DEFAULT;
            unlock_cfg.request_ack = !broadcast;
            if (ppmsession_doUnlock(&unlock_cfg, &project_id) != ESP_OK) {
                result = PPM_FAIL_UNLOCK;
            }
        }

        if (result == PPM_OK) {
            ESP_LOGI(TAG, "Detected project id %i", project_id);
            *chip_info = mlxchip_get_camcu_chip(project_id);
            if (*chip_info == NULL) {
                *chip_info = mlxchip_get_ganymede_chip(project_id);
            }
            if ((*chip_info == NULL) || ((*chip_info)->bootloaders.ppm_loader == NULL)) {
                result = PPM_FAIL_CHIP_NOT_SUPPORTED;
            }
        }
    } else {
        result = PPM_FAIL_INTERNAL;
    }

    return result;
}

static ppm_err_t ppmbtl_unlockMemories(const mlx_chip_t * chip_info, const uint32_t flash_keys[4]) {
    ppm_err_t result = PPM_FAIL_UNKNOWN;

    if ((chip_info != NULL) && (chip_info->bootloaders.ppm_loader != NULL)) {
        const mlx_ppm_loader_t * loader = chip_info->bootloaders.ppm_loader;
        if (loader->seed_key_session) {
            uint32_t seed = 0u;
            ppm_session_config_t seed_cfg = PPM_SESSION_REQUEST_SEED_DEFAULT;
            if (ppmsession_doRequestSeed(&seed_cfg, &seed) == ESP_OK) {
                const uint32_t * keys = flash_keys;
                if ((keys == NULL) ||
                    ((keys[0] == 0u) && (keys[1] == 0u) && (keys[2] == 0u) && (keys[3] == 0u))) {
                    if (chip_info->protection_key != NULL) {
                        keys = chip_info->protection_key->defaults;
                    }
                }
                if (keys != NULL) {
                    uint32_t key = keyCalculation(seed, keys);
                    ppm_session_config_t key_cfg = PPM_SESSION_SEND_KEY_DEFAULT;
                    if (ppmsession_doSendKey(&key_cfg, key) == ESP_OK) {
                        result = PPM_OK;
                    } else {
                        result = PPM_FAIL_UNLOCK_MEMORIES;
                    }
                } else {
                    result = PPM_FAIL_INTERNAL;
                }
            } else {
                result = PPM_FAIL_UNLOCK_MEMORIES;
            }
        } else {
            result = PPM_OK;
        }
    } else {
        result = PPM_FAIL_INTERNAL;
    }

    return result;
}

static ppm_err_t ppmbtl_exitProgrammingMode(const mlx_chip_t * chip_info, bool broadcast) {
    ppm_err_t result = PPM_FAIL_UNKNOWN;
    if (chip_info != NULL) {
        uint16_t proj_id_resp;
        ppm_session_config_t reset_cfg = PPM_SESSION_CHIP_RESET_DEFAULT;
        reset_cfg.request_ack = !broadcast;
        if (ppmsession_doChipReset(&reset_cfg, &proj_id_resp) == ESP_OK) {
            result = PPM_OK;
        }
    } else {
        result = PPM_FAIL_INTERNAL;
    }
    return result;
}

static ppm_err_t ppmbtl_programFlashMemory(const mlx_chip_t * chip_info, bool broadcast, ihexContainer_t * ihex) {
    ppm_err_t result;
    if ((ihex == NULL) || (chip_info == NULL)) {
        result = PPM_FAIL_INTERNAL;
    } else {
        result = ppmbtl_checkAndDoProgKeysSession(chip_info, broadcast);
        if (result == PPM_OK) {
            uint32_t memStart = chip_info->memories.flash->start;
            uint32_t memEnd = chip_info->memories.flash->start + chip_info->memories.flash->length - 1;

            if ((intelhex_minAddress(ihex) > memEnd) || (intelhex_maxAddress(ihex) < memStart)) {
                result = PPM_FAIL_MISSING_DATA;
            } else {
                size_t memLen = chip_info->memories.flash->length;
                uint8_t *content = malloc(memLen);
                if (content == NULL) {
                    result = PPM_FAIL_INTERNAL;
                } else {
                    (void)intelhex_getFilled(ihex, memStart, content, memLen);

                    ppm_session_config_t session_cfg = PPM_SESSION_FLASH_PROG_AMALTHEA_DEFAULT;
                    session_cfg.request_ack = !broadcast;
                    session_cfg.page_size = chip_info->memories.flash->page / sizeof(uint16_t);
                    session_cfg.page0_ack_timeout = (uint16_t)(memLen / chip_info->memories.flash->erase_unit *
                                                               chip_info->memories.flash->erase_time * 1.25);
                    session_cfg.pageX_ack_timeout = (uint16_t)(chip_info->memories.flash->write_time * 1.25);
                    session_cfg.session_ack_timeout = session_cfg.pageX_ack_timeout + (uint16_t)(memLen * 0.0000625);
                    session_cfg.crc_func = ppmbtl_getFlashCrcFunc(chip_info->memories.flash->type);
                    if (ppmsession_doFlashProgramming(&session_cfg, &content[0], memLen) != PPM_OK) {
                        result = PPM_FAIL_PROGRAMMING_FAILED;
                    }
                }
                free(content);
            }
        }
    }
    return result;
}

static ppm_err_t ppmbtl_verifyFlashMemory(const mlx_chip_t * chip_info, ihexContainer_t * ihex) {
    ppm_err_t result = PPM_FAIL_UNKNOWN;
    if ((ihex == NULL) || (chip_info == NULL)) {
        result = PPM_FAIL_INTERNAL;
    } else {
        size_t memLen = chip_info->memories.flash->length;
        uint32_t memStart = chip_info->memories.flash->start;
        uint32_t memEnd = chip_info->memories.flash->start + chip_info->memories.flash->length - 1;

        if ((memLen <= 4) ||
            (intelhex_minAddress(ihex) > memEnd) ||
            (intelhex_maxAddress(ihex) < memStart)) {
            result = PPM_FAIL_MISSING_DATA;
        } else {
            uint16_t *content = (uint16_t *)malloc(memLen);
            flash_crc_func_t crc_func = ppmbtl_getFlashCrcFunc(chip_info->memories.flash->type);
            if ((content == NULL) || (crc_func == NULL)) {
                result = PPM_FAIL_INTERNAL;
            } else {
                (void)intelhex_getFilled(ihex, memStart, (uint8_t*)content, memLen);
                uint32_t hex_crc = crc_func(content, memLen / 2, 1u);
                uint32_t chip_crc;

                ppm_session_config_t session_cfg = PPM_SESSION_FLASH_CRC_DEFAULT;
                session_cfg.page_size = chip_info->memories.flash->page / sizeof(uint16_t);
                session_cfg.session_ack_timeout = (uint16_t)(memLen * 0.0000625);
                if ((ppmsession_doFlashCrc(&session_cfg, memLen, &chip_crc) != ESP_OK) || (chip_crc != hex_crc)) {
                    result = PPM_FAIL_VERIFY_FAILED;
                } else {
                    result = PPM_OK;
                }
            }
            free(content);
        }
    }
    return result;
}

static ppm_err_t ppmbtl_programFlashCsMemory(const mlx_chip_t * chip_info, bool broadcast, ihexContainer_t * ihex) {
    ppm_err_t result = PPM_FAIL_UNKNOWN;
    if ((ihex == NULL) || (chip_info == NULL)) {
        result = PPM_FAIL_INTERNAL;
    } else {
        result = ppmbtl_checkAndDoProgKeysSession(chip_info, broadcast);
        if (result == PPM_OK) {
            uint32_t memStart = chip_info->memories.flash_cs->start;
            uint32_t memEnd = chip_info->memories.flash_cs->start + chip_info->memories.flash_cs->writeable - 1;

            if ((intelhex_minAddress(ihex) > memEnd) || (intelhex_maxAddress(ihex) < memStart)) {
                result = PPM_FAIL_MISSING_DATA;
            } else {
                /* determine length to program */
                size_t memLen = intelhex_maxAddress(ihex) - chip_info->memories.flash_cs->start + 1;
                if (memLen > chip_info->memories.flash_cs->writeable) {
                    memLen = chip_info->memories.flash_cs->writeable;
                }
                /* make page aligned */
                if ((memLen % chip_info->memories.flash_cs->page) != 0) {
                    memLen = memLen - (memLen % chip_info->memories.flash_cs->page) +
                             chip_info->memories.flash_cs->page;
                }
                uint8_t *content = malloc(memLen);
                if (content == NULL) {
                    result = PPM_FAIL_INTERNAL;
                } else {
                    (void)intelhex_getFilled(ihex, memStart, content, memLen);

                    ppm_session_config_t session_cfg = PPM_SESSION_FLASH_CS_PROG_DEFAULT;
                    session_cfg.request_ack = !broadcast;
                    session_cfg.page_size = chip_info->memories.flash_cs->page / sizeof(uint16_t);
                    session_cfg.page0_ack_timeout = (uint16_t)(memLen / chip_info->memories.flash_cs->page *
                                                               chip_info->memories.flash_cs->erase_time * 1.25);
                    session_cfg.pageX_ack_timeout = (uint16_t)(chip_info->memories.flash_cs->write_time * 1.25);
                    session_cfg.session_ack_timeout = session_cfg.pageX_ack_timeout + (uint16_t)(memLen * 0.0000625);
                    if (ppmsession_doFlashCsProgramming(&session_cfg, &content[0], memLen) != PPM_OK) {
                        result = PPM_FAIL_PROGRAMMING_FAILED;
                    }
                }
                free(content);
            }
        }
    }
    return result;
}

static ppm_err_t ppmbtl_verifyFlashCsMemory(const mlx_chip_t * chip_info, ihexContainer_t * ihex) {
    ppm_err_t result = PPM_FAIL_UNKNOWN;
    if ((ihex == NULL) || (chip_info == NULL)) {
        result = PPM_FAIL_INTERNAL;
    } else {
        uint32_t memStart = chip_info->memories.flash_cs->start;
        uint32_t memEnd = chip_info->memories.flash_cs->start + chip_info->memories.flash_cs->length - 1;

        if ((intelhex_minAddress(ihex) > memEnd) || (intelhex_maxAddress(ihex) < memStart)) {
            result = PPM_FAIL_MISSING_DATA;
        } else {
            /* determine length to program */
            size_t memLen = intelhex_maxAddress(ihex) - chip_info->memories.flash_cs->start + 1;
            if (memLen > chip_info->memories.flash_cs->length) {
                memLen = chip_info->memories.flash_cs->length;
            }
            /* make page aligned */
            if ((memLen % chip_info->memories.flash_cs->page) != 0) {
                memLen = memLen - (memLen % chip_info->memories.flash_cs->page) +
                         chip_info->memories.flash_cs->page;
            }
            uint8_t *content = malloc(memLen);
            if (content == NULL) {
                result = PPM_FAIL_INTERNAL;
            } else {
                (void)intelhex_getFilled(ihex, memStart, (uint8_t*)content, memLen);

                uint16_t hex_crc = crc_calc16bitCrc(&content[0], memLen, 0x1D0Fu);
                uint16_t chip_crc;
                ppm_session_config_t session_cfg = PPM_SESSION_FLASH_CS_CRC_DEFAULT;
                session_cfg.page_size = chip_info->memories.flash_cs->page / sizeof(uint16_t);
                if ((ppmsession_doFlashCsCrc(&session_cfg, memLen, &chip_crc) != ESP_OK) || (chip_crc != hex_crc)) {
                    result = PPM_FAIL_VERIFY_FAILED;
                } else {
                    result = PPM_OK;
                }
            }
            free(content);
        }
    }
    return result;
}

static ppm_err_t ppmbtl_programEepromMemory(const mlx_chip_t * chip_info, bool broadcast, ihexContainer_t * ihex) {
    ppm_err_t result = PPM_FAIL_UNKNOWN;
    if ((ihex == NULL) || (chip_info == NULL)) {
        result = PPM_FAIL_INTERNAL;
    } else {
        result = ppmbtl_checkAndDoProgKeysSession(chip_info, broadcast);
        if (result == PPM_OK) {
            uint32_t memStart = chip_info->memories.nv_memory->start;
            uint32_t memEnd = chip_info->memories.nv_memory->start + chip_info->memories.nv_memory->writeable - 1;

            if ((intelhex_minAddress(ihex) > memEnd) || (intelhex_maxAddress(ihex) < memStart)) {
                result = PPM_FAIL_MISSING_DATA;
            } else {
                uint8_t *content = malloc(chip_info->memories.nv_memory->writeable);
                if (content == NULL) {
                    result = PPM_FAIL_INTERNAL;
                } else {
                    /* assemble blocks of eeprom pages */
                    uint32_t currAddr = memStart;
                    while ((currAddr < memEnd) && (result == PPM_OK)) {
                        bool inBlock = true;
                        uint16_t currLen = 0u;
                        uint16_t currOff = currAddr - memStart;
                        while ((inBlock) && (currAddr < memEnd)) {
                            if (intelhex_countBytesInRange(ihex,
                                                           currAddr,
                                                           chip_info->memories.nv_memory->page) != 0) {
                                (void)intelhex_getFilled(ihex,
                                                         currAddr,
                                                         &content[currLen],
                                                         chip_info->memories.nv_memory->page);
                                currLen += chip_info->memories.nv_memory->page;
                                currAddr += chip_info->memories.nv_memory->page;
                            } else {
                                inBlock = false;
                                currAddr = currAddr + chip_info->memories.nv_memory->page;
                            }
                        }
                        if (currLen > 0) {
                            /* perform eeprom prog session */
                            ppm_session_config_t session_cfg = PPM_SESSION_EEPROM_PROG_DEFAULT;
                            session_cfg.request_ack = !broadcast;
                            session_cfg.page_size = chip_info->memories.nv_memory->page / sizeof(uint16_t);
                            session_cfg.page0_ack_timeout = (uint16_t)(chip_info->memories.nv_memory->write_time *
                                                                       1.25);
                            session_cfg.pageX_ack_timeout = (uint16_t)(chip_info->memories.nv_memory->write_time *
                                                                       1.25);
                            session_cfg.session_ack_timeout = session_cfg.pageX_ack_timeout;
                            session_cfg.eeprom_crc_func = ppmbtl_getEepromCrcFunc(chip_info->memories.nv_memory->type);
                            if (ppmsession_doEepromProgramming(&session_cfg,
                                                               currOff,
                                                               &content[0],
                                                               currLen) != PPM_OK) {
                                result = PPM_FAIL_PROGRAMMING_FAILED;
                            }
                        }
                    }
                }
                free(content);
            }
        }
    }
    return result;
}

static ppm_err_t ppmbtl_verifyEepromMemory(const mlx_chip_t * chip_info, ihexContainer_t * ihex) {
    ppm_err_t result = PPM_FAIL_UNKNOWN;
    if ((ihex == NULL) || (chip_info == NULL)) {
        result = PPM_FAIL_INTERNAL;
    } else {
        uint32_t memStart = chip_info->memories.nv_memory->start;
        uint32_t memEnd = chip_info->memories.nv_memory->start + chip_info->memories.nv_memory->length - 1;

        if ((intelhex_minAddress(ihex) > memEnd) || (intelhex_maxAddress(ihex) < memStart)) {
            result = PPM_FAIL_MISSING_DATA;
        } else {
            uint8_t *content = malloc(chip_info->memories.nv_memory->length);
            eeprom_crc_func_t crc_func = ppmbtl_getEepromCrcFunc(chip_info->memories.nv_memory->type);
            if ((content == NULL) || (crc_func == NULL)) {
                result = PPM_FAIL_INTERNAL;
            } else {
                /* assemble blocks of eeprom pages */
                uint32_t currAddr = memStart;
                result = PPM_OK;
                while ((currAddr < memEnd) && (result == PPM_OK)) {
                    bool inBlock = true;
                    uint16_t currLen = 0u;
                    uint16_t currOff = currAddr - memStart;
                    while ((inBlock) && (currAddr < memEnd)) {
                        if (intelhex_countBytesInRange(ihex,
                                                       currAddr,
                                                       chip_info->memories.nv_memory->page) != 0) {
                            (void)intelhex_getFilled(ihex,
                                                     currAddr,
                                                     &content[currLen],
                                                     chip_info->memories.nv_memory->page);
                            currLen += chip_info->memories.nv_memory->page;
                            currAddr += chip_info->memories.nv_memory->page;
                        } else {
                            inBlock = false;
                            currAddr = currAddr + chip_info->memories.nv_memory->page;
                        }
                    }
                    if (currLen > 0) {
                        /* perform eeprom crc session */
                        uint16_t hex_crc = crc_func((const uint16_t *)(&content[0]), currLen / 2);
                        uint16_t chip_crc;
                        ppm_session_config_t session_cfg = PPM_SESSION_EEPROM_CRC_DEFAULT;
                        session_cfg.page_size = chip_info->memories.nv_memory->page / sizeof(uint16_t);
                        if ((ppmsession_doEepromCrc(&session_cfg, currOff, currLen, &chip_crc) != ESP_OK) ||
                            (chip_crc != hex_crc)) {
                            result = PPM_FAIL_VERIFY_FAILED;
                        }
                    }
                }
            }
            free(content);
        }
    }
    return result;
}

static ppm_err_t ppmbtl_checkAndDoProgKeysSession(const mlx_chip_t * chip_info, bool broadcast) {
    ppm_err_t result = PPM_FAIL_UNKNOWN;

    if (chip_info->bootloaders.ppm_loader != NULL) {
        if (chip_info->bootloaders.ppm_loader->prog_keys != NULL) {
            ppm_session_config_t prog_keys_cfg = PPM_SESSION_PROG_KEYS_DEFAULT;
            prog_keys_cfg.request_ack = !broadcast;
            if (ppmsession_doFlashProgKeys(&prog_keys_cfg,
                                           chip_info->bootloaders.ppm_loader->prog_keys->values,
                                           chip_info->bootloaders.ppm_loader->prog_keys->length) == ESP_OK) {
                result = PPM_OK;
            }
        } else {
            result = PPM_OK;
        }
    }

    return result;
}

void ppmbtl_init(void) {
    rmt_ppm_config_t cfg = {
        .tx_gpio_num = CONFIG_PPM_BOOTLOADER_TX,
        .rx_gpio_num = CONFIG_PPM_BOOTLOADER_RX,
    };
    ESP_ERROR_CHECK(rmt_ppm_init(&cfg));
}

esp_err_t ppmbtl_enable(void) {
    return rmt_ppm_enable();
}

esp_err_t ppmbtl_disable(void) {
    return rmt_ppm_disable();
}

ppm_err_t ppmbtl_readChipInfo(bool manpow, uint16_t *project_id) {
    ppm_err_t retval = PPM_OK;

    uint32_t pattern_time = 50000u;
    if (manpow) {
        pattern_time = 100000u;
    } else {
        if (ppmbtl_chipPowered()) {
            ppmbtl_chipPower(false);
            vTaskDelay(100 / portTICK_PERIOD_MS);
        }

        int32_t vsup = ppmbtl_getVSupply();
        if (vsup < 4500) {
            ESP_LOGE(TAG, "Vsup level is too low %i mV", (int)vsup);
            retval = PPM_FAIL_VSUP_LOW;
        }

        /* wait for chip voltage to decrease below 650 mV so the chip RSTAT bit resets */
        int32_t vchip;
        for (int i = 0; i < 40; i++) {
            vchip = ppmbtl_getVChip();
            if (vchip < 650) {
                break;
            }
            vTaskDelay(50 / portTICK_PERIOD_MS);
        }
        if (vchip > 2000) {
            ESP_LOGE(TAG, "Vchip level is too high %i mV, chip not properly reset", (int)vchip);
            retval = PPM_FAIL_CHIP_POWERED;
        }
    }

    if (retval == PPM_OK) {
        if (rmt_ppm_send_enter_ppm_pattern(pattern_time) != ESP_OK) {
            retval = PPM_FAIL_BTL_ENTER_PPM_MODE;
        }

        esp_rom_delay_us(5000);

        if ((retval == PPM_OK) && (rmt_ppm_set_bitrate(300000u) != ESP_OK)) {
            retval = PPM_FAIL_SET_BAUD;
        }

        if ((retval == PPM_OK) && (rmt_ppm_send_calibration_frame() != ESP_OK)) {
            retval = PPM_FAIL_CALIBRATION;
        }

        if (retval == PPM_OK) {
            ppm_session_config_t unlock_cfg = PPM_SESSION_UNLOCK_DEFAULT;
            unlock_cfg.request_ack = true;
            if (ppmsession_doUnlock(&unlock_cfg, project_id) != ESP_OK) {
                retval = PPM_FAIL_UNLOCK;
            }
        }

        uint16_t proj_id_resp;
        ppm_session_config_t reset_cfg = PPM_SESSION_CHIP_RESET_DEFAULT;
        reset_cfg.request_ack = false;
        (void)ppmsession_doChipReset(&reset_cfg, &proj_id_resp);

        if (!manpow) {
            ppmbtl_chipPower(false);
        }
    }

    return retval;
}

ppm_err_t ppmbtl_doAction(bool manpow,
                          bool broadcast,
                          uint32_t bitrate,
                          const uint32_t flash_keys[4],
                          ppm_memory_t memory,
                          ppm_action_t action,
                          ihexContainer_t * ihex) {
    ppm_err_t retval = PPM_OK;

    if (ihex != NULL) {
        uint32_t pattern_time = 50000u;
        if (manpow) {
            pattern_time = 100000u;
        } else {
            if (ppmbtl_chipPowered()) {
                ppmbtl_chipPower(false);
                vTaskDelay(100 / portTICK_PERIOD_MS);
            }

            int32_t vsup = ppmbtl_getVSupply();
            if (vsup < 4500) {
                ESP_LOGE(TAG, "Vsup level is too low %i mV", (int)vsup);
                retval = PPM_FAIL_VSUP_LOW;
            }

            /* wait for chip voltage to decrease below 650 mV so the chip RSTAT bit resets */
            int32_t vchip;
            for (int i = 0; i < 40; i++) {
                vchip = ppmbtl_getVChip();
                if (vchip < 650) {
                    break;
                }
                vTaskDelay(50 / portTICK_PERIOD_MS);
            }
            if (vchip > 2000) {
                ESP_LOGE(TAG, "Vchip level is too high %i mV, chip not properly reset", (int)vchip);
                retval = PPM_FAIL_CHIP_POWERED;
            }
        }

        if (retval == PPM_OK) {
            const mlx_chip_t * chip_info = NULL;
            retval = ppmbtl_enterProgrammingMode(broadcast, bitrate, pattern_time, &chip_info);

            if ((retval == PPM_OK) && (chip_info != NULL)) {
                retval = ppmbtl_unlockMemories(chip_info, flash_keys);
            }

            if ((retval == PPM_OK) && (chip_info != NULL)) {
                if (memory == PPM_MEM_FLASH) {
                    if (action == PPM_ACT_PROGRAM) {
                        retval = ppmbtl_programFlashMemory(chip_info, broadcast, ihex);
                    } else if (action == PPM_ACT_VERIFY) {
                        retval = ppmbtl_verifyFlashMemory(chip_info, ihex);
                    }
                } else if (memory == PPM_MEM_FLASH_CS) {
                    if (chip_info->bootloaders.ppm_loader->flash_cs_programming_session) {
                        if (action == PPM_ACT_PROGRAM) {
                            retval = ppmbtl_programFlashCsMemory(chip_info, broadcast, ihex);
                        } else if (action == PPM_ACT_VERIFY) {
                            retval = ppmbtl_verifyFlashCsMemory(chip_info, ihex);
                        }
                    } else {
                        retval = PPM_FAIL_ACTION_NOT_SUPPORTED;
                    }
                } else if (memory == PPM_MEM_NVRAM) {
                    if (action == PPM_ACT_PROGRAM) {
                        retval = ppmbtl_programEepromMemory(chip_info, broadcast, ihex);
                    } else if (action == PPM_ACT_VERIFY) {
                        if (chip_info->bootloaders.ppm_loader->eeprom_verification_session) {
                            retval = ppmbtl_verifyEepromMemory(chip_info, ihex);
                        } else {
                            retval = PPM_FAIL_ACTION_NOT_SUPPORTED;
                        }
                    }
                }
            }

            (void)ppmbtl_exitProgrammingMode(chip_info, broadcast);

            if (!manpow) {
                ppmbtl_chipPower(false);
            }
        }
    } else {
        retval = PPM_FAIL_INV_HEX_FILE;
    }

    return retval;
}

void __attribute__((weak)) ppmbtl_chipPower(bool enable) {
    (void)enable;
}

bool __attribute__((weak)) ppmbtl_chipPowered(void) {
    return false;
}

int32_t __attribute__((weak)) ppmbtl_getVSupply(void) {
    return -1;
}

int32_t __attribute__((weak)) ppmbtl_getVChip(void) {
    return -1;
}
