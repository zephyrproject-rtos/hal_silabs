/***************************************************************************/ /**
 * @file sli_cpc_bus.c
 * @brief CPC Bus implementation.
 *******************************************************************************
 * # License
 * <b>Copyright 2024 Silicon Laboratories Inc. www.silabs.com</b>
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

#if defined(SL_COMPONENT_CATALOG_PRESENT)
#include "sl_component_catalog.h"
#endif
#include "sl_status.h"

#include "sli_cpc_assert.h"
#include "sli_cpc_bus.h"
#include "sli_cpc_control.h"
#include "sli_cpc_debug.h"
#include "sli_cpc_frame_list.h"
#include "sli_cpc_panic.h"

#include "sli_cpc_port_pm.h"

#if defined(SL_CATALOG_CPC_NG_WAKE_PRESENT)
#include "sli_cpc_wake.h"
#endif

#if defined(SL_CPC_KERNEL_PRESENT)
static void cpc_task(void *arg)
{
  sl_cpc_bus_t *bus = (sl_cpc_bus_t *)arg;

  while (true) {
    osSemaphoreAcquire(bus->kernel.event_signal, osWaitForever);
    sli_cpc_bus_process_action(bus);
  }
}

/***************************************************************************/ /**
 * Allocate kernel-related resources for a CPC bus.
 *
 * @param[in] bus  CPC bus.
 *
 * @retval  SL_STATUS_OK    Resources allocated successfully.
 * @retval  Other sl_status_t if error occurred.
 ******************************************************************************/
static sl_status_t init_kernel(sl_cpc_bus_t *bus, const sl_cpc_bus_config_t *cfg)
{
  struct sl_cpc_bus_kernel *kernel = &bus->kernel;
  sl_status_t status = SL_STATUS_OK;

  if ((cfg->task_stack_ptr == NULL) || (cfg->task_stack_len == 0U)) {
    return SL_STATUS_INVALID_PARAMETER;
  }

  const osMutexAttr_t ep_list_mutex_attr = {
    .attr_bits = osMutexRecursive | osMutexPrioInherit,
    .name = "CPC Endpoints List Lock",
#if defined(SL_CATALOG_CMSIS_OS_COMMON_PRESENT)
    .cb_mem = &kernel->eps_list_mutex_cb[0],
    .cb_size = sizeof(kernel->eps_list_mutex_cb),
#else
    .cb_mem = NULL,
    .cb_size = 0U,
#endif // SL_CATALOG_CMSIS_OS_COMMON_PRESENT
  };

  const osMutexAttr_t transmit_queue_mutex_attr = {
    .attr_bits = osMutexRecursive | osMutexPrioInherit,
    .name = "CPC Transmit Queue Lock",
#if defined(SL_CATALOG_CMSIS_OS_COMMON_PRESENT)
    .cb_mem = &kernel->transmit_queue_mutex_cb[0],
    .cb_size = sizeof(kernel->transmit_queue_mutex_cb),
#else
    .cb_mem = NULL,
    .cb_size = 0U,
#endif // SL_CATALOG_CMSIS_OS_COMMON_PRESENT
  };

  const osSemaphoreAttr_t event_signal_semaphore_attr = {
#if defined(SL_CATALOG_CMSIS_OS_COMMON_PRESENT)
    .cb_mem = &kernel->event_signal_semaphore_cb[0],
    .cb_size = sizeof(kernel->event_signal_semaphore_cb),
#else
    .cb_mem = NULL,
    .cb_size = 0U,
#endif // SL_CATALOG_CMSIS_OS_COMMON_PRESENT
  };

  const osThreadAttr_t task_attr = {
    .name = "CPC Bus",
    .priority = cfg->task_priority,
    .stack_mem = cfg->task_stack_ptr,
    .stack_size = cfg->task_stack_len,
#if defined(SL_CATALOG_CMSIS_OS_COMMON_PRESENT)
    .cb_mem = &kernel->thread_cb[0],
    .cb_size = sizeof(kernel->thread_cb),
#else
    .cb_mem = NULL,
    .cb_size = 0U,
#endif // SL_CATALOG_CMSIS_OS_COMMON_PRESENT
  };

  kernel->ep_list_lock = osMutexNew(&ep_list_mutex_attr);
  if (kernel->ep_list_lock == 0) {
    status = SL_STATUS_ALLOCATION_FAILED;
    goto exit;
  }

  kernel->transmit_queue_lock = osMutexNew(&transmit_queue_mutex_attr);
  if (kernel->transmit_queue_lock == 0) {
    status = SL_STATUS_ALLOCATION_FAILED;
    goto free_list_lock;
  }

  kernel->event_signal = osSemaphoreNew(1, 0u, &event_signal_semaphore_attr);
  if (kernel->event_signal == 0) {
    status = SL_STATUS_ALLOCATION_FAILED;
    goto free_transmit_queue_lock;
  }

  kernel->thread_id = osThreadNew(&cpc_task, bus, &task_attr);
  if (kernel->thread_id == NULL) {
    status = SL_STATUS_ALLOCATION_FAILED;
    goto free_event_signal;
  }

  goto exit;

free_event_signal:
  osSemaphoreDelete(kernel->event_signal);

free_transmit_queue_lock:
  osMutexDelete(kernel->transmit_queue_lock);

free_list_lock:
  osMutexDelete(kernel->ep_list_lock);

exit:
  return status;
}

