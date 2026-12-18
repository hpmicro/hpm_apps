/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

/**
 * @file    hpm_uds.h
 * @brief   UDS (ISO 14229) bootloader protocol interface
 *
 */

#ifndef __HPM_UDS_H
#define __HPM_UDS_H

#include <stdint.h>
#include <stdbool.h>

#if defined(__has_include)
#if __has_include("ota_config.h")
#include "ota_config.h"
#endif
#endif

/*----------------------------------------------------------------------------
 * Definitions
 *----------------------------------------------------------------------------*/

/** @brief CAN ID for physical addressing (tester -> ECU) */
#ifndef HPM_UDS_PHY_ADDR_ID
#define HPM_UDS_PHY_ADDR_ID        0x700u
#endif
/** @brief CAN ID for functional addressing (tester -> ECU broadcast) */
#ifndef HPM_UDS_FUN_ADDR_ID
#define HPM_UDS_FUN_ADDR_ID        0x7DFu
#endif
/** @brief CAN ID for ECU response (ECU -> tester) */
#ifndef HPM_UDS_RSP_ADDR_ID
#define HPM_UDS_RSP_ADDR_ID        0x701u
#endif

/** @brief ISO-TP PCI type - Single Frame */
#define HPM_UDS_PCI_SF             0u
/** @brief ISO-TP PCI type - First Frame */
#define HPM_UDS_PCI_FF             1u
/** @brief ISO-TP PCI type - Consecutive Frame */
#define HPM_UDS_PCI_CF             2u
/** @brief ISO-TP PCI type - Flow Control */
#define HPM_UDS_PCI_FC             3u

/** @brief UDS data block size per TransferData frame */
#define HPM_UDS_PACK_SIZE          1024u
/** @brief CAN max data length (classical CAN = 8) */
#define HPM_UDS_MAX_DLC            8u

/** @brief Default CAN baudrate for UDS communication */
#define HPM_UDS_DEFAULT_BAUDRATE   500000u

/** @brief UDS addressing format - normal (11-bit CAN ID only) */
#define HPM_UDS_ADDR_NORMAL        0u
/** @brief UDS addressing format - extended (with address extension byte) */
#define HPM_UDS_ADDR_EXTENDED      1u
/** @brief Default addressing format */
#define HPM_UDS_ADDR_FORMATS       HPM_UDS_ADDR_NORMAL

/* UDS service ID positive response offset */
#define HPM_UDS_RSP_POSITIVE       0x40u
/* UDS negative response SID */
#define HPM_UDS_NEGATIVE_RSP       0x7Fu

/* NRC: Request Correctly Received - Response Pending */
#define HPM_UDS_NRC_RCR_RP         0x78u
/* NRC: Incorrect Message Length Or Invalid Format */
#define HPM_UDS_NRC_IMLOIF         0x13u
/* NRC: Wrong Block Sequence Counter */
#define HPM_UDS_NRC_WBSC           0x73u
/* NRC: General Programming Failure */
#define HPM_UDS_NRC_GPF            0x72u
/* NRC: Request Out Of Range */
#define HPM_UDS_NRC_ROOR           0x31u
/* NRC: Service Not Supported */
#define HPM_UDS_NRC_SNS            0x11u
/* NRC: Sub-function Not Supported */
#define HPM_UDS_NRC_SFNS           0x12u

/** @brief CAN frame send callback type */
typedef int (*hpm_uds_send_cb_t)(uint32_t id, const uint8_t *data, uint8_t len);

/** @brief CAN frame receive callback type (non-blocking, returns dlc or 0) */
typedef uint8_t (*hpm_uds_recv_cb_t)(uint32_t *id, uint8_t *data);

/** @brief Flash erase callback type */
typedef int (*hpm_uds_erase_cb_t)(void);

/*----------------------------------------------------------------------------
 * API Functions
 *----------------------------------------------------------------------------*/

/**
 * @brief Initialize the UDS protocol engine
 *
 * @param [in] send_cb  CAN frame send callback
 * @param [in] recv_cb  CAN frame receive callback (non-blocking)
 * @param [in] erase_cb Flash erase callback
 */
void hpm_uds_init(hpm_uds_send_cb_t send_cb,
                  hpm_uds_recv_cb_t recv_cb,
                  hpm_uds_erase_cb_t erase_cb);

/**
 * @brief Feed a received CAN frame to the UDS protocol engine
 *
 * Call this from the polling loop when a CAN frame is received.
 *
 * @param [in] can_id CAN frame ID
 * @param [in] data   CAN frame payload
 * @param [in] dlc    CAN frame data length
 */
void hpm_uds_process_frame(uint32_t can_id, const uint8_t *data, uint8_t dlc);

#endif /* __HPM_UDS_H */
