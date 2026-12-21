/**
 * @file
 * @brief PPM bootloader definitions.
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
 * @addtogroup lib_ppm_bootloader PPM Bootloader Library
 *
 * @details Definitions of the PPM bootloader module.
 *
 * @attention FOR DEMO PURPOSES ONLY!!
 * @{
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#include "intelhex.h"

#include "ppm_bootloader_err.h"
#include "ppm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize the PPM bootloader module */
void ppmbtl_init(void);

/** Enable the ppm interface
 *
 * @returns  error code representing the result of the action.
 */
esp_err_t ppmbtl_enable(void);

/** Disable the ppm interface
 *
 * @returns  error code representing the result of the action.
 */
esp_err_t ppmbtl_disable(void);

/** Detect which chip is connected and read its project specific info
 *
 * @param[in]  manpow  enable manual power cycling.
 * @param[out]  project_id  project ID of the connected chip.
 * @returns  error code representing the result of the action.
 */
ppm_err_t ppmbtl_readChipInfo(bool manpow, uint16_t *project_id);

/** Perform a full programming/verification action to the connected chip
 *
 * @param[in]  manpow  enable manual power cycling.
 * @param[in]  broadcast  enable broadcast mode during upload.
 * @param[in]  bitrate  bitrate to be used during bootloader operations.
 * @param[in]  flash_keys  flash protection keys for the chip (NULL or all 0's for chip default key).
 * @param[in]  memory  memory type to perform action on.
 * @param[in]  action  action type to perform.
 * @param[in]  ihex  intel hex container to perform action with.
 * @returns  error code representing the result of the action.
 */
ppm_err_t ppmbtl_doAction(bool manpow,
                          bool broadcast,
                          uint32_t bitrate,
                          const uint32_t flash_keys[4],
                          ppm_memory_t memory,
                          ppm_action_t action,
                          ihexContainer_t * ihex);

/** Library callout to en/disable the chip power
 *
 * @param[in]  enable  whether to enable the chip power.
 */
void ppmbtl_chipPower(bool enable);

/** Library callout to check whether the chip is powered
 *
 * @retval  true  chip is currently powered.
 * @retval  false  otherwise
 */
bool ppmbtl_chipPowered(void);

/** Library callout to get the input supply voltage level (voltage before power switch)
 *
 * @retval  input supply voltage level in mV
 */
int32_t ppmbtl_getVSupply(void);

/** Library callout to get the chip supply voltage level (voltage after power switch)
 *
 * @retval  chip supply voltage level in mV
 */
int32_t ppmbtl_getVChip(void);

/** @} */

#ifdef __cplusplus
}
#endif
