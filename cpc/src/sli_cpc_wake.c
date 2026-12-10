/***************************************************************************/ /**
 * @file sli_cpc_wake.c
 * @brief CPC Wake Up implementation.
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

#include "sl_assert.h"

#include "sli_cpc.h"
#include "sli_cpc_assert.h"
#include "sli_cpc_atomic.h"
#include "sli_cpc_bus.h"
#include "sli_cpc_dispatcher.h"
#include "sli_cpc_panic.h"
#include "sli_cpc_pin.h"
#include "sli_cpc_timer.h"
#include "sli_cpc_wake.h"

/******************************************************************************/
/*                              Local functions                               */
/******************************************************************************/

#if defined(SL_CATALOG_CPC_NG_PM_RUNTIME_PRESENT)
// Must match sli_cpc_dispatcher_fnct_t (opaque mutable context for the callback).
static void wake_dispatcher_fnct(void *context)
{
  sli_cpc_pm_runtime_t *wake = context;
  sl_cpc_bus_t *bus = container_of(wake, sl_cpc_bus_t, pm_runtime);
  sl_status_t status;
  bool wake_val;

  status = sli_cpc_pin_get_input(&wake->pin, &wake_val);
  if (status != SL_STATUS_OK) {
    SLI_CPC_PANIC("Failed to read wake GPIO, status=0x%lx", (unsigned long)status);
  }

  // The wake-in line is active low. A low pin takes a PM reference if one is
  // not already held. A high pin releases it.
  if (!wake_val && !wake->active) {
    sli_cpc_bus_pm_runtime_get(bus);
    wake->active = true;
  } else if (wake_val && wake->active) {
    sli_cpc_bus_pm_runtime_put(bus);
    wake->active = false;
  }

  if (wake_val || wake->response != SL_CPC_WAKE_IN_RESPONSE_AWAKE) {
    return;
  }

  if (bus->ctrl.ep.bus == NULL) {
    SLI_CPC_PANIC("Failed to send wake ACK, no ep found");
  }

  sli_cpc_ep_send_wake_ack(&bus->ctrl.ep);
}

void sli_cpc_wake_notify_awake(void *context)
{
  sli_cpc_pm_runtime_t *wake = context;

  sli_cpc_dispatcher_push(&wake->dispatcher_handle, wake_dispatcher_fnct, wake);
}
#endif

#if defined(SL_CATALOG_CPC_NG_SLEEPY_REMOTE_PRESENT)
/// Timeout between the assert of the wake pin and the wake confirmation message.
/// If the wake confirmation is not received in that window, wake pin is
/// deasserted and reasserted, to give another chance to the sleepy remote to
/// wake up and send the wake confirmation message.
#define SLI_CPC_WAKE_CONFIRM_TIMEOUT_MS 1000u

/***************************************************************************/ /**
  * True when this wake-out mode arms @ref sli_cpc_sleepy_remote_t::timer.
  *
  * DELAY uses it as the fixed wait before transmit. CONFIRM always uses it for
  * the fixed AWAKE recovery timeout.
  ******************************************************************************/
static bool sleepy_remote_uses_timer(const sli_cpc_sleepy_remote_t *wake)
{
  if (wake->mode == SL_CPC_WAKE_OUT_MODE_CONFIRM) {
    return true;
  }

  return wake->mode == SL_CPC_WAKE_OUT_MODE_DELAY && wake->delay_us != 0;
}

/***************************************************************************/ /**
  * Tell whether a received frame is the sleepy remote's wake acknowledge.
  *
  * Wake frames are identified solely by the dedicated WAKE control bit.
  ******************************************************************************/
static bool is_wake_ack_frame(const sli_cpc_hdr_t *hdr)
{
  return sli_cpc_header_is_wake(hdr);
}

/***************************************************************************/ /**
  * Fixed-delay wake-out timer expiry.
  *
  * Must match sli_cpc_timer_callback_t declaration.
  ******************************************************************************/
static void wake_delay_timeout_callback(sli_cpc_timer_t *timer, void *data)
{
  sl_cpc_bus_t *bus = data;
  sli_cpc_sleepy_remote_t *wake = &bus->sleepy_remote;

  (void)timer;

  SLI_CPC_ASSERT(wake->state == SLI_CPC_SLEEPY_REMOTE_STATE_WAITING_ACK);

  wake->state = SLI_CPC_SLEEPY_REMOTE_STATE_AWAKE;
  sli_cpc_bus_signal_event(bus);
}

/***************************************************************************/ /**
  * CONFIRM AWAKE recovery expiry: deassert the wake pin and wake the main task.
  *
  * A missed AWAKE (peer not ready, CRC drop, etc.) leaves the pin stuck low
  * with no further falling edge. Drop to @ref SLI_CPC_SLEEPY_REMOTE_STATE_SLEEP_ALLOWED
  * so the next @ref sli_cpc_sleepy_remote_wake from the main task reasserts and
  * produces a new falling edge. The gap between deassert and reassert is the
  * natural scheduling latency of that task.
  *
  * Must match sli_cpc_timer_callback_t declaration.
  ******************************************************************************/
