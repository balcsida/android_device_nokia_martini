/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Where the PN544 of the Lumia 930 is and how it is set up.
 *
 * libnfc-nxp asks for this through the old "nfc" hardware module
 * (hw_get_module() and nfc_pn544_open()). The library is linked statically
 * into the NFC service, so the service answers the lookup itself here and no
 * nfc.<board>.so has to exist.
 */

#include <errno.h>
#include <string.h>

#include <hardware/hardware.h>
#include <hardware/nfc.h>

#include "pn544_board.h"

/*
 * EEPROM settings, from the configuration of the stock (Windows Phone) NFC
 * driver of the 930: { 0x00, address high, address low, value }.
 */
static uint8_t pn544_eedata_settings[][4] = {
    {0x00, 0x98, 0x10, 0x3C},
    {0x00, 0x98, 0x09, 0x02},
    {0x00, 0x9E, 0x74, 0x80},
    {0x00, 0x9F, 0x28, 0x01},
    {0x00, 0x9B, 0x4E, 0x1E},
    {0x00, 0x98, 0x00, 0x0E},
    {0x00, 0x98, 0x01, 0x13},
    {0x00, 0x9F, 0x0A, 0x01},
    {0x00, 0x9F, 0x19, 0xFF},
    {0x00, 0x9F, 0x1A, 0xFF},
    {0x00, 0x9B, 0x65, 0xF8},
    {0x00, 0x9B, 0xD1, 0x1E},
    {0x00, 0x9B, 0xD2, 0x53},
    {0x00, 0x9B, 0xD3, 0x1A},
    {0x00, 0x9B, 0xD4, 0x47},
    {0x00, 0x9B, 0xD5, 0x13},
    {0x00, 0x9B, 0xD6, 0x38},
    {0x00, 0x9B, 0xDC, 0x00},
    {0x00, 0x9B, 0xDD, 0x31},
    {0x00, 0x99, 0x29, 0xF8},
    {0x00, 0x99, 0x2A, 0xF8},
    {0x00, 0x9E, 0x77, 0x01},
};

#define PN544_EEDATA_COUNT \
    (sizeof(pn544_eedata_settings) / sizeof(pn544_eedata_settings[0]))

const uint8_t *pn544_board_eeprom(size_t *count) {
    *count = PN544_EEDATA_COUNT;
    return &pn544_eedata_settings[0][0];
}

static int pn544_close(hw_device_t *dev __unused) {
    return 0;
}

static nfc_pn544_device_t pn544_device;

static int pn544_open(const hw_module_t *module, const char *name,
                      hw_device_t **device) {
    if (strcmp(name, NFC_PN544_CONTROLLER) != 0)
        return -EINVAL;

    memset(&pn544_device, 0, sizeof(pn544_device));
    pn544_device.common.tag = HARDWARE_DEVICE_TAG;
    pn544_device.common.version = 0;
    pn544_device.common.module = (struct hw_module_t *)module;
    pn544_device.common.close = pn544_close;
    pn544_device.num_eeprom_settings = PN544_EEDATA_COUNT;
    pn544_device.eeprom_settings = &pn544_eedata_settings[0][0];
    pn544_device.linktype = PN544_LINK_TYPE_I2C;
    /* The pn544-bandit kernel driver; it knows the I2C address (0x2b). */
    pn544_device.device_node = "/dev/pn544";
    /*
     * The library drops a read that returns this value as its first byte: it
     * is what an I2C read gives when the chip did not answer.
     */
    pn544_device.enable_i2c_workaround = 1;
    pn544_device.i2c_device_address = 0x57;

    *device = &pn544_device.common;
    return 0;
}

static struct hw_module_methods_t pn544_module_methods = {
    .open = pn544_open,
};

static struct nfc_module_t pn544_module = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .version_major = 1,
        .version_minor = 0,
        .id = NFC_HARDWARE_MODULE_ID,
        .name = "Lumia 930 PN544",
        .author = "The LineageOS Project",
        .methods = &pn544_module_methods,
    },
};

/* Replaces the libhardware function for the code linked into this binary. */
int hw_get_module(const char *id, const struct hw_module_t **module) {
    if (strcmp(id, NFC_HARDWARE_MODULE_ID) != 0)
        return -ENOENT;
    *module = &pn544_module.common;
    return 0;
}
