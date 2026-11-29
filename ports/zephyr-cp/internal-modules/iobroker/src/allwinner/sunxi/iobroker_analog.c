// Allwinner T113 GPADC analog pad allocation for the iobroker module.
//
// This file is part of the CircuitPython project: https://circuitpython.org
//
// SPDX-License-Identifier: MIT

// The T113-S3 bonds one GPADC input, GPADC0, to its own analog-only pad
// (eLQFP128 pin 101, t113_s3_elqfp128.toml); there is no routing and no GPIO
// on the pad. Allocate claims the pad and hands out the GPADC's channel 0,
// which reads that input (the driver, tess-zephyr's adc_sunxi_gpadc, keeps
// no per-channel state, so release only frees the slot).

#include <errno.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/logging/log.h>

#include "iobroker_internal.h"

LOG_MODULE_DECLARE(iobroker, CONFIG_LOG_DEFAULT_LEVEL);

#if IOBROKER_ADC

// The GPADC0 pad, as the package map numbers it (eLQFP128 pin 101)
#define GPADC0_PAD 101

#define GPADC_NODE DT_INST(0, allwinner_sun20i_d1_gpadc)

int iobroker_adc_allocate(package_pin_t pin, const struct device **dev_out,
    uint8_t *channel_out, uint8_t *input_out) {
    uint16_t soc_pad;
    int ret = iobroker_package_pin_soc_pad(pin, &soc_pad);
    if (ret < 0) {
        LOG_WRN("adc allocate: package pin %u not in package map",
            (unsigned)pin);
        return ret;
    }
    if (soc_pad != GPADC0_PAD) {
        LOG_WRN("adc allocate: pad %u has no analog input", (unsigned)soc_pad);
        return -EINVAL;
    }

    #if DT_NODE_HAS_STATUS(GPADC_NODE, okay)
    const struct device *dev = DEVICE_DT_GET(GPADC_NODE);
    #else
    const struct device *dev = NULL;
    #endif
    if (dev == NULL || !device_is_ready(dev)) {
        LOG_WRN("adc allocate: no ready GPADC");
        return -ENODEV;
    }

    // One input, one channel.
    if (iobroker_analog_channel_in_use(dev, 0)) {
        LOG_WRN("adc allocate: %s has no free channel", dev->name);
        return -ENOMEM;
    }
    ret = iobroker_analog_claim_add(pin, dev, 0);
    if (ret < 0) {
        return ret;
    }

    *dev_out = dev;
    *channel_out = 0;
    *input_out = 0;
    LOG_INF("adc allocate: package pin %u (pad %u) -> %s channel 0",
        (unsigned)pin, (unsigned)soc_pad, dev->name);
    return 0;
}

bool iobroker_adc_release(const struct device *dev, uint8_t channel) {
    uint16_t soc_pad;
    if (!iobroker_analog_claim_remove(dev, channel, &soc_pad)) {
        LOG_DBG("adc release: %s channel %u not allocated",
            dev == NULL ? "(null)" : dev->name, (unsigned)channel);
        return false;
    }

    LOG_INF("adc release: %s channel %u released", dev->name,
        (unsigned)channel);
    return true;
}

#endif // IOBROKER_ADC
