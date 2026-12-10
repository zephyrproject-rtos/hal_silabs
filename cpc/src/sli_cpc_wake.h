/***************************************************************************/ /**
 * @file sli_cpc_wake.h
 * @brief CPC Wake Up Definitions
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

#ifndef SLI_CPC_WAKE_H
#define SLI_CPC_WAKE_H

#include <stdbool.h>

#if defined(SL_COMPONENT_CATALOG_PRESENT)
#include "sl_component_catalog.h"
#endif
#include "sl_cpc_config.h"

#include "sl_status.h"

#include "sli_cpc_types.h"

#if defined(SL_CATALOG_CPC_NG_SLEEPY_REMOTE_PRESENT) || defined(SL_CATALOG_CPC_NG_PM_RUNTIME_PRESENT)
#include "sl_cpc_wake.h"
#include "sli_cpc_pin_types.h"
#endif

#if defined(SL_CATALOG_CPC_NG_SLEEPY_REMOTE_PRESENT)
#include "sli_cpc_hdr.h"
#include "sli_cpc_timer.h"
#endif

typedef struct sl_cpc_bus sl_cpc_bus_t;

#if defined(SL_CATALOG_CPC_NG_PM_RUNTIME_PRESENT)
typedef struct {
  sli_cpc_dispatcher_handle_t dispatcher_handle;
  sl_cpc_power_mode_t mode;
  sl_cpc_wake_in_response_t response;
  sli_cpc_pin_t pin;
  bool active;
  unsigned int ref_cnt;
} sli_cpc_pm_runtime_t;
#endif

#if defined(SL_CATALOG_CPC_NG_SLEEPY_REMOTE_PRESENT)
/**
 * @brief Sleepy-remote wake-out handshake state.
 *
 * This end drives the wake pin to keep the sleepy remote awake. It may only submit
 * frames to the driver once the sleepy remote has confirmed that it is awake.
 */
typedef enum sli_cpc_wake_state {
  /// Wake is de-asserted, the sleepy remote is allowed to sleep.
  SLI_CPC_SLEEPY_REMOTE_STATE_SLEEP_ALLOWED,

  /// Wake is asserted, waiting for the sleepy remote to signal that it is awake.
  SLI_CPC_SLEEPY_REMOTE_STATE_WAITING_ACK,

  /// Sleepy remote signaled that it is awake, frames can be submitted to the driver.
  SLI_CPC_SLEEPY_REMOTE_STATE_AWAKE,
} sli_cpc_sleepy_remote_state_t;

typedef struct {
  sl_cpc_wake_out_mode_t mode;
  sli_cpc_pin_t pin;
  sli_cpc_sleepy_remote_state_t state;
  sli_cpc_timer_t timer;
  uint32_t delay_us;
} sli_cpc_sleepy_remote_t;
#endif

#if defined(SL_CATALOG_CPC_NG_SLEEPY_REMOTE_PRESENT)
#define SLI_CPC_WAKE_ENABLED(bus) (bus->sleepy_remote.mode != SL_CPC_WAKE_OUT_DISABLED)
#else
#define SLI_CPC_WAKE_ENABLED(bus) (0)
#endif

#ifdef __cplusplus
extern "C" {
#endif

#if defined(SL_CATALOG_CPC_NG_PM_RUNTIME_PRESENT)
/***************************************************************************/ /**
 * Queue the wake-in handler. Registered as the wake-in pin callback.
 *
 * @p context is the @ref sli_cpc_pm_runtime_t registered at init.
 ******************************************************************************/
void sli_cpc_wake_notify_awake(void *context);

/***************************************************************************/ /**
 * Initialize the wake from GPIO functionality.
 *
 * @ref sli_cpc_pm_runtime_t::mode and @ref sli_cpc_pm_runtime_t::pin must
 * already be set on @p wake.
 *
 * @param[in] wake  Handle to initialize.
 *
 * @return SL_STATUS_OK if successful, otherwise an error code.
 ******************************************************************************/
sl_status_t sli_cpc_wake_from_gpio_init(sli_cpc_pm_runtime_t *wake);

/***************************************************************************/ /**
 * Deinitialize the wake from GPIO functionality.
 *
 * @param[in] Wake  Handle to deinitialize.
 *
 * @return SL_STATUS_OK if successful, otherwise an error code.
 ******************************************************************************/
void sli_cpc_wake_from_gpio_deinit(sli_cpc_pm_runtime_t *wake);
#endif

#if defined(SL_CATALOG_CPC_NG_SLEEPY_REMOTE_PRESENT)
/***************************************************************************/ /**
 * Initialize the wake up functionality.
 *
 * @ref sli_cpc_sleepy_remote_t::mode and @ref sli_cpc_sleepy_remote_t::pin must already
 * be set on @p wake.
 *
 * @param[in] wake  Wake up structure to initialize
 *
 * @return SL_STATUS_OK if successful, otherwise an error code.
 ******************************************************************************/
sl_status_t sli_cpc_sleepy_remote_init(sli_cpc_sleepy_remote_t *wake);

/***************************************************************************/ /**
 * Deinitialize the wake up functionality.
 *
 * @param[in] wake  Wake up structure to deinitialize.
 *
 * @return SL_STATUS_OK if successful, otherwise an error code.
 ******************************************************************************/
void sli_cpc_sleepy_remote_deinit(sli_cpc_sleepy_remote_t *wake);
#endif

/***************************************************************************/ /**
 * Request that the peer be awake before frames are submitted to the driver.
 *
 * When sleepy remote support is present and wake-out is enabled, asserts the wake
 * pin as needed and reports whether transmission may proceed. When the feature
 * is unavailable or wake-out is disabled, returns @ref SL_STATUS_OK.
 *
 * @param[in] bus  Bus handle whose sleepy remote should be awake.
 *
 * @return SL_STATUS_OK if frames can be submitted.
 * @return SL_STATUS_NOT_READY if the sleepy remote is still waking up.
 ******************************************************************************/
sl_status_t sli_cpc_sleepy_remote_wake(sl_cpc_bus_t *bus);

/***************************************************************************/ /**
 * De-assert the wake pin so the sleepy remote may sleep again.
 *
 * Must only be called once everything queued has been transmitted, as the
 * peer can go to sleep as soon as the pin is released.
 *
 * @param[in] bus  Bus handle whose wake-out pin should be released.
 ******************************************************************************/
void sli_cpc_sleepy_remote_allow_sleep(sl_cpc_bus_t *bus);

/***************************************************************************/ /**
 * Handle a sleepy-remote wake acknowledge received on RX.
 *
 * When sleepy remote support is present and wake-out is in confirm mode, a wake
 * acknowledge received while waiting marks the sleepy remote as awake and resumes
 * transmission. When the feature is unavailable or confirm mode is not used,
 * this is a no-op.
 *
 * @param[in] bus  Bus handle.
 * @param[in] hdr  Frame header.
 ******************************************************************************/
void sli_cpc_sleepy_remote_rx_ack(sl_cpc_bus_t *bus, const sli_cpc_hdr_t *hdr);

#ifdef __cplusplus
}
#endif

#endif // SLI_CPC_WAKE_H
