/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef PN544_BOARD_H
#define PN544_BOARD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The EEPROM settings of the board: count entries of 4 bytes,
 * { 0x00, address high, address low, value }.
 */
const uint8_t *pn544_board_eeprom(size_t *count);

#ifdef __cplusplus
}
#endif

#endif /* PN544_BOARD_H */
