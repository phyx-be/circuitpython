// This file is part of the CircuitPython project: https://circuitpython.org
//
// SPDX-FileCopyrightText: Copyright (c) 2019 Dan Halbert for Adafruit Industries
// SPDX-FileCopyrightText: Copyright (c) 2018 Artur Pacholec
//
// SPDX-License-Identifier: MIT

#pragma once

#include <stdint.h>

#include "py/obj.h"

#include <zephyr/kernel.h>
#include <zephyr/net/wifi_mgmt.h>

// Results the scan may find before Python takes them: the scan runs on its
// own, whether or not Python is iterating.
#define MAX_BUFFERED_SCAN_RESULTS 32

typedef struct {
    mp_obj_base_t base;
    // Raised when the scan is done
    struct k_poll_signal scan_done;
    struct k_poll_event events[3];

    // Hold results as they move from the callback to the CP thread.
    char msgq_buffer[MAX_BUFFERED_SCAN_RESULTS * sizeof(struct wifi_scan_result)];
    struct k_msgq msgq;
    // Buffer the scan results before we return them. They are stored on the CP heap.
    struct k_fifo fifo;

    // Limits on what channels to scan.
    uint8_t start_channel;
    uint8_t end_channel; // Inclusive

    struct net_if *netif;

    bool done;
} wifi_scannednetworks_obj_t;

void wifi_scannednetworks_scan_result(wifi_scannednetworks_obj_t *self, struct wifi_scan_result *result);
void wifi_scannednetworks_start(wifi_scannednetworks_obj_t *self);
void wifi_scannednetworks_deinit(wifi_scannednetworks_obj_t *self);
