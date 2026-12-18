/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

/**
 * @file    hpm_uds.c
 * @brief   UDS (ISO 14229) bootloader protocol engine
 *
 * Implements ISO 15765-2 (ISO-TP) frame segmentation/reassembly over CAN
 * and the UDS bootloader service handlers for firmware update.
 */

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "hpm_uds.h"
#include "hpm_ota.h"
#include "hpm_flash.h"
#include "ota_kconfig.h"
#include "hpm_timer.h"

/*----------------------------------------------------------------------------
 * Internal Definitions
 *----------------------------------------------------------------------------*/

/** @brief ISO-TP FC Flow Status - Continue To Send */
#define UDS_FC_FS_CTS          0u
/** @brief ISO-TP FC Flow Status - Wait */
#define UDS_FC_FS_WAIT         2u

/* UDS Service IDs */
#define UDS_SID_DIAG_SESSION       0x10u
#define UDS_SID_ECU_RESET          0x11u
#define UDS_SID_SECURITY_ACCESS    0x27u
#define UDS_SID_COMM_CONTROL       0x28u
#define UDS_SID_ROUTINE_CONTROL    0x31u
#define UDS_SID_REQUEST_DOWNLOAD   0x34u
#define UDS_SID_TRANSFER_DATA      0x36u
#define UDS_SID_REQUEST_TRANS_EXIT 0x37u
#define UDS_SID_CONTROL_DTC        0x85u

/* Security access sub-functions */
#define UDS_SECD_LEVEL_MASK        0x01u
#define UDS_SECD_REQUEST_SEED      0x01u
#define UDS_SECD_SEND_KEY          0x02u

/* Diagnostic session types */
#define UDS_DIAG_SESSION_EXTENDED  0x03u
#define UDS_DIAG_SESSION_PROGRAM   0x02u

/** @brief ISO-TP Flow Control header structure */
typedef struct {
    uint8_t pci_type : 4;
    uint8_t fc_fs    : 4;
    uint8_t fc_bs;
    uint8_t fc_stmin;
} uds_fc_head_t;

/** @brief Maximum single frame data length with normal addressing */
#define UDS_SF_MAX_DATA        (HPM_UDS_MAX_DLC - 1u)
/** @brief Maximum first frame data length with normal addressing */
#define UDS_FF_MAX_DATA        (HPM_UDS_MAX_DLC - 2u)
/** @brief Maximum consecutive frame data length with normal addressing */
#define UDS_CF_MAX_DATA        (HPM_UDS_MAX_DLC - 1u)

/** @brief Maximum block size for RequestDownload response */
#define UDS_BLOCK_SIZE         (HPM_UDS_PACK_SIZE + 2u)

/** @brief Receive buffer size for multi-frame reassembly */
#define UDS_RX_BUF_SIZE        (HPM_UDS_PACK_SIZE + 8u)

/*----------------------------------------------------------------------------
 * UDS Protocol Context
 *----------------------------------------------------------------------------*/

typedef struct {
    hpm_uds_send_cb_t  send_cb;
    hpm_uds_recv_cb_t  recv_cb;
    hpm_uds_erase_cb_t erase_cb;

    uint8_t  rx_buf[UDS_RX_BUF_SIZE];
    uint32_t rx_total_len;
    uint32_t rx_got_len;
    uint8_t  rx_cf_sn;

    uint32_t memory_addr;
    uint32_t memory_size;
    uint8_t  bsc;
    uint32_t app_crc32;
    bool     crc_first_block;
} hpm_uds_context_t;

static hpm_uds_context_t s_uds_ctx;

/*----------------------------------------------------------------------------
 * CRC32
 *----------------------------------------------------------------------------*/