static void wake_confirm_timeout_callback(sli_cpc_timer_t *timer, void *data)
{
  sl_cpc_bus_t *bus = data;
  sli_cpc_sleepy_remote_t *wake = &bus->sleepy_remote;
  sl_status_t status;

  (void)timer;

  SLI_CPC_ASSERT(wake->state == SLI_CPC_SLEEPY_REMOTE_STATE_WAITING_ACK);

  status = sli_cpc_pin_set(&wake->pin);
  if (status != SL_STATUS_OK) {
    SLI_CPC_PANIC("Failed to de-assert wake GPIO, status=0x%lx", (unsigned long)status);
  }

  wake->state = SLI_CPC_SLEEPY_REMOTE_STATE_SLEEP_ALLOWED;
  sli_cpc_bus_signal_event(bus);
}

/***************************************************************************/ /**
  * Arm the CONFIRM AWAKE recovery timer.
  ******************************************************************************/
static void start_confirm_timeout(sl_cpc_bus_t *bus)
{
  sli_cpc_sleepy_remote_t *wake = &bus->sleepy_remote;
  sl_status_t status;

  status
    = sli_cpc_timer_start_timer_ms(&wake->timer, SLI_CPC_WAKE_CONFIRM_TIMEOUT_MS, wake_confirm_timeout_callback, bus);
  if (status != SL_STATUS_OK) {
    SLI_CPC_PANIC("Failed to start wake confirm timer, status=0x%lx", (unsigned long)status);
  }
}

#endif

/******************************************************************************/
/*                             External functions                             */
/******************************************************************************/

#if defined(SL_CATALOG_CPC_NG_PM_RUNTIME_PRESENT)
sl_status_t sli_cpc_wake_from_gpio_init(sli_cpc_pm_runtime_t *wake)
{
  sl_cpc_bus_t *bus = container_of(wake, sl_cpc_bus_t, pm_runtime);
  sl_status_t status;

  sli_cpc_dispatcher_init_handle(&wake->dispatcher_handle, bus);
  sli_cpc_dispatcher_set_pre(&wake->dispatcher_handle);

  wake->active = false;
  wake->ref_cnt = 0;

  status = sli_cpc_pin_configure(&wake->pin, SLI_CPC_PIN_MODE_INPUT_PULL_UP, true);
  if (status != SL_STATUS_OK) {
    goto disable_pin;
  }

  status = sli_cpc_pin_configure_interrupt(&wake->pin, sli_cpc_wake_notify_awake, wake);
  if (status != SL_STATUS_OK) {
    goto disable_pin;
  }

  return SL_STATUS_OK;

disable_pin:
  (void)sli_cpc_pin_configure(&wake->pin, SLI_CPC_PIN_MODE_DISABLED, false);

  return status;
}

void sli_cpc_wake_from_gpio_deinit(sli_cpc_pm_runtime_t *wake)
{
  sl_cpc_bus_t *bus = container_of(wake, sl_cpc_bus_t, pm_runtime);
  MCU_DECLARE_IRQ_STATE;

  // Cancel outside the critical section. The interrupt teardown and the PM
  // release stay together so a late edge cannot take a new reference.
  sli_cpc_dispatcher_cancel(&wake->dispatcher_handle);

  MCU_ENTER_ATOMIC();
  sli_cpc_pin_disable_interrupt(&wake->pin);
  if (wake->active) {
    sli_cpc_bus_pm_runtime_put(bus);
    wake->active = false;
  }
  MCU_EXIT_ATOMIC();

  (void)sli_cpc_pin_configure(&wake->pin, SLI_CPC_PIN_MODE_DISABLED, false);
}
#endif

#if defined(SL_CATALOG_CPC_NG_SLEEPY_REMOTE_PRESENT)
sl_status_t sli_cpc_sleepy_remote_init(sli_cpc_sleepy_remote_t *wake)
{
  sl_status_t status;

  wake->state = SLI_CPC_SLEEPY_REMOTE_STATE_SLEEP_ALLOWED;

  if (sleepy_remote_uses_timer(wake)) {
    status = sli_cpc_timer_init(&wake->timer);
    if (status != SL_STATUS_OK) {
      return status;
    }
  }

  // Configure deasserted so enabling the pin cannot glitch the line.
  status = sli_cpc_pin_configure(&wake->pin, SLI_CPC_PIN_MODE_OUTPUT, true);
  if (status != SL_STATUS_OK) {
    (void)sli_cpc_pin_configure(&wake->pin, SLI_CPC_PIN_MODE_DISABLED, false);
    return status;
  }

  return SL_STATUS_OK;
}

