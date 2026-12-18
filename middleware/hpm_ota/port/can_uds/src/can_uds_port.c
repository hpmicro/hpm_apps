/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

/**
 * @file    can_uds_port.c
 * @brief   CAN UDS transport channel port implementation
 *
 * Provides hpm_ota_init() / hpm_ota_polling_handle() for the CAN UDS
 * bootloader channel. Supports both HPM standard CAN (CAN_Type) and
 * M_CAN (MCAN_Type) controllers, auto-detected at compile time.
 *
 * The CAN controller used is BOARD_APP_CAN_BASE defined in the board's
 * board.h. Baudrate is configurable via CONFIG_CAN_UDS_BAUDRATE.
 */

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "board.h"
#include "hpm_uds.h"
#include "hpm_ota.h"
#include "hpm_flash.h"
#include "ota_kconfig.h"
#include "hpm_log.h"
#include "ota_port.h"
#include "hpm_timer.h"

#if defined(HPM_MCAN0)
#include "hpm_mcan_drv.h"
#define CAN_UDS_USE_MCAN 1
#else
#include "hpm_can_drv.h"
#define CAN_UDS_USE_MCAN 0
#endif

/*----------------------------------------------------------------------------
 * CAN Hardware Configuration
 *----------------------------------------------------------------------------*/

/** @brief CAN baudrate for UDS communication (overridable via CMake define) */
#ifndef CONFIG_CAN_UDS_BAUDRATE
#define CONFIG_CAN_UDS_BAUDRATE 500000u
#endif

/** @brief Select CAN FD instead of classic CAN when set to 1. */
#ifndef CONFIG_CAN_UDS_USE_CANFD
#define CONFIG_CAN_UDS_USE_CANFD 0
#endif

/** @brief CAN FD data-phase baudrate. */
#ifndef CONFIG_CAN_UDS_FD_BAUDRATE
#define CONFIG_CAN_UDS_FD_BAUDRATE 2000000u
#endif

/*----------------------------------------------------------------------------
 * Static Variables
 *----------------------------------------------------------------------------*/

#if CAN_UDS_USE_MCAN
static MCAN_Type *can_uds_base = BOARD_APP_CAN_BASE;

/* MCAN message buffer must be placed in AHB SRAM on some SoCs */
#if defined(MCAN_SOC_MSG_BUF_IN_AHB_RAM) && (MCAN_SOC_MSG_BUF_IN_AHB_RAM == 1)
ATTR_PLACE_AT(".ahb_sram") static uint32_t can_uds_mcan_msg_buf[MCAN_MSG_BUF_SIZE_IN_WORDS];
#endif

#else
static CAN_Type  *can_uds_base = BOARD_APP_CAN_BASE;
#endif

/*====================================================================
 * CAN (standard) Hardware Interface
 *====================================================================*/
#if !CAN_UDS_USE_MCAN

static int can_uds_send_frame(uint32_t id, const uint8_t *data, uint8_t len)
{
    can_transmit_buf_t tx_buf;
    hpm_stat_t status;

    memset(&tx_buf, 0, sizeof(tx_buf));
    tx_buf.id           = id;
    tx_buf.dlc          = (len > 8u) ? 8u : len;
    tx_buf.extend_id    = 0;
    tx_buf.remote_frame = 0;
#if CONFIG_CAN_UDS_USE_CANFD
    tx_buf.canfd_frame  = 1;
    tx_buf.bitrate_switch = 1;
#else
    tx_buf.canfd_frame  = 0;
    tx_buf.bitrate_switch = 0;
#endif
    memcpy(tx_buf.data, data, tx_buf.dlc);

    status = can_send_message_blocking(can_uds_base, &tx_buf);
    return (status == status_success) ? 1 : 0;
}

static uint8_t can_uds_recv_frame(uint32_t *id, uint8_t *data)
{
    can_receive_buf_t rx_buf;
    hpm_stat_t status;

    if (!can_is_data_available_in_receive_buffer(can_uds_base)) {
        return 0;
    }

    memset(&rx_buf, 0, sizeof(rx_buf));
    status = can_read_received_message(can_uds_base, &rx_buf);
    if (status != status_success) {
        can_release_receive_buffer(can_uds_base);
        return 0;
    }

    uint8_t len = (rx_buf.dlc > 8u) ? 8u : (uint8_t)rx_buf.dlc;
    *id = rx_buf.id;
    memcpy(data, rx_buf.data, len);
    can_release_receive_buffer(can_uds_base);

    return len;
}