static const uint32_t crc32_table[256] = {
    0x00000000u, 0x77073096u, 0xEE0E612Cu, 0x990951BAu,
    0x076DC419u, 0x706AF48Fu, 0xE963A535u, 0x9E6495A3u,
    0x0EDB8832u, 0x79DCB8A4u, 0xE0D5E91Eu, 0x97D2D988u,
    0x09B64C2Bu, 0x7EB17CBDu, 0xE7B82D07u, 0x90BF1D91u,
    0x1DB71064u, 0x6AB020F2u, 0xF3B97148u, 0x84BE41DEu,
    0x1ADAD47Du, 0x6DDDE4EBu, 0xF4D4B551u, 0x83D385C7u,
    0x136C9856u, 0x646BA8C0u, 0xFD62F97Au, 0x8A65C9ECu,
    0x14015C4Fu, 0x63066CD9u, 0xFA0F3D63u, 0x8D080DF5u,
    0x3B6E20C8u, 0x4C69105Eu, 0xD56041E4u, 0xA2677172u,
    0x3C03E4D1u, 0x4B04D447u, 0xD20D85FDu, 0xA50AB56Bu,
    0x35B5A8FAu, 0x42B2986Cu, 0xDBBBC9D6u, 0xACBCF940u,
    0x32D86CE3u, 0x45DF5C75u, 0xDCD60DCFu, 0xABD13D59u,
    0x26D930ACu, 0x51DE003Au, 0xC8D75180u, 0xBFD06116u,
    0x21B4F4B5u, 0x56B3C423u, 0xCFBA9599u, 0xB8BDA50Fu,
    0x2802B89Eu, 0x5F058808u, 0xC60CD9B2u, 0xB10BE924u,
    0x2F6F7C87u, 0x58684C11u, 0xC1611DABu, 0xB6662D3Du,
    0x76DC4190u, 0x01DB7106u, 0x98D220BCu, 0xEFD5102Au,
    0x71B18589u, 0x06B6B51Fu, 0x9FBFE4A5u, 0xE8B8D433u,
    0x7807C9A2u, 0x0F00F934u, 0x9609A88Eu, 0xE10E9818u,
    0x7F6A0DBBu, 0x086D3D2Du, 0x91646C97u, 0xE6635C01u,
    0x6B6B51F4u, 0x1C6C6162u, 0x856530D8u, 0xF262004Eu,
    0x6C0695EDu, 0x1B01A57Bu, 0x8208F4C1u, 0xF50FC457u,
    0x65B0D9C6u, 0x12B7E950u, 0x8BBEB8EAu, 0xFCB9887Cu,
    0x62DD1DDFu, 0x15DA2D49u, 0x8CD37CF3u, 0xFBD44C65u,
    0x4DB26158u, 0x3AB551CEu, 0xA3BC0074u, 0xD4BB30E2u,
    0x4ADFA541u, 0x3DD895D7u, 0xA4D1C46Du, 0xD3D6F4FBu,
    0x4369E96Au, 0x346ED9FCu, 0xAD678846u, 0xDA60B8D0u,
    0x44042D73u, 0x33031DE5u, 0xAA0A4C5Fu, 0xDD0D7CC9u,
    0x5005713Cu, 0x270241AAu, 0xBE0B1010u, 0xC90C2086u,
    0x5768B525u, 0x206F85B3u, 0xB966D409u, 0xCE61E49Fu,
    0x5EDEF90Eu, 0x29D9C998u, 0xB0D09822u, 0xC7D7A8B4u,
    0x59B33D17u, 0x2EB40D81u, 0xB7BD5C3Bu, 0xC0BA6CADu,
    0xEDB88320u, 0x9ABFB3B6u, 0x03B6E20Cu, 0x74B1D29Au,
    0xEAD54739u, 0x9DD277AFu, 0x04DB2615u, 0x73DC1683u,
    0xE3630B12u, 0x94643B84u, 0x0D6D6A3Eu, 0x7A6A5AA8u,
    0xE40ECF0Bu, 0x9309FF9Du, 0x0A00AE27u, 0x7D079EB1u,
    0xF00F9344u, 0x8708A3D2u, 0x1E01F268u, 0x6906C2FEu,
    0xF762575Du, 0x806567CBu, 0x196C3671u, 0x6E6B06E7u,
    0xFED41B76u, 0x89D32BE0u, 0x10DA7A5Au, 0x67DD4ACCu,
    0xF9B9DF6Fu, 0x8EBEEFF9u, 0x17B7BE43u, 0x60B08ED5u,
    0xD6D6A3E8u, 0xA1D1937Eu, 0x38D8C2C4u, 0x4FDFF252u,
    0xD1BB67F1u, 0xA6BC5767u, 0x3FB506DDu, 0x48B2364Bu,
    0xD80D2BDAu, 0xAF0A1B4Cu, 0x36034AF6u, 0x41047A60u,
    0xDF60EFC3u, 0xA867DF55u, 0x316E8EEFu, 0x4669BE79u,
    0xCB61B38Cu, 0xBC66831Au, 0x256FD2A0u, 0x5268E236u,
    0xCC0C7795u, 0xBB0B4703u, 0x220216B9u, 0x5505262Fu,
    0xC5BA3BBEu, 0xB2BD0B28u, 0x2BB45A92u, 0x5CB30A04u,
    0xC2D7FFA7u, 0xB5D0CF31u, 0x2CD99E8Bu, 0x5BDEAE1Du,
    0x9B64C2B0u, 0xEC63F226u, 0x756AA39Cu, 0x026D930Au,
    0x9C0906A9u, 0xEB0E363Fu, 0x72076785u, 0x05005713u,
    0x95BF4A82u, 0xE2B87A14u, 0x7BB12BAEu, 0x0CB61B38u,
    0x92D28E9Bu, 0xE5D5BE0Du, 0x7CDCEFB7u, 0x0BDBDF21u,
    0x86D3D2D4u, 0xF1D4E242u, 0x68DDB3F8u, 0x1FDA836Eu,
    0x81BE16CDu, 0xF6B9265Bu, 0x6FB077E1u, 0x18B74777u,
    0x88085AE6u, 0xFF0F6A70u, 0x66063BCAu, 0x11010B5Cu,
    0x8F659EFFu, 0xF862AE69u, 0x616BFFD3u, 0x166CCF45u,
    0xA00AE278u, 0xD70DD2EEu, 0x4E048354u, 0x3903B3C2u,
    0xA7672661u, 0xD06016F7u, 0x4969474Du, 0x3E6E77DBu,
    0xAED16A4Au, 0xD9D65ADCu, 0x40DF0B66u, 0x37D83BF0u,
    0xA9BCAE53u, 0xDEBB9EC5u, 0x47B2CF7Fu, 0x30B5FFE9u,
    0xBDBDF21Cu, 0xCABAC28Au, 0x53B39330u, 0x24B4A3A6u,
    0xBAD03605u, 0xCDD70693u, 0x54DE5729u, 0x23D967BFu,
    0xB3667A2Eu, 0xC4614AB8u, 0x5D681B02u, 0x2A6F2B94u,
    0xB40BBE37u, 0xC30C8EA1u, 0x5A05DF1Bu, 0x2D02EF8Du
};