/***************************************************************************/ /**
 * Free kernel-related resources for a CPC bus.
 ******************************************************************************/
static void deinit_kernel(const sl_cpc_bus_t *bus)
{
  const struct sl_cpc_bus_kernel *kernel = &bus->kernel;
  osThreadTerminate(kernel->thread_id);
  osSemaphoreDelete(kernel->event_signal);
  osMutexDelete(kernel->transmit_queue_lock);
  osMutexDelete(kernel->ep_list_lock);
}
#endif // SL_CPC_KERNEL_PRESENT

/***************************************************************************/ /**
 * Acquire / release the wake source the bus needs to receive bus traffic.
 * When the CPC wake component is present we hand off to it; otherwise we hold
 * an EM1 requirement so the device doesn't drop into deep sleep.
 ******************************************************************************/
static sl_status_t init_wake(sl_cpc_bus_t *bus, const sl_cpc_bus_config_t *cfg)
{
  sl_status_t status;

#if defined(SL_CATALOG_CPC_NG_SLEEPY_REMOTE_PRESENT)
  bus->sleepy_remote.mode = cfg->wake_out_mode;
  bus->sleepy_remote.pin.config = cfg->wake_out_pin;
  bus->sleepy_remote.delay_us = cfg->wake_out_delay_us;

  if (cfg->wake_out_mode != SL_CPC_WAKE_OUT_DISABLED) {
    status = sli_cpc_sleepy_remote_init(&bus->sleepy_remote);
    if (status != SL_STATUS_OK) {
      return status;
    }
  }
#endif

  status = sli_cpc_bus_pm_runtime_init(bus, cfg);
  if (status != SL_STATUS_OK) {
#if defined(SL_CATALOG_CPC_NG_SLEEPY_REMOTE_PRESENT)
    if (cfg->wake_out_mode != SL_CPC_WAKE_OUT_DISABLED) {
      sli_cpc_sleepy_remote_deinit(&bus->sleepy_remote);
    }
#endif

    return status;
  }

  return SL_STATUS_OK;
}

static void deinit_wake(sl_cpc_bus_t *bus)
{
#if !defined(SL_CATALOG_CPC_NG_SLEEPY_REMOTE_PRESENT) && !defined(SL_CATALOG_CPC_NG_PM_RUNTIME_PRESENT)
  (void)bus;
#endif

#if defined(SL_CATALOG_CPC_NG_SLEEPY_REMOTE_PRESENT)
  if (bus->sleepy_remote.mode != SL_CPC_WAKE_OUT_DISABLED) {
    sli_cpc_sleepy_remote_deinit(&bus->sleepy_remote);
  }
#endif

  sli_cpc_bus_pm_runtime_deinit(bus);
}

