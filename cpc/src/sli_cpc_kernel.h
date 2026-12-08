/***************************************************************************/ /**
 * @file
 * @brief CPC kernel abstraction: mutexes, semaphores and the bus thread.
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

#ifndef SLI_CPC_KERNEL_H
#define SLI_CPC_KERNEL_H

#include <stdint.h>

#include "sl_status.h"
#include "sli_cpc_kernel_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************************/ /**
 * @addtogroup cpc CPC
 * @{
 ******************************************************************************/

// The port provides sli_cpc_kernel_types.h with the storage of the three
// objects below: sli_cpc_mutex_t, sli_cpc_sem_t and sli_cpc_thread_t. The core
// embeds them in its own structures, the port never allocates anything.

/***************************************************************************/ /**
 * Initialize a recursive mutex with priority inheritance.
 *
 * @param[in] mutex  Mutex to initialize.
 * @param[in] name   Name, for debugging purposes.
 *
 * @retval  SL_STATUS_OK  The mutex is ready.
 * @retval  Other sl_status_t if the kernel refused it.
 ******************************************************************************/
sl_status_t sli_cpc_mutex_init(sli_cpc_mutex_t *mutex, const char *name);

/***************************************************************************/ /**
 * Release the resources of a mutex. The mutex must not be locked.
 ******************************************************************************/
void sli_cpc_mutex_deinit(sli_cpc_mutex_t *mutex);

/***************************************************************************/ /**
 * Lock a mutex, waiting forever. The owner may lock it again.
 *
 * @retval  SL_STATUS_OK  The mutex is locked.
 * @retval  Other sl_status_t on error, for instance when called from an
 *          interrupt.
 ******************************************************************************/
sl_status_t sli_cpc_mutex_lock(sli_cpc_mutex_t *mutex);

/***************************************************************************/ /**
 * Unlock a mutex locked by the current thread.
 *
 * @retval  SL_STATUS_OK  The mutex is unlocked, or still held by the current
 *          thread when it was locked several times.
 * @retval  Other sl_status_t when the current thread does not own it.
 ******************************************************************************/
sl_status_t sli_cpc_mutex_unlock(sli_cpc_mutex_t *mutex);

/***************************************************************************/ /**
 * Initialize a counting semaphore.
 *
 * @param[in] sem            Semaphore to initialize.
 * @param[in] max_count      Maximum count.
 * @param[in] initial_count  Initial count.
 *
 * @retval  SL_STATUS_OK  The semaphore is ready.
 * @retval  Other sl_status_t if the kernel refused it.
 ******************************************************************************/
sl_status_t sli_cpc_sem_init(sli_cpc_sem_t *sem, uint32_t max_count, uint32_t initial_count);

/***************************************************************************/ /**
 * Release the resources of a semaphore. No thread must wait on it.
 ******************************************************************************/
void sli_cpc_sem_deinit(sli_cpc_sem_t *sem);

/***************************************************************************/ /**
 * Increment a semaphore. May be called from an interrupt. Incrementing a
 * semaphore already at its maximum count is not an error.
 *
 * @retval  SL_STATUS_OK  The semaphore was incremented or was already at its
 *          maximum count.
 * @retval  Other sl_status_t on error.
 ******************************************************************************/
sl_status_t sli_cpc_sem_give(sli_cpc_sem_t *sem);

/***************************************************************************/ /**
 * Decrement a semaphore, waiting forever for it to become positive.
 *
 * @retval  SL_STATUS_OK  The semaphore was decremented.
 * @retval  Other sl_status_t on error, for instance when called from an
 *          interrupt.
 ******************************************************************************/
sl_status_t sli_cpc_sem_take(sli_cpc_sem_t *sem);

/***************************************************************************/ /**
 * Entry point of a CPC thread. It never returns.
 ******************************************************************************/
typedef void (*sli_cpc_thread_fn_t)(void *arg);

/***************************************************************************/ /**
 * Create and start a thread. The stack and the priority are chosen by the
 * port.
 *
 * @param[in] thread  Thread to create.
 * @param[in] fn      Entry point.
 * @param[in] arg     Argument passed to the entry point.
 * @param[in] name    Name, for debugging purposes.
 *
 * @retval  SL_STATUS_OK  The thread is running.
 * @retval  Other sl_status_t if the kernel refused it.
 ******************************************************************************/
sl_status_t sli_cpc_thread_create(sli_cpc_thread_t *thread, sli_cpc_thread_fn_t fn, void *arg,
                                  const char *name);

/***************************************************************************/ /**
 * Stop a thread and release its resources.
 ******************************************************************************/
void sli_cpc_thread_terminate(sli_cpc_thread_t *thread);

/** @} (end addtogroup cpc) */

#ifdef __cplusplus
}
#endif

#endif // SLI_CPC_KERNEL_H