static uint32_t uds_crc32_update(uint32_t crc, const uint8_t *buf, uint32_t len)
{
    while (len--) {
        crc = crc32_table[(crc ^ *buf++) & 0xFFu] ^ (crc >> 8u);
    }
    return crc;
}

/*----------------------------------------------------------------------------
 * Internal Functions - CAN Communication
 *----------------------------------------------------------------------------*/

/**
 * @brief Send a single CAN frame
 */
static int uds_can_send(uint32_t id, const uint8_t *data, uint8_t len)
{
    if (s_uds_ctx.send_cb == NULL) {
        return 0;
    }
    return s_uds_ctx.send_cb(id, data, len);
}

/**
 * @brief Receive a CAN frame (non-blocking)
 *
 * @param [out] id   CAN ID
 * @param [out] data CAN data buffer
 * @return dlc if frame received, 0 otherwise
 */
static uint8_t uds_can_recv(uint32_t *id, uint8_t *data)
{
    if (s_uds_ctx.recv_cb == NULL) {
        return 0;
    }
    return s_uds_ctx.recv_cb(id, data);
}

/**
 * @brief Wait for an ISO-TP Flow Control frame
 *
 * @param [out] fc       Flow control header
 * @param [in]  timeout_ms Timeout in milliseconds
 * @return 1 if FC received, 0 on timeout
 */
static int uds_wait_fc(uds_fc_head_t *fc, int timeout_ms)
{
    while (timeout_ms > 0) {
        uint32_t rx_id;
        uint8_t  rx_data[8];
        uint8_t  dlc = uds_can_recv(&rx_id, rx_data);

        if (dlc >= 3) {
            uint8_t pci_byte = rx_data[0];
            uint8_t pci_type = (pci_byte >> 4) & 0xFu;

            if (pci_type == HPM_UDS_PCI_FC) {
                fc->pci_type = pci_type;
                fc->fc_fs    = pci_byte & 0xFu;
                fc->fc_bs    = rx_data[1];
                fc->fc_stmin = rx_data[2];

                if (fc->fc_fs == UDS_FC_FS_CTS) {
                    return 1;
                } else if (fc->fc_fs == UDS_FC_FS_WAIT) {
                    return 0;
                }
            }
        }
        hpm_timer_delay_ms(1);
        timeout_ms--;
    }
    return 0;
}

/*----------------------------------------------------------------------------
 * Internal Functions - UDS Response
 *----------------------------------------------------------------------------*/