/***************************************************************************/ /**
 * Early init allocation, set up software variables and enable driver's hardware.
 ******************************************************************************/
static sl_status_t init_early(sl_cpc_bus_t *bus, const sl_cpc_bus_config_t *cfg)
{
  sl_status_t status;

  SLI_CPC_DEBUG_CORE_INIT(bus);

  // Initialize per-bus frame memory pools
  status = sli_cpc_frame_mempool_init(bus, cfg->rx_frame_pool_count, cfg->tx_frame_pool_count);
  if (status != SL_STATUS_OK) {
    return status;
  }

  // Prepare endpoint lists
  sl_slist_init(&bus->eps);
  sl_slist_init(&bus->closed_eps);

  // Prepare dispatcher list
  sl_slist_init(&bus->dispatcher.process_queue);
  sl_slist_init(&bus->dispatcher.pre_process_queue);

  // Prepare frame lists
  bus->tx_inflight_frame_count = 0;
  sli_cpc_frame_list_init(&bus->transmit_queue);
  sli_cpc_frame_list_init(&bus->transmit_completed_list);
  sli_cpc_frame_list_init(&bus->write_complete_callback_list);
  sli_cpc_frame_list_init(&bus->expired_retransmit_list);

  bus->dispatcher.post_process_event_counter = 0;
  bus->dispatcher.pre_process_event_counter = 0;

  sli_cpc_dispatcher_init_handle(&bus->callback_dispatcher_handle, bus);
  sli_cpc_dispatcher_init_handle(&bus->retransmit_dispatcher_handle, bus);

  status = init_wake(bus, cfg);
  if (status != SL_STATUS_OK) {
    goto deinit_mempool;
  }

  return SL_STATUS_OK;

deinit_mempool:
  sli_cpc_frame_mempool_deinit(bus);

  return status;
}

/***************************************************************************/ /**
 * Free resource reserved in init_early().
 ******************************************************************************/
static void deinit_early(sl_cpc_bus_t *bus)
{
  // drivers don't implement a hw_deinit operation, so skip that.

  sli_cpc_dispatcher_cancel(&bus->callback_dispatcher_handle);
  sli_cpc_dispatcher_cancel(&bus->retransmit_dispatcher_handle);

  deinit_wake(bus);

  // lists don't have a deinit function

  sli_cpc_frame_mempool_deinit(bus);
}

/***************************************************************************/ /**
 * Late initialization, finish initializing the driver and the system EP.
 ******************************************************************************/
static sl_status_t init_late(sl_cpc_bus_t *bus)
{
  if (bus->drv_ops->init) {
    return bus->drv_ops->init(bus);
  }

  return SL_STATUS_OK;
}

/***************************************************************************/ /**
 * Free resource reserved in init_late().
 ******************************************************************************/
static void deinit_late(sl_cpc_bus_t *bus)
{
  if (bus->drv_ops->deinit) {
    bus->drv_ops->deinit(bus);
  }
}

/***************************************************************************/ /**
 * Initialize an bus.
 ******************************************************************************/
