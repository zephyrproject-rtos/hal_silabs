/***************************************************************************/ /**
 * @file sli_cpc_pin.h
 * @brief CPC pin API.
 *
 * Ports provide sli_cpc_pin_types.h and implement these functions. Levels are
 * physical: high is set, low is clear.
 *******************************************************************************
 * # License
 * <b>Copyright 2026 Silicon Laboratories Inc. www.silabs.com</b>
 *******************************************************************************
 *
 * SPDX-License-Identifier: Zlib
 *
 * The licensor of this software is Silicon Laboratories Inc.
 *
 * This software is provided 'as-is', without any express or implied
 * warranty. In no event will the authors be held liable for any damages
 * arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any purpose,
 * including commercial applications, and to alter it and redistribute it
 * freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you must not
 *    claim that you wrote the original software. If you use this software
 *    in a product, an acknowledgment in the product documentation would be
 *    appreciated but is not required.
 * 2. Altered source versions must be plainly marked as such, and must not be
 *    misrepresented as being the original software.
 * 3. This notice may not be removed or altered from any source distribution.
 *
 ******************************************************************************/

#ifndef SLI_CPC_PIN_H
#define SLI_CPC_PIN_H

#include <stdbool.h>

#if defined(SL_COMPONENT_CATALOG_PRESENT)
#include "sl_component_catalog.h"
#endif
#include "sl_cpc_config.h"

#include "sl_status.h"

#include "sli_cpc_pin_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  /// Disconnect the pin. @p level is ignored.
  SLI_CPC_PIN_MODE_DISABLED,

  /// Input with pull-up. @p level is ignored.
  SLI_CPC_PIN_MODE_INPUT_PULL_UP,

  /// Push-pull output, initialized to @p level.
  SLI_CPC_PIN_MODE_OUTPUT,
} sli_cpc_pin_mode_t;

/***************************************************************************/ /**
 * Configure the pin mode.
 *
 * @param[in] pin    Pin to configure.
 * @param[in] mode   Requested mode.
 * @param[in] level  Initial output level when @p mode is @ref SLI_CPC_PIN_MODE_OUTPUT.
 *                   Ignored for the other modes. True is high.
 *
 * @return SL_STATUS_OK if successful, otherwise an error code.
 ******************************************************************************/
sl_status_t sli_cpc_pin_configure(const sli_cpc_pin_t *pin, sli_cpc_pin_mode_t mode, bool level);

/***************************************************************************/ /**
 * Arm a both-edges interrupt.
 *
 * The port calls @p callback with @p context from its own interrupt handler.
 *
 * @param[in] pin       Pin whose interrupt to arm.
 * @param[in] callback  Called on each edge.
 * @param[in] context   Passed to @p callback.
 *
 * @return SL_STATUS_OK if successful, otherwise an error code.
 ******************************************************************************/
sl_status_t sli_cpc_pin_configure_interrupt(sli_cpc_pin_t *pin, sli_cpc_pin_callback_t callback, void *context);

/***************************************************************************/ /**
 * Disarm the pin interrupt.
 ******************************************************************************/
void sli_cpc_pin_disable_interrupt(sli_cpc_pin_t *pin);

/***************************************************************************/ /**
 * Read the pin input level. True is high.
 ******************************************************************************/
sl_status_t sli_cpc_pin_get_input(const sli_cpc_pin_t *pin, bool *level);

/***************************************************************************/ /**
 * Drive the pin high.
 ******************************************************************************/
sl_status_t sli_cpc_pin_set(const sli_cpc_pin_t *pin);

/***************************************************************************/ /**
 * Drive the pin low.
 ******************************************************************************/
sl_status_t sli_cpc_pin_clear(const sli_cpc_pin_t *pin);

#ifdef __cplusplus
}
#endif

#endif // SLI_CPC_PIN_H