/**
 * @brief Send a UDS response (single-frame or multi-frame as needed)
 *
 * @param [in] sid     UDS service ID (response SID = sid | 0x40)
 * @param [in] data    Response data
 * @param [in] data_len Response data length
 * @return 1 on success, 0 on failure
 */
static int uds_send_response(uint8_t sid, const uint8_t *data, uint32_t data_len)
{
    uint8_t  buf[64];
    uint32_t idx = 0;
    uint32_t total_resp_len = data_len + 1u; /* +1 for response SID */

    /* Build response SID */
    uint8_t resp_sid = sid | HPM_UDS_RSP_POSITIVE;

    if ((total_resp_len) <= UDS_SF_MAX_DATA) {
        /* Single Frame */
        buf[idx++] = (uint8_t)(total_resp_len & 0xFu); /* PCI: SF + length */
        buf[idx++] = resp_sid;
        for (uint32_t i = 0; i < data_len; i++) {
            buf[idx++] = *data++;
        }
        return uds_can_send(HPM_UDS_RSP_ADDR_ID, buf, (uint8_t)idx);
    }

    /* Multi-frame: First Frame + Consecutive Frames */
    /* FF */
    buf[idx++] = (uint8_t)((HPM_UDS_PCI_FF << 4) | ((total_resp_len >> 8) & 0xFu));
    buf[idx++] = (uint8_t)(total_resp_len & 0xFFu);
    buf[idx++] = resp_sid;
    for (uint32_t i = 0; i < (UDS_FF_MAX_DATA - 1); i++) {
        buf[idx++] = *data++;
    }
    data_len -= (UDS_FF_MAX_DATA - 1u);

    if (!uds_can_send(HPM_UDS_RSP_ADDR_ID, buf, (uint8_t)idx)) {
        return 0;
    }

    /* Wait for Flow Control */
    uds_fc_head_t fc;
    if (!uds_wait_fc(&fc, 1000)) {
        return 0;
    }

    /* Send Consecutive Frames */
    uint8_t  cf_sn   = 1u;
    uint32_t cf_count = 0;

    while (data_len > 0) {
        uint32_t send_num = (data_len > UDS_CF_MAX_DATA) ? UDS_CF_MAX_DATA : data_len;

        if (send_num > 0) {
            idx = 0;
            buf[idx++] = (uint8_t)((HPM_UDS_PCI_CF << 4) | (cf_sn & 0xFu));
            for (uint32_t i = 0; i < send_num; i++) {
                buf[idx++] = *data++;
            }

            if (!uds_can_send(HPM_UDS_RSP_ADDR_ID, buf, (uint8_t)idx)) {
                return 0;
            }

            cf_sn++;
            cf_count++;
            data_len -= send_num;

            /* Inter-frame delay if specified */
            if (fc.fc_stmin >= 1 && fc.fc_stmin <= 127) {
                hpm_timer_delay_ms(fc.fc_stmin);
            }

            /* Wait for next FC if block size reached */
            if (fc.fc_bs > 0 && data_len > 0) {
                if (cf_count >= fc.fc_bs) {
                    if (!uds_wait_fc(&fc, 1000)) {
                        return 0;
                    }
                    cf_count = 0;
                }
            }
        }
    }
    return 1;
}

/**
 * @brief Send a negative response
 *
 * @param [in] sid UDS service ID
 * @param [in] nrc Negative Response Code
 */
static void uds_send_negative_response(uint8_t sid, uint8_t nrc)
{
    uint8_t buf[3];
    buf[0] = sid;
    buf[1] = nrc;
    uds_send_response(HPM_UDS_NEGATIVE_RSP, buf, 2);
}

/**
 * @brief Send a "response pending" negative response (NRC 0x78)
 */
static void uds_send_response_pending(uint8_t sid)
{
    uint8_t buf[2];
    buf[0] = sid;
    buf[1] = HPM_UDS_NRC_RCR_RP;
    uds_send_response(HPM_UDS_NEGATIVE_RSP, buf, 2);
}

/**
 * @brief Check whether a RequestDownload address is acceptable.
 *
 * The UDS port currently lets the OTA middleware choose the destination
 * partition. The address is accepted when it matches one of the known
 * partition starts (offset or absolute form), or when it is 0/FLASH_ADDR_BASE
 * to indicate "let the bootloader choose the target".
 */