void sli_cpc_sleepy_remote_deinit(sli_cpc_sleepy_remote_t *wake)
{
  if (sleepy_remote_uses_timer(wake)) {
    sli_cpc_timer_stop(&wake->timer);
  }

  wake->state = SLI_CPC_SLEEPY_REMOTE_STATE_SLEEP_ALLOWED;
  (void)sli_cpc_pin_configure(&wake->pin, SLI_CPC_PIN_MODE_DISABLED, false);
}
#endif

#if defined(SL_CATALOG_CPC_NG_SLEEPY_REMOTE_PRESENT)
sl_status_t sli_cpc_sleepy_remote_wake(sl_cpc_bus_t *bus)
{
  sli_cpc_sleepy_remote_t *wake;
  sl_status_t status;

  SLI_CPC_ASSERT(bus != NULL);

  wake = &bus->sleepy_remote;

  if (wake->mode == SL_CPC_WAKE_OUT_DISABLED) {
    return SL_STATUS_OK;
  }

  if (wake->state != SLI_CPC_SLEEPY_REMOTE_STATE_SLEEP_ALLOWED) {
    goto check_sleep_state;
  }

  status = sli_cpc_pin_clear(&wake->pin);
  if (status != SL_STATUS_OK) {
    // Nothing can be transmitted as long as the sleepy remote is not woken up.
    SLI_CPC_PANIC("Failed to assert wake GPIO, status=0x%lx", (unsigned long)status);
  }

  if (wake->mode == SL_CPC_WAKE_OUT_MODE_DELAY && wake->delay_us == 0) {
    // Zero delay means transmit immediately after asserting the pin.
    wake->state = SLI_CPC_SLEEPY_REMOTE_STATE_AWAKE;
  } else if (wake->mode == SL_CPC_WAKE_OUT_MODE_DELAY) {
    // Enter WAITING_ACK before arming the delay timer so preemption cannot observe
    // SLEEP_ALLOWED and drop the only timeout.
    wake->state = SLI_CPC_SLEEPY_REMOTE_STATE_WAITING_ACK;

    status = sli_cpc_timer_start_timer_us(&wake->timer, wake->delay_us, wake_delay_timeout_callback, bus);
    if (status != SL_STATUS_OK) {
      SLI_CPC_PANIC("Failed to start wake delay timer, status=0x%lx", (unsigned long)status);
    }
  } else {
    // CONFIRM: wait for peer AWAKE acknowledgment before transmitting.
    wake->state = SLI_CPC_SLEEPY_REMOTE_STATE_WAITING_ACK;
    start_confirm_timeout(bus);
  }

check_sleep_state:
  if (wake->state != SLI_CPC_SLEEPY_REMOTE_STATE_AWAKE) {
    return SL_STATUS_NOT_READY;
  }

  return SL_STATUS_OK;
}

void sli_cpc_sleepy_remote_allow_sleep(sl_cpc_bus_t *bus)
{
  sli_cpc_sleepy_remote_t *wake = &bus->sleepy_remote;
  sl_status_t status;

  SLI_CPC_ASSERT(wake->mode != SL_CPC_WAKE_OUT_DISABLED);
  SLI_CPC_ASSERT(wake->state == SLI_CPC_SLEEPY_REMOTE_STATE_AWAKE);

  status = sli_cpc_pin_set(&wake->pin);
  if (status != SL_STATUS_OK) {
    // The peer would remain awake forever, defeating the whole mechanism.
    SLI_CPC_PANIC("Failed to de-assert wake GPIO, status=0x%lx", (unsigned long)status);
  }

  wake->state = SLI_CPC_SLEEPY_REMOTE_STATE_SLEEP_ALLOWED;
}

void sli_cpc_sleepy_remote_rx_ack(sl_cpc_bus_t *bus, const sli_cpc_hdr_t *hdr)
{
  sli_cpc_sleepy_remote_t *wake = &bus->sleepy_remote;
  MCU_DECLARE_IRQ_STATE;

  if (wake->mode != SL_CPC_WAKE_OUT_MODE_CONFIRM || !is_wake_ack_frame(hdr)) {
    return;
  }

  // Serialize confirmation with the timer ISR, which releases the wake pin.
  MCU_ENTER_ATOMIC();
  if (wake->state != SLI_CPC_SLEEPY_REMOTE_STATE_WAITING_ACK) {
    // A frame received while sleep is allowed was sent by a sleepy remote that woke up
    // on its own. It may go back to sleep right after, so it cannot be
    // considered awake.
    MCU_EXIT_ATOMIC();
    return;
  }

  sli_cpc_timer_stop(&wake->timer);

  wake->state = SLI_CPC_SLEEPY_REMOTE_STATE_AWAKE;
  MCU_EXIT_ATOMIC();
  sli_cpc_bus_signal_event(bus);
}
#endif