static void can_uds_configure_can(can_config_t *config, can_filter_config_t *filters)
{
    can_get_default_config(config);
    config->baudrate = CONFIG_CAN_UDS_BAUDRATE;
    config->mode     = can_mode_normal;
#if CONFIG_CAN_UDS_USE_CANFD
    config->enable_canfd = true;
    config->baudrate_fd  = CONFIG_CAN_UDS_FD_BAUDRATE;
#endif

    filters[0].index   = 0;
    filters[0].id_mode = can_filter_id_mode_standard_frames;
    filters[0].enable  = true;
    filters[0].code    = HPM_UDS_PHY_ADDR_ID;
    filters[0].mask    = 0;

    filters[1].index   = 1;
    filters[1].id_mode = can_filter_id_mode_standard_frames;
    filters[1].enable  = true;
    filters[1].code    = HPM_UDS_FUN_ADDR_ID;
    filters[1].mask    = 0;

    config->filter_list_num = 2;
    config->filter_list     = filters;
}

static int can_uds_hw_init(void)
{
    can_config_t            can_config;
    static can_filter_config_t can_filters[2];

    board_init_can(can_uds_base);
    uint32_t can_clk_freq = board_init_can_clock(can_uds_base);

    can_uds_configure_can(&can_config, can_filters);

    hpm_stat_t status = can_init(can_uds_base, &can_config, can_clk_freq);
    if (status != status_success) {
        HPM_LOG_ERR("CAN UDS: can init fail:%d\r\n", status);
        return -1;
    }
    return 0;
}

#endif /* !CAN_UDS_USE_MCAN */

/*====================================================================
 * MCAN (M_CAN) Hardware Interface
 *====================================================================*/
#if CAN_UDS_USE_MCAN

static int can_uds_send_frame(uint32_t id, const uint8_t *data, uint8_t len)
{
    mcan_tx_frame_t tx_buf;
    hpm_stat_t status;

    memset(&tx_buf, 0, sizeof(tx_buf));
    tx_buf.std_id     = id;
    tx_buf.dlc        = (len > 8u) ? 8u : len;
    tx_buf.use_ext_id = 0;
    tx_buf.rtr        = 0;
#if CONFIG_CAN_UDS_USE_CANFD
    tx_buf.canfd_frame    = 1;
    tx_buf.bitrate_switch = 1;
#else
    tx_buf.canfd_frame    = 0;
    tx_buf.bitrate_switch = 0;
#endif
    memcpy(tx_buf.data_8, data, tx_buf.dlc);

    status = mcan_transmit_blocking(can_uds_base, &tx_buf);
    return (status == status_success) ? 1 : 0;
}

static uint8_t can_uds_recv_frame(uint32_t *id, uint8_t *data)
{
    mcan_rx_message_t rx_buf;
    hpm_stat_t status;

    if (!mcan_is_interrupt_flag_set(can_uds_base, MCAN_INT_RXFIFO0_NEW_MSG)) {
        return 0;
    }

    memset(&rx_buf, 0, sizeof(rx_buf));
    status = mcan_read_rxfifo(can_uds_base, 0, &rx_buf);
    if (status != status_success) {
        mcan_clear_interrupt_flags(can_uds_base, MCAN_INT_RXFIFO0_NEW_MSG);
        return 0;
    }

    mcan_clear_interrupt_flags(can_uds_base, MCAN_INT_RXFIFO0_NEW_MSG);

    uint8_t len = (rx_buf.dlc > 8u) ? 8u : (uint8_t)rx_buf.dlc;
    *id = rx_buf.std_id;
    memcpy(data, rx_buf.data_8, len);
    return len;
}

static void can_uds_configure_mcan_filters(mcan_all_filters_config_t *all_filters,
                                           mcan_filter_elem_t *filter_elems)
{
    memset(all_filters, 0, sizeof(*all_filters));
    memset(filter_elems, 0, sizeof(mcan_filter_elem_t));

    /* Global filter: reject non-matching standard frames */
    all_filters->global_filter_config.accept_non_matching_std_frame_option =
        MCAN_ACCEPT_NON_MATCHING_FRAME_OPTION_REJECT;
    all_filters->global_filter_config.accept_non_matching_ext_frame_option =
        MCAN_ACCEPT_NON_MATCHING_FRAME_OPTION_REJECT;
    all_filters->global_filter_config.reject_remote_std_frame = true;
    all_filters->global_filter_config.reject_remote_ext_frame = true;

    /* Filter 0: match physical address 0x700 → store in RXFIFO0 */
    filter_elems[0].filter_type   = MCAN_FILTER_TYPE_SPECIFIED_ID_FILTER;
    filter_elems[0].filter_config = MCAN_FILTER_ELEM_CFG_STORE_IN_RX_FIFO0_IF_MATCH;
    filter_elems[0].can_id_type   = MCAN_CAN_ID_TYPE_STANDARD;
    filter_elems[0].id1           = HPM_UDS_PHY_ADDR_ID;
    filter_elems[0].id2           = HPM_UDS_FUN_ADDR_ID;

    all_filters->std_id_filter_list.mcan_filter_elem_count = 1;
    all_filters->std_id_filter_list.filter_elem_list       = filter_elems;
    all_filters->ext_id_filter_list.mcan_filter_elem_count = 0;
}