static bool uds_download_addr_valid(uint32_t addr)
{
    if (addr == 0u || addr == FLASH_ADDR_BASE) {
        return true;
    }

    if (addr == FLASH_USER_APP1_ADDR ||
        addr == (FLASH_ADDR_BASE + FLASH_USER_APP1_ADDR)) {
        return true;
    }

#if defined(FLASH_USER_APP2_ADDR)
    if (addr == FLASH_USER_APP2_ADDR ||
        addr == (FLASH_ADDR_BASE + FLASH_USER_APP2_ADDR)) {
        return true;
    }
#endif

#if defined(FLASH_DIFF_APP_ADDR)
    if (addr == FLASH_DIFF_APP_ADDR ||
        addr == (FLASH_ADDR_BASE + FLASH_DIFF_APP_ADDR)) {
        return true;
    }
#endif

    return false;
}

/*----------------------------------------------------------------------------
 * Internal Functions - UDS Service Handler
 *----------------------------------------------------------------------------*/

/**
 * @brief Dispatch a complete UDS message to the appropriate service handler
 *
 * @param [in] sid      UDS Service ID
 * @param [in] data     Service parameters
 * @param [in] data_len Service parameters length
 */
static void uds_service_handler(uint8_t sid, uint8_t *data, uint32_t data_len)
{
    switch (sid) {

    /* DiagnosticSessionControl */
    case UDS_SID_DIAG_SESSION:
        if (data_len >= 1) {
            if (data[0] == UDS_DIAG_SESSION_EXTENDED) {
                uds_send_response(sid, data, 1);
            } else if (data[0] == UDS_DIAG_SESSION_PROGRAM) {
                /* Programming session: reset and enter bootloader mode. */
                s_uds_ctx.app_crc32       = 0xFFFFFFFFu;
                s_uds_ctx.crc_first_block = true;
                uds_send_response(sid, data, 1);
                hpm_ota_bootuser_jump();
            } else {
                uds_send_negative_response(sid, HPM_UDS_NRC_SFNS);
            }
        } else {
            uds_send_negative_response(sid, HPM_UDS_NRC_IMLOIF);
        }
        break;

    /* ECUReset */
    case UDS_SID_ECU_RESET:
        if (data_len >= 1) {
            if (data[0] == 0x01u) {
                uds_send_response(sid, data, 1);
                hpm_ota_soc_reset();
            } else {
                uds_send_negative_response(sid, HPM_UDS_NRC_SFNS);
            }
        } else {
            uds_send_negative_response(sid, HPM_UDS_NRC_IMLOIF);
        }
        break;

    /* SecurityAccess */
    case UDS_SID_SECURITY_ACCESS:
        if (data_len >= 1) {
            if (data[0] == UDS_SECD_REQUEST_SEED) {
                /* Return 4-byte seed: 0x11223344 */
                uint8_t resp[5];
                resp[0] = UDS_SECD_REQUEST_SEED;
                resp[1] = 0x11u;
                resp[2] = 0x22u;
                resp[3] = 0x33u;
                resp[4] = 0x44u;
                uds_send_response(sid, resp, 5);
            } else if (data[0] == UDS_SECD_SEND_KEY) {
                /* Verify key: bitwise NOT of seed bytes */
                if (data_len >= 5 &&
                    (data[1] ^ 0x11u) == 0xFFu &&
                    (data[2] ^ 0x22u) == 0xFFu &&
                    (data[3] ^ 0x33u) == 0xFFu &&
                    (data[4] ^ 0x44u) == 0xFFu) {
                    uint8_t resp[2];
                    resp[0] = UDS_SECD_SEND_KEY;
                    resp[1] = 0; /* success */
                    uds_send_response(sid, resp, 2);
                } else {
                    uint8_t resp[2];
                    resp[0] = UDS_SECD_SEND_KEY;
                    resp[1] = 1; /* failure */
                    uds_send_response(sid, resp, 2);
                }
            } else {
                uds_send_negative_response(sid, HPM_UDS_NRC_SFNS);
            }
        } else {
            uds_send_negative_response(sid, HPM_UDS_NRC_IMLOIF);
        }
        break;

    /* CommunicationControl */
    case UDS_SID_COMM_CONTROL:
        if (data_len >= 1) {
            if (data[0] == 0x03u) {
                /* Disable non-diagnostic messages - acknowledged */
                uds_send_response(sid, data, data_len);
            } else {
                uds_send_negative_response(sid, HPM_UDS_NRC_SFNS);
            }
        } else {
            uds_send_negative_response(sid, HPM_UDS_NRC_IMLOIF);
        }
        break;

    /* RoutineControl */
    case UDS_SID_ROUTINE_CONTROL:
        if (data_len >= 3 && data[0] == 0x01u && data[1] == 0xFFu && data[2] == 0x00u) {
            /* Erase flash memory */
            uds_send_response_pending(sid);

            if (s_uds_ctx.erase_cb != NULL) {
                data[3] = (uint8_t)s_uds_ctx.erase_cb();
            } else {
                data[3] = 0;
            }
            uds_send_response(sid, data, 4);
        } else if (data_len >= 3 && data[0] == 0x01u && data[1] == 0xFFu && data[2] == 0x01u) {
            /* Check programming dependencies (APP validity) */
            /* APP is valid if it has a proper header */
            hpm_app_header_t header;
            hpm_ota_get_header_info_of_app(HPM_APP1, &header);
            if (header.magic == HPM_APP_FILE_FLAG_MAGIC) {
                data[3] = 0; /* valid */
            } else {
                data[3] = 1; /* invalid */
            }
            uds_send_response(sid, data, 4);
        } else if (data_len >= 7 && data[0] == 0x01u && data[1] == 0x02u && data[2] == 0x02u) {
            /* Check programming integrity via CRC32 */
            uint32_t check_crc = ((uint32_t)data[3] << 24u) |
                                 ((uint32_t)data[4] << 16u) |
                                 ((uint32_t)data[5] << 8u)  |
                                 ((uint32_t)data[6]);
            if ((s_uds_ctx.app_crc32 ^ 0xFFFFFFFFu) == check_crc) {
                data[3] = 0; /* success */
            } else {
                data[3] = 1; /* failure */
            }
            uds_send_response(sid, data, 4);

            /* Reset CRC state */
            s_uds_ctx.app_crc32       = 0xFFFFFFFFu;
            s_uds_ctx.crc_first_block = true;
        } else if (data_len >= 3 && data[0] == 0x01u && data[1] == 0x02u && data[2] == 0x03u) {
            /* Additional programming dependencies check */
            data[3] = 0;
            uds_send_response(sid, data, 4);
        } else if (data_len >= 1 && data[0] == 0x01u) {
            /* Generic routine start request - acknowledge */
            uds_send_response(sid, data, 1);
        } else if (data_len >= 1) {
            uds_send_negative_response(sid, HPM_UDS_NRC_SFNS);
        } else {
            uds_send_negative_response(sid, HPM_UDS_NRC_IMLOIF);
        }
        break;

    /* RequestDownload */
    case UDS_SID_REQUEST_DOWNLOAD:
        if (data_len >= 10 && data[0] == 0x00u && data[1] == 0x44u) {
            /* 4-byte address + 4-byte size format */
            s_uds_ctx.bsc          = 1u;
            s_uds_ctx.memory_addr  = ((uint32_t)data[2] << 24u) |
                               ((uint32_t)data[3] << 16u) |
                               ((uint32_t)data[4] << 8u)  |
                               ((uint32_t)data[5]);
            s_uds_ctx.memory_size  = ((uint32_t)data[6] << 24u) |
                               ((uint32_t)data[7] << 16u) |
                               ((uint32_t)data[8] << 8u)  |
                               ((uint32_t)data[9]);

            uint32_t max_partition = hpm_ota_partition_maxsize(FLASH_USER_APP1_ADDR);
#if defined(FLASH_USER_APP2_ADDR)
            uint32_t app2_partition = hpm_ota_partition_maxsize(FLASH_USER_APP2_ADDR);
            if (app2_partition > max_partition) {
                max_partition = app2_partition;
            }
#endif

            if ((s_uds_ctx.memory_size == 0u) ||
                (s_uds_ctx.memory_size > max_partition) ||
                !uds_download_addr_valid(s_uds_ctx.memory_addr)) {
                uds_send_negative_response(sid, HPM_UDS_NRC_ROOR);
                break;
            }

            s_uds_ctx.app_crc32       = 0xFFFFFFFFu;
            s_uds_ctx.crc_first_block = true;

            /* Reset OTA write pipeline by initializing with header area */
            hpm_flash_empty_erase_mask();

            uint8_t resp[5];
            resp[0] = 0x40u;
            resp[1] = (uint8_t)(UDS_BLOCK_SIZE >> 24u);
            resp[2] = (uint8_t)(UDS_BLOCK_SIZE >> 16u);
            resp[3] = (uint8_t)(UDS_BLOCK_SIZE >> 8u);
            resp[4] = (uint8_t)(UDS_BLOCK_SIZE);
            uds_send_response(sid, resp, 5);
        } else if (data_len >= 6 && data[0] == 0x00u && data[1] == 0x22u) {
            /* 2-byte address + 2-byte size format */
            s_uds_ctx.bsc         = 1u;
            s_uds_ctx.memory_addr = ((uint32_t)data[2] << 8u) | ((uint32_t)data[3]);
            s_uds_ctx.memory_size = ((uint32_t)data[4] << 8u) | ((uint32_t)data[5]);

            uint32_t max_partition = hpm_ota_partition_maxsize(FLASH_USER_APP1_ADDR);
#if defined(FLASH_USER_APP2_ADDR)
            uint32_t app2_partition = hpm_ota_partition_maxsize(FLASH_USER_APP2_ADDR);
            if (app2_partition > max_partition) {
                max_partition = app2_partition;
            }
#endif

            if ((s_uds_ctx.memory_size == 0u) ||
                (s_uds_ctx.memory_size > max_partition) ||
                !uds_download_addr_valid(s_uds_ctx.memory_addr)) {
                uds_send_negative_response(sid, HPM_UDS_NRC_ROOR);
                break;
            }

            s_uds_ctx.app_crc32       = 0xFFFFFFFFu;
            s_uds_ctx.crc_first_block = true;

            hpm_flash_empty_erase_mask();

            uint8_t resp[3];
            resp[0] = 0x20u;
            resp[1] = (uint8_t)(UDS_BLOCK_SIZE >> 8u);
            resp[2] = (uint8_t)(UDS_BLOCK_SIZE);
            uds_send_response(sid, resp, 3);
        } else {
            uds_send_negative_response(sid, HPM_UDS_NRC_IMLOIF);
        }
        break;

    /* TransferData */
    case UDS_SID_TRANSFER_DATA:
        if (data_len >= 2) {
            if (data[0] == s_uds_ctx.bsc) {
                /* Send response pending before flash write */
                uint8_t pending[2];
                pending[0] = sid;
                pending[1] = HPM_UDS_NRC_RCR_RP;
                uds_send_response(HPM_UDS_NEGATIVE_RSP, pending, 2);

                /* Write data via OTA pipeline */
                uint32_t data_num = data_len - 1u;
                uint8_t *p_data   = &data[1];

                int write_ret = hpm_ota_auto_write((void *)p_data, data_num, false);
                if (write_ret < 0) {
                    uds_send_negative_response(sid, HPM_UDS_NRC_GPF);
                    break;
                }

                /* Update CRC32 accumulator from received data */
                if (s_uds_ctx.crc_first_block) {
                    s_uds_ctx.app_crc32 = uds_crc32_update(0xFFFFFFFFu, p_data, data_num);
                    s_uds_ctx.crc_first_block = false;
                } else {
                    s_uds_ctx.app_crc32 = uds_crc32_update(s_uds_ctx.app_crc32, p_data, data_num);
                }

                /* Positive response with BSC */
                uds_send_response(sid, &s_uds_ctx.bsc, 1);
                s_uds_ctx.bsc++;
            } else {
                uds_send_negative_response(sid, HPM_UDS_NRC_WBSC);
            }
        } else {
            uds_send_negative_response(sid, HPM_UDS_NRC_IMLOIF);
        }
        break;

    /* RequestTransferExit */
    case UDS_SID_REQUEST_TRANS_EXIT:
        uds_send_response(sid, NULL, 0);
        break;

    /* ControlDTCSetting */
    case UDS_SID_CONTROL_DTC:
        if (data_len >= 1) {
            uds_send_response(sid, data, data_len);
        } else {
            uds_send_negative_response(sid, HPM_UDS_NRC_IMLOIF);
        }
        break;

    default:
        uds_send_negative_response(sid, HPM_UDS_NRC_SNS);
        break;
    }
}

