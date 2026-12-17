/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Board settings of libnfc-nxp for the Lumia 930 (the values of the 1520,
 * which has the same NFC wiring).
 */

#ifndef NFC_CUSTOM_CONFIG_H
#define NFC_CUSTOM_CONFIG_H

/* The PN544 runs from its own crystal: no clock request to the host. */
#define NXP_DEFAULT_CLK_REQUEST         0x00U
#define NXP_DEFAULT_INPUT_CLK           0x02U

#define NFC_DEV_HWCONF_DEFAULT          0x3CU
#define NXP_DEFAULT_TX_LDO              0x00U

/* SWP link to the SIM */
#define NXP_UICC_PWR_REQUEST            0x00U
#define NXP_UICC_BIT_RATE               0x08U
#define NXP_UICC_CE_RIGHTS              0x0BU
#define NXP_UICC_RD_RIGHTS              0x00U

#endif /* NFC_CUSTOM_CONFIG_H */