static int can_uds_hw_init(void)
{
    mcan_config_t mcan_config;
    hpm_stat_t status;

#if defined(MCAN_SOC_MSG_BUF_IN_AHB_RAM) && (MCAN_SOC_MSG_BUF_IN_AHB_RAM == 1)
    {
        mcan_msg_buf_attr_t attr = {
            .ram_base = (uint32_t)&can_uds_mcan_msg_buf,
            .ram_size = sizeof(can_uds_mcan_msg_buf)
        };
        status = mcan_set_msg_buf_attr(can_uds_base, &attr);
        if (status != status_success) {
            HPM_LOG_ERR("CAN UDS: mcan set msg buf attr fail:%d\r\n", status);
            return -1;
        }
    }
#endif

    board_init_can(can_uds_base);
    uint32_t can_clk_freq = board_init_can_clock(can_uds_base);

    static mcan_filter_elem_t mcan_filter_elems[1];
    mcan_get_default_config(can_uds_base, &mcan_config);
    mcan_config.baudrate = CONFIG_CAN_UDS_BAUDRATE;
    mcan_config.mode     = mcan_mode_normal;
#if CONFIG_CAN_UDS_USE_CANFD
    mcan_config.enable_canfd = true;
    mcan_config.baudrate_fd  = CONFIG_CAN_UDS_FD_BAUDRATE;
#endif
    can_uds_configure_mcan_filters(&mcan_config.all_filters_config, mcan_filter_elems);

    status = mcan_init(can_uds_base, &mcan_config, can_clk_freq);
    if (status != status_success) {
        HPM_LOG_ERR("CAN UDS: mcan init fail:%d\r\n", status);
        return -1;
    }
    return 0;
}

#endif /* CAN_UDS_USE_MCAN */

/*====================================================================
 * Shared Erase / Port API
 *====================================================================*/

/**
 * @brief Erase the user application flash area
 *
 * Erases from APP1 start through the end of APP2 area.
 *
 * @return 0 on success, non-zero on failure
 */
static int can_uds_erase_app(void)
{
    uint32_t erase_start = FLASH_USER_APP1_ADDR;
    uint32_t erase_len;

#if defined(FLASH_USER_APP2_ADDR)
    erase_len = (FLASH_USER_APP2_ADDR - FLASH_USER_APP1_ADDR) + FLASH_USER_APP2_SIZE;
#else
    erase_len = FLASH_USER_APP1_SIZE;
#endif

    HPM_LOG_INFO("CAN UDS: erase flash 0x%08x len:%d\r\n", erase_start, erase_len);
    return hpm_flash_erase(erase_start, erase_len);
}

int hpm_ota_init(void)
{
    /* Initialize flash */
    int ret = hpm_flash_init();
    if (ret != 0) {
        HPM_LOG_ERR("CAN UDS: flash init fail:%d\r\n", ret);
        while (1) {
        }
    }

    /* Initialize CAN hardware */
    ret = can_uds_hw_init();
    if (ret != 0) {
        HPM_LOG_ERR("CAN UDS: hw init fail:%d\r\n", ret);
        while (1) {
        }
    }

    /* Initialize UDS protocol engine */
    hpm_timer_init();
    hpm_uds_init(can_uds_send_frame, can_uds_recv_frame, can_uds_erase_app);

    HPM_LOG_INFO("CAN UDS: init done, type=%s baudrate=%d\r\n",
                 CAN_UDS_USE_MCAN ? "mcan" : "can",
                 CONFIG_CAN_UDS_BAUDRATE);

    return 0;
}

void hpm_ota_polling_handle(void)
{
    uint32_t can_id;
    uint8_t  can_data[8];
    uint8_t  dlc;

    dlc = can_uds_recv_frame(&can_id, can_data);
    if (dlc > 0) {
        hpm_uds_process_frame(can_id, can_data, dlc);
    }
}