/*----------------------------------------------------------------------------
 * ISO-TP Frame Processing
 *----------------------------------------------------------------------------*/

/**
 * @brief Process an incoming CAN frame through the ISO-TP state machine
 *
 * Handles Single Frame, First Frame, and Consecutive Frame reassembly.
 * On completion, dispatches the full UDS message to uds_service_handler().
 */
static void uds_process_isotp_frame(const uint8_t *data, uint8_t dlc)
{
    uint8_t pci_byte = data[0];
    uint8_t pci_type = (pci_byte >> 4) & 0xFu;

    switch (pci_type) {

    case HPM_UDS_PCI_SF: {
        /* Single Frame: PCI byte contains length */
        uint32_t sf_len = pci_byte & 0xFu;
        if (sf_len >= 1u && sf_len <= (uint32_t)(dlc - 1u) && sf_len <= UDS_SF_MAX_DATA) {
            uint8_t  sid  = data[1];
            uint8_t *sdata = (uint8_t *)&data[2];
            uint32_t sdata_len = sf_len - 1u;
            uds_service_handler(sid, sdata, sdata_len);
        }
        break;
    }

    case HPM_UDS_PCI_FF: {
        /* First Frame of a multi-frame message */
        s_uds_ctx.rx_total_len = ((uint32_t)(pci_byte & 0xFu) << 8u) | (uint32_t)data[1];
        if (s_uds_ctx.rx_total_len < 2u || s_uds_ctx.rx_total_len > UDS_RX_BUF_SIZE) {
            return;
        }
        s_uds_ctx.rx_got_len   = 0;
        s_uds_ctx.rx_cf_sn     = 1u;

        /* Copy data from FF */
        uint32_t ff_data_len = dlc - 2u;
        if (ff_data_len > UDS_FF_MAX_DATA) {
            ff_data_len = UDS_FF_MAX_DATA;
        }
        for (uint32_t i = 0; i < ff_data_len && s_uds_ctx.rx_got_len < s_uds_ctx.rx_total_len; i++) {
            s_uds_ctx.rx_buf[s_uds_ctx.rx_got_len++] = data[2u + i];
        }

        /* Send Flow Control: CTS, BS=0 (no limit), STmin=0 */
        uint8_t fc_buf[3];
        fc_buf[0] = (uint8_t)((HPM_UDS_PCI_FC << 4) | UDS_FC_FS_CTS);
        fc_buf[1] = 0x00u; /* Block Size: no limit */
        fc_buf[2] = 0x00u; /* STmin: no delay */
        uds_can_send(HPM_UDS_RSP_ADDR_ID, fc_buf, 3);
        break;
    }

    case HPM_UDS_PCI_CF: {
        /* Consecutive Frame */
        uint8_t cf_sn = pci_byte & 0xFu;

        if (cf_sn == (s_uds_ctx.rx_cf_sn & 0xFu)) {
            uint32_t cf_data_len = dlc - 1u;
            if (cf_data_len > UDS_CF_MAX_DATA) {
                cf_data_len = UDS_CF_MAX_DATA;
            }
            for (uint32_t i = 0; i < cf_data_len && s_uds_ctx.rx_got_len < s_uds_ctx.rx_total_len; i++) {
                s_uds_ctx.rx_buf[s_uds_ctx.rx_got_len++] = data[1u + i];
            }
            s_uds_ctx.rx_cf_sn++;

            /* Check if all data received */
            if (s_uds_ctx.rx_got_len >= s_uds_ctx.rx_total_len) {
                uint8_t  sid      = s_uds_ctx.rx_buf[0];
                uint8_t *sdata    = &s_uds_ctx.rx_buf[1];
                uint32_t sdata_len = s_uds_ctx.rx_total_len - 1u;
                uds_service_handler(sid, sdata, sdata_len);
            }
        }
        break;
    }

    case HPM_UDS_PCI_FC:
        /* Flow Control: handled in uds_wait_fc() */
        break;

    default:
        break;
    }
}

