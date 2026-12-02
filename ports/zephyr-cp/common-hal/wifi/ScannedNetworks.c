// This file is part of the CircuitPython project: https://circuitpython.org
//
// SPDX-FileCopyrightText: Copyright (c) 2019 Dan Halbert for Adafruit Industries
// SPDX-FileCopyrightText: Copyright (c) 2018 Artur Pacholec
// SPDX-FileCopyrightText: Copyright (c) 2017 Glenn Ruben Bakke
//
// SPDX-License-Identifier: MIT

#include <string.h>

#include "shared/runtime/interrupt_char.h"
#include "py/gc.h"
#include "py/objstr.h"
#include "py/runtime.h"
#include "shared-bindings/wifi/__init__.h"
#include "shared-bindings/wifi/Network.h"
#include "shared-bindings/wifi/Radio.h"
#include "shared-bindings/wifi/ScannedNetworks.h"
#include "bindings/zephyr_kernel/__init__.h"

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/wifi_mgmt.h>

LOG_MODULE_DECLARE(cp_wifi);


void wifi_scannednetworks_scan_result(wifi_scannednetworks_obj_t *self, struct wifi_scan_result *result) {
    if (k_msgq_put(&self->msgq, result, K_NO_WAIT) != 0) {
        LOG_WRN("Dropping scan result");
    }
}

static void wifi_scannednetworks_done(wifi_scannednetworks_obj_t *self) {
    self->done = true;
}

static bool wifi_scannednetworks_wait_for_scan(wifi_scannednetworks_obj_t *self) {

    return !mp_hal_is_interrupted();
}

// One scan of all channels, which Zephyr runs on its own: the results queue
// up whether or not Python is iterating, so a program can go on with other
// work (a display) and take them afterwards without waiting. (Scanning a
// channel at a time from next() only made progress while Python was blocked
// in it, and with the ESP32-C3's ESP-Hosted firmware, which ignores the
// channel, it scanned everything once per channel.) A channel range is
// applied to the results.
mp_obj_t common_hal_wifi_scannednetworks_next(wifi_scannednetworks_obj_t *self) {
    while (true) {
        if (self->done && k_fifo_is_empty(&self->fifo) &&
            k_msgq_num_used_get(&self->msgq) == 0) {
            return mp_const_none;
        }
        // If we don't have any results queued, then wait until we do.
        while (k_fifo_is_empty(&self->fifo) && k_msgq_num_used_get(&self->msgq) == 0) {
            int signaled;
            int result;

            k_poll_signal_check(&self->scan_done, &signaled, &result);
            if (signaled || self->done) {
                wifi_scannednetworks_done(self);
                return mp_const_none;
            }
            k_poll(self->events, ARRAY_SIZE(self->events), K_FOREVER);
            if (mp_hal_is_interrupted()) {
                wifi_scannednetworks_done(self);
                return mp_const_none;
            }
        }
        // Copy everything out of the message queue into the FIFO because it's a
        // fixed size.
        while (k_msgq_num_used_get(&self->msgq) > 0) {
            wifi_network_obj_t *entry = mp_obj_malloc(wifi_network_obj_t, &wifi_network_type);
            k_msgq_get(&self->msgq, &entry->scan_result, K_NO_WAIT);
            // This will use the base python object space for the linked list. We
            // need to reset it before returning this memory as a Python object.
            k_fifo_put(&self->fifo, entry);
        }

        wifi_network_obj_t *entry = k_fifo_get(&self->fifo, K_NO_WAIT);
        entry->base.type = &wifi_network_type;
        if (entry->scan_result.channel >= self->start_channel &&
            entry->scan_result.channel <= self->end_channel) {
            return MP_OBJ_FROM_PTR(entry);
        }
        // Outside the channel range asked for
        #if MICROPY_MALLOC_USES_ALLOCATED_SIZE
        m_free(entry, sizeof(wifi_network_obj_t));
        #else
        m_free(entry);
        #endif
    }
}

// The scan request goes out from a thread of its own: a driver may handle it
// synchronously (the ESP32-C3's ESP-Hosted driver returns when the scan is
// done, 2.5 s later), which would block Python.
static K_THREAD_STACK_DEFINE(scan_stack, 2048);
static struct k_work_q scan_queue;
static bool scan_queue_started;
static struct net_if *scan_netif;

static void scan_request(struct k_work *work) {
    ARG_UNUSED(work);

    // No channels given: all of them
    struct wifi_scan_params params = { 0 };
    params.bands = BIT(WIFI_FREQ_BAND_2_4_GHZ);
    int res = net_mgmt(NET_REQUEST_WIFI_SCAN, scan_netif, &params, sizeof(params));
    if (res != 0) {
        LOG_ERR("Failed to start wifi scan %d", res);
        // Done, with nothing: the scan may already be gone (stopped)
        wifi_radio_obj_t *radio = &common_hal_wifi_radio_obj;
        if (radio->current_scan != NULL) {
            k_poll_signal_raise(&radio->current_scan->scan_done, res);
        }
    }
}

static K_WORK_DEFINE(scan_work, scan_request);

void wifi_scannednetworks_start(wifi_scannednetworks_obj_t *self) {
    k_poll_signal_init(&self->scan_done);
    k_poll_event_init(&self->events[2],
        K_POLL_TYPE_SIGNAL,
        K_POLL_MODE_NOTIFY_ONLY,
        &self->scan_done);

    if (!scan_queue_started) {
        k_work_queue_start(&scan_queue, scan_stack, K_THREAD_STACK_SIZEOF(scan_stack),
            K_PRIO_PREEMPT(CONFIG_NUM_PREEMPT_PRIORITIES - 2), NULL);
        k_thread_name_set(&scan_queue.thread, "wifi_scan");
        scan_queue_started = true;
    }
    scan_netif = self->netif;
    k_work_submit_to_queue(&scan_queue, &scan_work);
}

void wifi_scannednetworks_deinit(wifi_scannednetworks_obj_t *self) {
    // Free any results we don't need.
    while (!k_fifo_is_empty(&self->fifo)) {
        wifi_network_obj_t *entry = k_fifo_get(&self->fifo, K_NO_WAIT);

        #if MICROPY_MALLOC_USES_ALLOCATED_SIZE
        m_free(entry, sizeof(wifi_network_obj_t));
        #else
        m_free(entry);
        #endif
    }
    wifi_scannednetworks_done(self);
}
