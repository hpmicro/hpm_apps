/*
 * Copyright (c) 2021-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#ifndef LWIP_H
#define LWIP_H

/* Includes ------------------------------------------------------------------*/
#include "board.h"
#include "hpm_enet_drv.h"
#include "hpm_l1c_drv.h"
/* Exported Macros------------------------------------------------------------*/
#if defined(RGMII) && RGMII
#define ENET_INF_TYPE       enet_inf_rgmii
#define ENET                BOARD_ENET_RGMII
#elif defined(RMII) && RMII
#define ENET_INF_TYPE       enet_inf_rmii
#define ENET                BOARD_ENET_RMII
#endif

#define ENET_TX_BUFF_COUNT  (10U)
#define ENET_RX_BUFF_COUNT  (20U)
#define ENET_TX_BUFF_SIZE   (1536U)
#define ENET_RX_BUFF_SIZE   (1536U)

/*
 * NOTE: the lwIP port objects (desc / mac / rx_flag) are declared by the SDK,
 * in samples/lwip/common/single/common.h. They must not be re-declared here:
 * the SDK port covers LWIP_NETIF_COUNT interfaces, so they are arrays
 * (enet_desc_t desc[], uint8_t mac[][ENET_MAC_SIZE], bool rx_flag[]),
 * which conflicts with the single-instance declarations this header used to
 * carry for SDK <= 1.12.x.
 */
#endif /* LWIP_H */