sl_status_t sli_cpc_bus_init(sl_cpc_bus_t *bus, const sl_cpc_bus_config_t *cfg, const sli_cpc_drv_ops_t *drv_ops)
{
  sl_status_t status;

  SLI_CPC_ASSERT(bus != NULL);
  SLI_CPC_ASSERT(cfg != NULL);
  SLI_CPC_ASSERT(drv_ops != NULL);

  memset(bus, 0, sizeof(*bus));

  if (cfg->is_secondary) {
#if defined(SL_CATALOG_CPC_NG_SECONDARY_PRESENT)
    bus->ctrl.ops = &sli_cpc_control_secondary_ops;
#else
    return SL_STATUS_NOT_SUPPORTED;
#endif
  } else {
#if defined(SL_CATALOG_CPC_NG_PRIMARY_PRESENT)
    bus->ctrl.ops = &sli_cpc_control_primary_ops;
#else
    return SL_STATUS_NOT_SUPPORTED;
#endif
  }

  bus->drv_ops = drv_ops;

#if defined(SL_CPC_KERNEL_PRESENT)
  status = init_kernel(bus, cfg);
  if (status != SL_STATUS_OK) {
    goto exit;
  }
#endif

  status = init_early(bus, cfg);
  if (status != SL_STATUS_OK) {
    goto kernel_deinit;
  }

  status = init_late(bus);
  if (status != SL_STATUS_OK) {
    goto early_deinit;
  }

  return SL_STATUS_OK;

early_deinit:
  deinit_early(bus);
kernel_deinit:
#if defined(SL_CPC_KERNEL_PRESENT)
  deinit_kernel(bus);
exit:
#endif
  return status;
}

/***************************************************************************/ /**
 * Deinitialize an bus.
 ******************************************************************************/
void sli_cpc_bus_deinit(sl_cpc_bus_t *bus)
{
  deinit_late(bus);
  deinit_early(bus);
#if defined(SL_CPC_KERNEL_PRESENT)
  deinit_kernel(bus);
#endif
}

/***************************************************************************/ /**
 * Initialize runtime PM for the bus (device wake path).
 ******************************************************************************/
sl_status_t sli_cpc_bus_pm_runtime_init(sl_cpc_bus_t *bus, const sl_cpc_bus_config_t *cfg)
{
  sl_status_t status = SL_STATUS_OK;
  bool configured = false;

#if defined(SL_CATALOG_CPC_NG_PM_RUNTIME_PRESENT)
  bus->pm_runtime.mode = cfg->power_mode;
  bus->pm_runtime.pin.config = cfg->wake_in_pin;
  bus->pm_runtime.response = cfg->wake_in_response;

  if (cfg->power_mode == SL_CPC_POWER_MODE_WAKE_FROM_GPIO) {
    status = sli_cpc_wake_from_gpio_init(&bus->pm_runtime);
    configured = true;
  } else if (cfg->power_mode == SL_CPC_POWER_MODE_ALWAYS_ON && bus->drv_ops->pm_runtime_resume != NULL) {
    status = bus->drv_ops->pm_runtime_resume(bus);
    if (status == SL_STATUS_OK) {
      configured = true;
    }
  }
#else
  (void)bus;
  (void)cfg;
#endif

  if (!configured) {
    // No device wake path; keep the core out of deep sleep.
    sli_cpc_port_pm_runtime_get(bus);
  }

  return status;
}

/***************************************************************************/ /**
 * Deinitialize runtime PM for the bus.
 ******************************************************************************/
void sli_cpc_bus_pm_runtime_deinit(sl_cpc_bus_t *bus)
{
  bool configured = false;

#if defined(SL_CATALOG_CPC_NG_PM_RUNTIME_PRESENT)
  if (bus->pm_runtime.mode == SL_CPC_POWER_MODE_WAKE_FROM_GPIO) {
    sli_cpc_wake_from_gpio_deinit(&bus->pm_runtime);
    configured = true;
  } else if (bus->pm_runtime.mode == SL_CPC_POWER_MODE_ALWAYS_ON && bus->drv_ops->pm_runtime_suspend != NULL) {
    bus->drv_ops->pm_runtime_suspend(bus);
    configured = true;
  }
#else
  (void)bus;
#endif

  if (!configured) {
    sli_cpc_port_pm_runtime_put(bus);
  }
}

/***************************************************************************/ /**
 * Acquire a runtime PM reference on the bus driver.
 ******************************************************************************/