/*----------------------------------------------------------------------------
 * API Functions
 *----------------------------------------------------------------------------*/

void hpm_uds_init(hpm_uds_send_cb_t  send_cb,
                  hpm_uds_recv_cb_t  recv_cb,
                  hpm_uds_erase_cb_t erase_cb)
{
    memset(&s_uds_ctx, 0, sizeof(s_uds_ctx));

    s_uds_ctx.send_cb  = send_cb;
    s_uds_ctx.recv_cb  = recv_cb;
    s_uds_ctx.erase_cb = erase_cb;

    s_uds_ctx.rx_cf_sn       = 1u;
    s_uds_ctx.bsc            = 1u;
    s_uds_ctx.app_crc32      = 0xFFFFFFFFu;
    s_uds_ctx.crc_first_block = true;
}

void hpm_uds_process_frame(uint32_t can_id, const uint8_t *data, uint8_t dlc)
{
    /* Filter: only process frames addressed to our physical or functional ID */
    if (can_id != HPM_UDS_PHY_ADDR_ID && can_id != HPM_UDS_FUN_ADDR_ID) {
        return;
    }

    /* Minimum length check for normal addressing: PCI byte + at least 1 data byte */
    if (dlc < 2) {
        return;
    }

    uds_process_isotp_frame(data, dlc);
}