void sli_cpc_bus_pm_runtime_get(sl_cpc_bus_t *bus)
{
  SLI_CPC_ASSERT(bus != NULL);

#if defined(SL_CATALOG_CPC_NG_PM_RUNTIME_PRESENT)
  if (bus->pm_runtime.mode != SL_CPC_POWER_MODE_WAKE_FROM_GPIO) {
    return;
  }

  bus->pm_runtime.ref_cnt++;
  if (bus->pm_runtime.ref_cnt > 1) {
    return;
  }

  if (bus->drv_ops->pm_runtime_resume != NULL) {
    sl_status_t status;

    status = bus->drv_ops->pm_runtime_resume(bus);
    if (status != SL_STATUS_OK) {
      SLI_CPC_PANIC("Failed to pm runtime resume driver, status 0x%lx", (unsigned long)status);
      bus->pm_runtime.ref_cnt--;
    }
  } else {
    sli_cpc_port_pm_runtime_get(bus);
  }
#else
  (void)bus;
#endif
}

/***************************************************************************/ /**
 * Release a runtime PM reference on the bus driver.
 ******************************************************************************/
void sli_cpc_bus_pm_runtime_put(sl_cpc_bus_t *bus)
{
  SLI_CPC_ASSERT(bus != NULL);

#if defined(SL_CATALOG_CPC_NG_PM_RUNTIME_PRESENT)
  if (bus->pm_runtime.mode != SL_CPC_POWER_MODE_WAKE_FROM_GPIO) {
    return;
  }

  SLI_CPC_ASSERT(bus->pm_runtime.ref_cnt > 0);

  bus->pm_runtime.ref_cnt--;
  if (bus->pm_runtime.ref_cnt > 0) {
    return;
  }

  if (bus->drv_ops->pm_runtime_suspend != NULL) {
    bus->drv_ops->pm_runtime_suspend(bus);
  } else {
    sli_cpc_port_pm_runtime_put(bus);
  }
#else
  (void)bus;
#endif
}

/***************************************************************************/ /**
 * Start bus.
 ******************************************************************************/
sl_status_t sl_cpc_bus_start(sl_cpc_bus_t *bus)
{
  sl_status_t status;

  SLI_CPC_ASSERT(bus);
  SLI_CPC_ASSERT(bus->ctrl.ops);

  status = bus->drv_ops->start_rx(bus);
  if (status != SL_STATUS_OK) {
    return status;
  }

  return bus->ctrl.ops->init(&bus->ctrl);
}

/***************************************************************************/ /**
 * Endpoint list sorting function
 ******************************************************************************/
static bool sort_eps(sl_slist_node_t *item_l, sl_slist_node_t *item_r)
{
  const sl_cpc_ep_t *ep_left = SL_SLIST_ENTRY(item_l, sl_cpc_ep_t, node);
  const sl_cpc_ep_t *ep_right = SL_SLIST_ENTRY(item_r, sl_cpc_ep_t, node);

  return ep_left->id < ep_right->id;
}

/***************************************************************************/ /**
 * Check if endpoint ID is already in use for specified bus.
 ******************************************************************************/
sl_cpc_ep_t *sli_cpc_bus_find_ep_from_id(const sl_cpc_bus_t *bus, uint16_t id)
{
  sl_cpc_ep_t *ep;

  SL_SLIST_FOR_EACH_ENTRY(bus->eps, ep, sl_cpc_ep_t, node)
  {
    if (ep->id == id) {
      return ep;
    }
  }

  return NULL;
}

/***************************************************************************/ /**
 * Add endpoint to active endpoints list
 ******************************************************************************/
void sli_cpc_bus_add_ep(sl_cpc_bus_t *bus, sl_cpc_ep_t *ep)
{
  sl_slist_push(&bus->eps, &ep->node);
  sl_slist_sort(&bus->eps, sort_eps);
}

/***************************************************************************/ /**
 * Remove endpoint from active endpoints list
 ******************************************************************************/
void sli_cpc_bus_remove_ep(sl_cpc_bus_t *bus, sl_cpc_ep_t *ep)
{
  sl_slist_remove(&bus->eps, &ep->node);
}
