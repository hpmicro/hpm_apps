/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

 /*
 * Copyright (c) 2023 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#include <stdio.h>
#include "board.h"
#ifdef HPMSOC_HAS_HPMSDK_GPTMRV2
#include "hpm_gptmrv2_drv.h"
#else
#include "hpm_gptmr_drv.h"
#endif
#ifdef HPMSOC_HAS_HPMSDK_DMAV2
#include "hpm_dmav2_drv.h"
#else
#include "hpm_dma_drv.h"
#endif
#include "hpm_clock_drv.h"
#include "hpm_spi_drv.h"
#include "hpm_pwm_drv.h"
#include "hpm_gpio_drv.h"
#include "esc_dshot.h"

/*
 * 4-channel DShot symmetric mapping (TRGM order: 12, 10, 6, 1):
 *
 *   [0] (S1): TRGM_P_12 → GPTMR0 CH2 + SPI0  → HDMA0 CH0(ctrl)/CH1(data)
 *   [1] (S2): TRGM_P_10 → GPTMR0 CH3 + SPI3  → HDMA0 CH2(ctrl)/CH3(data)
 *   [2] (S3): TRGM_P_06 → GPTMR1 CH2 + SPI1  → HDMA1 CH0(ctrl)/CH1(data)
 *   [3] (S4): TRGM_P_01 → GPTMR1 CH3 + SPI2  → HDMA1 CH2(ctrl)/CH3(data)
 */

ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) volatile uint32_t receive_buff[4][2];

ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) uint32_t start_timer_dma_trigger_data[1] = {0x800004A4};
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) uint32_t stop_timer_dma_trigger_data[1] = {0x80000000};
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) uint32_t start_timer_cmp0_dma_trigger_data[1] = {0x80000520};
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) uint32_t set_ioc_spi_mode_data[1] = {5};
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) uint32_t set_ioc_trgm_mode_data[1] = {17};
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) uint32_t start_spi_recv_data[1] = {0xff};

/* ---- 4-motor linked descriptors ---- */
/* Control chain per motor: IOC → stop_timer → start_timer → start_spi_recv → loop */
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) static dma_linked_descriptor_t set_ioc_spi_mode_ll[4] = {0};
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) static dma_linked_descriptor_t stop_timer_cap_dma_trigger_ll[4] = {0};
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) static dma_linked_descriptor_t start_timer_cap_dma_trigger_ll[4] = {0};
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) static dma_linked_descriptor_t start_spi_recv_data_ll[4] = {0};

/* Data chain per motor [motor][a/b]: 4 motors × 2 a/b ping-pong = 8 descriptors */
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) static dma_linked_descriptor_t set_ioc_trgm_mode_ll[4][2] = {0};
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) static dma_linked_descriptor_t start_timer_cmp0_dma_ll[4][2] = {0};
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32) static dma_linked_descriptor_t set_spi_a_b_ll[4][2] = {0};

/* Per-motor: track which a/b descriptor DMA is currently pointing to */
uint32_t a_b_addr[4] = {0};

int16_t esc_dshot_process(uint32_t data)
{
    uint32_t value = data >> 1;
    uint16_t dshot_data = 0;
    for (uint16_t i = 0, j = 0; i < 32; i += 2, j++)
    {
            if ((value >> i) & 0x1)  dshot_data |= 1 << j;
    }

    uint8_t crc0 = (dshot_data >> 12) & 0xf;
    uint8_t crc1 = (dshot_data >> 8)  & 0xf;
    uint8_t crc2 = (dshot_data >> 4)  & 0xf;
    uint8_t received_crc = dshot_data & 0xf;

    if ((crc0 ^ crc1 ^ crc2) == received_crc) {
        return dshot_data;    /* CRC pass → return decoded frame */
    }
    return -1;                /* CRC fail */
}

int16_t esc_dshot_get(uint8_t motor)
{
    switch (motor) {
    case 0:
        /* Motor 0: HDMA0 CH1 data channel */
        if (a_b_addr[0] == HPM_HDMA0->CHCTRL[1].LLPOINTER)
            return esc_dshot_process(receive_buff[0][1]);
        else
            return esc_dshot_process(receive_buff[0][0]);
    case 1:
        /* Motor 1: HDMA0 CH3 data channel */
        if (a_b_addr[1] == HPM_HDMA0->CHCTRL[3].LLPOINTER)
            return esc_dshot_process(receive_buff[1][1]);
        else
            return esc_dshot_process(receive_buff[1][0]);
    case 2:
        /* Motor 2: HDMA1 CH1 data channel */
        if (a_b_addr[2] == HPM_HDMA1->CHCTRL[1].LLPOINTER)
            return esc_dshot_process(receive_buff[2][1]);
        else
            return esc_dshot_process(receive_buff[2][0]);
    case 3:
        /* Motor 3: HDMA1 CH3 data channel */
        if (a_b_addr[3] == HPM_HDMA1->CHCTRL[3].LLPOINTER)
            return esc_dshot_process(receive_buff[3][1]);
        else
            return esc_dshot_process(receive_buff[3][0]);
    default:
        return -1;
    }
}

/* ---- Motor 1 (S1): TRGM_P_12 / GPTMR0 CH2 / SPI0 / HDMA0 CH0,CH1 ---- */
static void esc_dshot_init_motor1(void)
{
    /* Track set_spi_a_b_ll[0][0] as the "A" descriptor */
    a_b_addr[0] = (uint32_t)&set_spi_a_b_ll[0][0];

    /* ---- Control chain (HDMA0 CH0): IOC → stop_timer → start_timer → start_spi_recv → loop ---- */
    set_ioc_spi_mode_ll[0].ctrl       = 0x48A01F;
    set_ioc_spi_mode_ll[0].trans_size = 1;
    set_ioc_spi_mode_ll[0].src_addr   = (uint32_t)&set_ioc_spi_mode_data[0];
    set_ioc_spi_mode_ll[0].req_ctrl   = 0;
    set_ioc_spi_mode_ll[0].dst_addr   = 0xF4040060;
    set_ioc_spi_mode_ll[0].swap_table = 0;
    set_ioc_spi_mode_ll[0].linked_ptr = (uint32_t)&stop_timer_cap_dma_trigger_ll[0];
    set_ioc_spi_mode_ll[0].reserved0  = 0;

    stop_timer_cap_dma_trigger_ll[0].ctrl       = 0x48A01F;
    stop_timer_cap_dma_trigger_ll[0].trans_size = 1;
    stop_timer_cap_dma_trigger_ll[0].src_addr   = (uint32_t)&stop_timer_dma_trigger_data[0];
    stop_timer_cap_dma_trigger_ll[0].req_ctrl   = 0;
    stop_timer_cap_dma_trigger_ll[0].dst_addr   = 0xF0000080; /* GPTMR0 CH2 CR */
    stop_timer_cap_dma_trigger_ll[0].swap_table = 0;
    stop_timer_cap_dma_trigger_ll[0].linked_ptr = (uint32_t)&start_timer_cap_dma_trigger_ll[0];
    stop_timer_cap_dma_trigger_ll[0].reserved0  = 0;

    start_timer_cap_dma_trigger_ll[0].ctrl       = 0x4AA01F;
    start_timer_cap_dma_trigger_ll[0].trans_size = 1;
    start_timer_cap_dma_trigger_ll[0].src_addr   = (uint32_t)&start_timer_dma_trigger_data[0];
    start_timer_cap_dma_trigger_ll[0].req_ctrl   = 0;
    start_timer_cap_dma_trigger_ll[0].dst_addr   = 0xF0000080; /* GPTMR0 CH2 CR */
    start_timer_cap_dma_trigger_ll[0].swap_table = 0;
    start_timer_cap_dma_trigger_ll[0].linked_ptr = (uint32_t)&start_spi_recv_data_ll[0];
    start_timer_cap_dma_trigger_ll[0].reserved0  = 0;

    start_spi_recv_data_ll[0].ctrl       = 0x4AA01F;
    start_spi_recv_data_ll[0].trans_size = 1;
    start_spi_recv_data_ll[0].src_addr   = (uint32_t)&start_spi_recv_data[0];
    start_spi_recv_data_ll[0].req_ctrl   = 0;
    start_spi_recv_data_ll[0].dst_addr   = 0xF0070024; /* SPI0 CMD */
    start_spi_recv_data_ll[0].swap_table = 0;
    start_spi_recv_data_ll[0].linked_ptr = (uint32_t)&set_ioc_spi_mode_ll[0];
    start_spi_recv_data_ll[0].reserved0  = 0;

    /* DMA control channel: HDMA0 CH0, MUX0 = GPTMR0_2 */
    HPM_HDMA0->CHCTRL[0].LLPOINTER   = (uint32_t)&set_ioc_spi_mode_ll[0];
    HPM_HDMA0->CHCTRL[0].DSTADDR     = 0xF0070024; /* SPI0 CMD */
    HPM_HDMA0->CHCTRL[0].CHANREQCTRL = 0;
    HPM_HDMA0->CHCTRL[0].SRCADDR     = (uint32_t)&start_spi_recv_data[0];
    HPM_HDMA0->CHCTRL[0].TRANSIZE    = 1;
    HPM_HDMA0->CHCTRL[0].CTRL        = 0x4AA01F;

    /* ---- Data chain (HDMA0 CH1): a/b ping-pong 6-descriptor ring ---- */
    /* Path A: set_ioc_trgm → start_cmp0 → spi_recv_to_buff_B → cross to path B */
    set_ioc_trgm_mode_ll[0][0].ctrl       = 0x48A01F;
    set_ioc_trgm_mode_ll[0][0].trans_size = 1;
    set_ioc_trgm_mode_ll[0][0].src_addr   = (uint32_t)&set_ioc_trgm_mode_data[0];
    set_ioc_trgm_mode_ll[0][0].req_ctrl   = 0;
    set_ioc_trgm_mode_ll[0][0].dst_addr   = 0xF4040060;
    set_ioc_trgm_mode_ll[0][0].swap_table = 0;
    set_ioc_trgm_mode_ll[0][0].linked_ptr = (uint32_t)&start_timer_cmp0_dma_ll[0][0];
    set_ioc_trgm_mode_ll[0][0].reserved0  = 0;

    start_timer_cmp0_dma_ll[0][0].ctrl       = 0x48A01F;
    start_timer_cmp0_dma_ll[0][0].trans_size = 1;
    start_timer_cmp0_dma_ll[0][0].src_addr   = (uint32_t)&start_timer_cmp0_dma_trigger_data[0];
    start_timer_cmp0_dma_ll[0][0].req_ctrl   = 0;
    start_timer_cmp0_dma_ll[0][0].dst_addr   = 0xF0000080; /* GPTMR0 CH2 CR */
    start_timer_cmp0_dma_ll[0][0].swap_table = 0;
    start_timer_cmp0_dma_ll[0][0].linked_ptr = (uint32_t)&set_spi_a_b_ll[0][1]; /* → buffer B */
    start_timer_cmp0_dma_ll[0][0].reserved0  = 0;

    set_spi_a_b_ll[0][1].ctrl       = 0x4AA01F;
    set_spi_a_b_ll[0][1].trans_size = 1;
    set_spi_a_b_ll[0][1].src_addr   = (uint32_t)&HPM_SPI0->DATA;
    set_spi_a_b_ll[0][1].req_ctrl   = 0x01010000;
    set_spi_a_b_ll[0][1].dst_addr   = (uint32_t)&receive_buff[0][1]; /* → buff[0][1] */
    set_spi_a_b_ll[0][1].swap_table = 0;
    set_spi_a_b_ll[0][1].linked_ptr = (uint32_t)&set_ioc_trgm_mode_ll[0][1]; /* → path B */
    set_spi_a_b_ll[0][1].reserved0  = 0;

    /* Path B: set_ioc_trgm → start_cmp0 → spi_recv_to_buff_A → cross to path A */
    set_ioc_trgm_mode_ll[0][1].ctrl       = 0x48A01F;
    set_ioc_trgm_mode_ll[0][1].trans_size = 1;
    set_ioc_trgm_mode_ll[0][1].src_addr   = (uint32_t)&set_ioc_trgm_mode_data[0];
    set_ioc_trgm_mode_ll[0][1].req_ctrl   = 0;
    set_ioc_trgm_mode_ll[0][1].dst_addr   = 0xF4040060;
    set_ioc_trgm_mode_ll[0][1].swap_table = 0;
    set_ioc_trgm_mode_ll[0][1].linked_ptr = (uint32_t)&start_timer_cmp0_dma_ll[0][1];
    set_ioc_trgm_mode_ll[0][1].reserved0  = 0;

    start_timer_cmp0_dma_ll[0][1].ctrl       = 0x48A01F;
    start_timer_cmp0_dma_ll[0][1].trans_size = 1;
    start_timer_cmp0_dma_ll[0][1].src_addr   = (uint32_t)&start_timer_cmp0_dma_trigger_data[0];
    start_timer_cmp0_dma_ll[0][1].req_ctrl   = 0;
    start_timer_cmp0_dma_ll[0][1].dst_addr   = 0xF0000080; /* GPTMR0 CH2 CR */
    start_timer_cmp0_dma_ll[0][1].swap_table = 0;
    start_timer_cmp0_dma_ll[0][1].linked_ptr = (uint32_t)&set_spi_a_b_ll[0][0]; /* → buffer A */
    start_timer_cmp0_dma_ll[0][1].reserved0  = 0;

    set_spi_a_b_ll[0][0].ctrl       = 0x4AA01F;
    set_spi_a_b_ll[0][0].trans_size = 1;
    set_spi_a_b_ll[0][0].src_addr   = (uint32_t)&HPM_SPI0->DATA;
    set_spi_a_b_ll[0][0].req_ctrl   = 0x01010000;
    set_spi_a_b_ll[0][0].dst_addr   = (uint32_t)&receive_buff[0][0]; /* → buff[0][0] */
    set_spi_a_b_ll[0][0].swap_table = 0;
    set_spi_a_b_ll[0][0].linked_ptr = (uint32_t)&set_ioc_trgm_mode_ll[0][0]; /* → path A */
    set_spi_a_b_ll[0][0].reserved0  = 0;

    /* DMA data channel: HDMA0 CH1, MUX1 = SPI0_RX */
    HPM_HDMA0->CHCTRL[1].LLPOINTER   = (uint32_t)&set_ioc_trgm_mode_ll[0][0];
    HPM_HDMA0->CHCTRL[1].DSTADDR     = (uint32_t)&receive_buff[0][0];
    HPM_HDMA0->CHCTRL[1].CHANREQCTRL = 1 << 24 | 1 << 16;
    HPM_HDMA0->CHCTRL[1].SRCADDR     = (uint32_t)&HPM_SPI0->DATA;
    HPM_HDMA0->CHCTRL[1].TRANSIZE    = 1;
    HPM_HDMA0->CHCTRL[1].CTRL        = 0x4AA01F;
}

/* ---- Motor 2 (S2): TRGM_P_10 / GPTMR0 CH3 / SPI3 / HDMA0 CH2,CH3 ---- */
static void esc_dshot_init_motor2(void)
{
    a_b_addr[1] = (uint32_t)&set_spi_a_b_ll[1][0];

    /* ---- Control chain (HDMA0 CH2) ---- */
    set_ioc_spi_mode_ll[1].ctrl       = 0x48A01F;
    set_ioc_spi_mode_ll[1].trans_size = 1;
    set_ioc_spi_mode_ll[1].src_addr   = (uint32_t)&set_ioc_spi_mode_data[0];
    set_ioc_spi_mode_ll[1].req_ctrl   = 0;
    set_ioc_spi_mode_ll[1].dst_addr   = 0xF4040150;
    set_ioc_spi_mode_ll[1].swap_table = 0;
    set_ioc_spi_mode_ll[1].linked_ptr = (uint32_t)&stop_timer_cap_dma_trigger_ll[1];
    set_ioc_spi_mode_ll[1].reserved0  = 0;

    stop_timer_cap_dma_trigger_ll[1].ctrl       = 0x48A01F;
    stop_timer_cap_dma_trigger_ll[1].trans_size = 1;
    stop_timer_cap_dma_trigger_ll[1].src_addr   = (uint32_t)&stop_timer_dma_trigger_data[0];
    stop_timer_cap_dma_trigger_ll[1].req_ctrl   = 0;
    stop_timer_cap_dma_trigger_ll[1].dst_addr   = 0xF00000C0; /* GPTMR0 CH3 CR */
    stop_timer_cap_dma_trigger_ll[1].swap_table = 0;
    stop_timer_cap_dma_trigger_ll[1].linked_ptr = (uint32_t)&start_timer_cap_dma_trigger_ll[1];
    stop_timer_cap_dma_trigger_ll[1].reserved0  = 0;

    start_timer_cap_dma_trigger_ll[1].ctrl       = 0x4AA01F;
    start_timer_cap_dma_trigger_ll[1].trans_size = 1;
    start_timer_cap_dma_trigger_ll[1].src_addr   = (uint32_t)&start_timer_dma_trigger_data[0];
    start_timer_cap_dma_trigger_ll[1].req_ctrl   = 0x02020000;
    start_timer_cap_dma_trigger_ll[1].dst_addr   = 0xF00000C0; /* GPTMR0 CH3 CR */
    start_timer_cap_dma_trigger_ll[1].swap_table = 0;
    start_timer_cap_dma_trigger_ll[1].linked_ptr = (uint32_t)&start_spi_recv_data_ll[1];
    start_timer_cap_dma_trigger_ll[1].reserved0  = 0;

    start_spi_recv_data_ll[1].ctrl       = 0x4AA01F;
    start_spi_recv_data_ll[1].trans_size = 1;
    start_spi_recv_data_ll[1].src_addr   = (uint32_t)&start_spi_recv_data[0];
    start_spi_recv_data_ll[1].req_ctrl   = 0x02020000;
    start_spi_recv_data_ll[1].dst_addr   = 0xF007C024; /* SPI3 CMD */
    start_spi_recv_data_ll[1].swap_table = 0;
    start_spi_recv_data_ll[1].linked_ptr = (uint32_t)&set_ioc_spi_mode_ll[1];
    start_spi_recv_data_ll[1].reserved0  = 0;

    /* DMA control channel: HDMA0 CH2, MUX2 = GPTMR0_3 */
    HPM_HDMA0->CHCTRL[2].LLPOINTER   = (uint32_t)&set_ioc_spi_mode_ll[1];
    HPM_HDMA0->CHCTRL[2].DSTADDR     = 0xF007C024; /* SPI3 CMD */
    HPM_HDMA0->CHCTRL[2].CHANREQCTRL = 2 << 24 | 2 << 16;
    HPM_HDMA0->CHCTRL[2].SRCADDR     = (uint32_t)&start_spi_recv_data[0];
    HPM_HDMA0->CHCTRL[2].TRANSIZE    = 1;
    HPM_HDMA0->CHCTRL[2].CTRL        = 0x4AA01F;

    /* ---- Data chain (HDMA0 CH3): a/b ping-pong ---- */
    /* Path A */
    set_ioc_trgm_mode_ll[1][0].ctrl       = 0x48A01F;
    set_ioc_trgm_mode_ll[1][0].trans_size = 1;
    set_ioc_trgm_mode_ll[1][0].src_addr   = (uint32_t)&set_ioc_trgm_mode_data[0];
    set_ioc_trgm_mode_ll[1][0].req_ctrl   = 0;
    set_ioc_trgm_mode_ll[1][0].dst_addr   = 0xF4040150;
    set_ioc_trgm_mode_ll[1][0].swap_table = 0;
    set_ioc_trgm_mode_ll[1][0].linked_ptr = (uint32_t)&start_timer_cmp0_dma_ll[1][0];
    set_ioc_trgm_mode_ll[1][0].reserved0  = 0;

    start_timer_cmp0_dma_ll[1][0].ctrl       = 0x48A01F;
    start_timer_cmp0_dma_ll[1][0].trans_size = 1;
    start_timer_cmp0_dma_ll[1][0].src_addr   = (uint32_t)&start_timer_cmp0_dma_trigger_data[0];
    start_timer_cmp0_dma_ll[1][0].req_ctrl   = 0;
    start_timer_cmp0_dma_ll[1][0].dst_addr   = 0xF00000C0; /* GPTMR0 CH3 CR */
    start_timer_cmp0_dma_ll[1][0].swap_table = 0;
    start_timer_cmp0_dma_ll[1][0].linked_ptr = (uint32_t)&set_spi_a_b_ll[1][1];
    start_timer_cmp0_dma_ll[1][0].reserved0  = 0;

    set_spi_a_b_ll[1][1].ctrl       = 0x4AA01F;
    set_spi_a_b_ll[1][1].trans_size = 1;
    set_spi_a_b_ll[1][1].src_addr   = (uint32_t)&HPM_SPI3->DATA;
    set_spi_a_b_ll[1][1].req_ctrl   = 0x03030000;
    set_spi_a_b_ll[1][1].dst_addr   = (uint32_t)&receive_buff[1][1];
    set_spi_a_b_ll[1][1].swap_table = 0;
    set_spi_a_b_ll[1][1].linked_ptr = (uint32_t)&set_ioc_trgm_mode_ll[1][1];
    set_spi_a_b_ll[1][1].reserved0  = 0;

    /* Path B */
    set_ioc_trgm_mode_ll[1][1].ctrl       = 0x48A01F;
    set_ioc_trgm_mode_ll[1][1].trans_size = 1;
    set_ioc_trgm_mode_ll[1][1].src_addr   = (uint32_t)&set_ioc_trgm_mode_data[0];
    set_ioc_trgm_mode_ll[1][1].req_ctrl   = 0;
    set_ioc_trgm_mode_ll[1][1].dst_addr   = 0xF4040150;
    set_ioc_trgm_mode_ll[1][1].swap_table = 0;
    set_ioc_trgm_mode_ll[1][1].linked_ptr = (uint32_t)&start_timer_cmp0_dma_ll[1][1];
    set_ioc_trgm_mode_ll[1][1].reserved0  = 0;

    start_timer_cmp0_dma_ll[1][1].ctrl       = 0x48A01F;
    start_timer_cmp0_dma_ll[1][1].trans_size = 1;
    start_timer_cmp0_dma_ll[1][1].src_addr   = (uint32_t)&start_timer_cmp0_dma_trigger_data[0];
    start_timer_cmp0_dma_ll[1][1].req_ctrl   = 0;
    start_timer_cmp0_dma_ll[1][1].dst_addr   = 0xF00000C0; /* GPTMR0 CH3 CR */
    start_timer_cmp0_dma_ll[1][1].swap_table = 0;
    start_timer_cmp0_dma_ll[1][1].linked_ptr = (uint32_t)&set_spi_a_b_ll[1][0];
    start_timer_cmp0_dma_ll[1][1].reserved0  = 0;

    set_spi_a_b_ll[1][0].ctrl       = 0x4AA01F;
    set_spi_a_b_ll[1][0].trans_size = 1;
    set_spi_a_b_ll[1][0].src_addr   = (uint32_t)&HPM_SPI3->DATA;
    set_spi_a_b_ll[1][0].req_ctrl   = 0x03030000;
    set_spi_a_b_ll[1][0].dst_addr   = (uint32_t)&receive_buff[1][0];
    set_spi_a_b_ll[1][0].swap_table = 0;
    set_spi_a_b_ll[1][0].linked_ptr = (uint32_t)&set_ioc_trgm_mode_ll[1][0];
    set_spi_a_b_ll[1][0].reserved0  = 0;

    /* DMA data channel: HDMA0 CH3, MUX3 = SPI3_RX */
    HPM_HDMA0->CHCTRL[3].LLPOINTER   = (uint32_t)&set_ioc_trgm_mode_ll[1][0];
    HPM_HDMA0->CHCTRL[3].DSTADDR     = (uint32_t)&receive_buff[1][0];
    HPM_HDMA0->CHCTRL[3].CHANREQCTRL = 3 << 24 | 3 << 16;
    HPM_HDMA0->CHCTRL[3].SRCADDR     = (uint32_t)&HPM_SPI3->DATA;
    HPM_HDMA0->CHCTRL[3].TRANSIZE    = 1;
    HPM_HDMA0->CHCTRL[3].CTRL        = 0x4AA01F;
}

/* ---- Motor 3 (S3): TRGM_P_06 / GPTMR1 CH2 / SPI1 / HDMA1 CH0,CH1 ---- */
static void esc_dshot_init_motor3(void)
{
    a_b_addr[2] = (uint32_t)&set_spi_a_b_ll[2][0];

    /* ---- Control chain (HDMA1 CH0) ---- */
    set_ioc_spi_mode_ll[2].ctrl       = 0x48A01F;
    set_ioc_spi_mode_ll[2].trans_size = 1;
    set_ioc_spi_mode_ll[2].src_addr   = (uint32_t)&set_ioc_spi_mode_data[0];
    set_ioc_spi_mode_ll[2].req_ctrl   = 0;
    set_ioc_spi_mode_ll[2].dst_addr   = 0xF4040130;
    set_ioc_spi_mode_ll[2].swap_table = 0;
    set_ioc_spi_mode_ll[2].linked_ptr = (uint32_t)&stop_timer_cap_dma_trigger_ll[2];
    set_ioc_spi_mode_ll[2].reserved0  = 0;

    stop_timer_cap_dma_trigger_ll[2].ctrl       = 0x48A01F;
    stop_timer_cap_dma_trigger_ll[2].trans_size = 1;
    stop_timer_cap_dma_trigger_ll[2].src_addr   = (uint32_t)&stop_timer_dma_trigger_data[0];
    stop_timer_cap_dma_trigger_ll[2].req_ctrl   = 0;
    stop_timer_cap_dma_trigger_ll[2].dst_addr   = 0xF0004080; /* GPTMR1 CH2 CR */
    stop_timer_cap_dma_trigger_ll[2].swap_table = 0;
    stop_timer_cap_dma_trigger_ll[2].linked_ptr = (uint32_t)&start_timer_cap_dma_trigger_ll[2];
    stop_timer_cap_dma_trigger_ll[2].reserved0  = 0;

    start_timer_cap_dma_trigger_ll[2].ctrl       = 0x4AA01F;
    start_timer_cap_dma_trigger_ll[2].trans_size = 1;
    start_timer_cap_dma_trigger_ll[2].src_addr   = (uint32_t)&start_timer_dma_trigger_data[0];
    start_timer_cap_dma_trigger_ll[2].req_ctrl   = 0;
    start_timer_cap_dma_trigger_ll[2].dst_addr   = 0xF0004080; /* GPTMR1 CH2 CR */
    start_timer_cap_dma_trigger_ll[2].swap_table = 0;
    start_timer_cap_dma_trigger_ll[2].linked_ptr = (uint32_t)&start_spi_recv_data_ll[2];
    start_timer_cap_dma_trigger_ll[2].reserved0  = 0;

    start_spi_recv_data_ll[2].ctrl       = 0x4AA01F;
    start_spi_recv_data_ll[2].trans_size = 1;
    start_spi_recv_data_ll[2].src_addr   = (uint32_t)&start_spi_recv_data[0];
    start_spi_recv_data_ll[2].req_ctrl   = 0;
    start_spi_recv_data_ll[2].dst_addr   = 0xF0074024; /* SPI1 CMD */
    start_spi_recv_data_ll[2].swap_table = 0;
    start_spi_recv_data_ll[2].linked_ptr = (uint32_t)&set_ioc_spi_mode_ll[2];
    start_spi_recv_data_ll[2].reserved0  = 0;

    /* DMA control channel: HDMA1 CH0, MUX0 = GPTMR1_3 */
    HPM_HDMA1->CHCTRL[0].LLPOINTER   = (uint32_t)&set_ioc_spi_mode_ll[2];
    HPM_HDMA1->CHCTRL[0].DSTADDR     = 0xF0074024; /* SPI1 CMD */
    HPM_HDMA1->CHCTRL[0].CHANREQCTRL = 0;
    HPM_HDMA1->CHCTRL[0].SRCADDR     = (uint32_t)&start_spi_recv_data[0];
    HPM_HDMA1->CHCTRL[0].TRANSIZE    = 1;
    HPM_HDMA1->CHCTRL[0].CTRL        = 0x4AA01F;

    /* ---- Data chain (HDMA1 CH1): a/b ping-pong ---- */
    /* Path A */
    set_ioc_trgm_mode_ll[2][0].ctrl       = 0x48A01F;
    set_ioc_trgm_mode_ll[2][0].trans_size = 1;
    set_ioc_trgm_mode_ll[2][0].src_addr   = (uint32_t)&set_ioc_trgm_mode_data[0];
    set_ioc_trgm_mode_ll[2][0].req_ctrl   = 0;
    set_ioc_trgm_mode_ll[2][0].dst_addr   = 0xF4040130;
    set_ioc_trgm_mode_ll[2][0].swap_table = 0;
    set_ioc_trgm_mode_ll[2][0].linked_ptr = (uint32_t)&start_timer_cmp0_dma_ll[2][0];
    set_ioc_trgm_mode_ll[2][0].reserved0  = 0;

    start_timer_cmp0_dma_ll[2][0].ctrl       = 0x48A01F;
    start_timer_cmp0_dma_ll[2][0].trans_size = 1;
    start_timer_cmp0_dma_ll[2][0].src_addr   = (uint32_t)&start_timer_cmp0_dma_trigger_data[0];
    start_timer_cmp0_dma_ll[2][0].req_ctrl   = 0;
    start_timer_cmp0_dma_ll[2][0].dst_addr   = 0xF0004080; /* GPTMR1 CH2 CR */
    start_timer_cmp0_dma_ll[2][0].swap_table = 0;
    start_timer_cmp0_dma_ll[2][0].linked_ptr = (uint32_t)&set_spi_a_b_ll[2][1];
    start_timer_cmp0_dma_ll[2][0].reserved0  = 0;

    set_spi_a_b_ll[2][1].ctrl       = 0x4AA01F;
    set_spi_a_b_ll[2][1].trans_size = 1;
    set_spi_a_b_ll[2][1].src_addr   = (uint32_t)&HPM_SPI1->DATA;
    set_spi_a_b_ll[2][1].req_ctrl   = 0x01010000;
    set_spi_a_b_ll[2][1].dst_addr   = (uint32_t)&receive_buff[2][1];
    set_spi_a_b_ll[2][1].swap_table = 0;
    set_spi_a_b_ll[2][1].linked_ptr = (uint32_t)&set_ioc_trgm_mode_ll[2][1];
    set_spi_a_b_ll[2][1].reserved0  = 0;

    /* Path B */
    set_ioc_trgm_mode_ll[2][1].ctrl       = 0x48A01F;
    set_ioc_trgm_mode_ll[2][1].trans_size = 1;
    set_ioc_trgm_mode_ll[2][1].src_addr   = (uint32_t)&set_ioc_trgm_mode_data[0];
    set_ioc_trgm_mode_ll[2][1].req_ctrl   = 0;
    set_ioc_trgm_mode_ll[2][1].dst_addr   = 0xF4040130;
    set_ioc_trgm_mode_ll[2][1].swap_table = 0;
    set_ioc_trgm_mode_ll[2][1].linked_ptr = (uint32_t)&start_timer_cmp0_dma_ll[2][1];
    set_ioc_trgm_mode_ll[2][1].reserved0  = 0;

    start_timer_cmp0_dma_ll[2][1].ctrl       = 0x48A01F;
    start_timer_cmp0_dma_ll[2][1].trans_size = 1;
    start_timer_cmp0_dma_ll[2][1].src_addr   = (uint32_t)&start_timer_cmp0_dma_trigger_data[0];
    start_timer_cmp0_dma_ll[2][1].req_ctrl   = 0;
    start_timer_cmp0_dma_ll[2][1].dst_addr   = 0xF0004080; /* GPTMR1 CH2 CR */
    start_timer_cmp0_dma_ll[2][1].swap_table = 0;
    start_timer_cmp0_dma_ll[2][1].linked_ptr = (uint32_t)&set_spi_a_b_ll[2][0];
    start_timer_cmp0_dma_ll[2][1].reserved0  = 0;

    set_spi_a_b_ll[2][0].ctrl       = 0x4AA01F;
    set_spi_a_b_ll[2][0].trans_size = 1;
    set_spi_a_b_ll[2][0].src_addr   = (uint32_t)&HPM_SPI1->DATA;
    set_spi_a_b_ll[2][0].req_ctrl   = 0x01010000;
    set_spi_a_b_ll[2][0].dst_addr   = (uint32_t)&receive_buff[2][0];
    set_spi_a_b_ll[2][0].swap_table = 0;
    set_spi_a_b_ll[2][0].linked_ptr = (uint32_t)&set_ioc_trgm_mode_ll[2][0];
    set_spi_a_b_ll[2][0].reserved0  = 0;

    /* DMA data channel: HDMA1 CH1, MUX1 = SPI1_RX */
    HPM_HDMA1->CHCTRL[1].LLPOINTER   = (uint32_t)&set_ioc_trgm_mode_ll[2][0];
    HPM_HDMA1->CHCTRL[1].DSTADDR     = (uint32_t)&receive_buff[2][0];
    HPM_HDMA1->CHCTRL[1].CHANREQCTRL = 1 << 24 | 1 << 16;
    HPM_HDMA1->CHCTRL[1].SRCADDR     = (uint32_t)&HPM_SPI1->DATA;
    HPM_HDMA1->CHCTRL[1].TRANSIZE    = 1;
    HPM_HDMA1->CHCTRL[1].CTRL        = 0x4AA01F;
}

/* ---- Motor 4 (S4): TRGM_P_01 / GPTMR1 CH3 / SPI2 / HDMA1 CH2,CH3 ---- */
static void esc_dshot_init_motor4(void)
{
    a_b_addr[3] = (uint32_t)&set_spi_a_b_ll[3][0];

    /* ---- Control chain (HDMA1 CH2) ---- */
    set_ioc_spi_mode_ll[3].ctrl       = 0x48A01F;
    set_ioc_spi_mode_ll[3].trans_size = 1;
    set_ioc_spi_mode_ll[3].src_addr   = (uint32_t)&set_ioc_spi_mode_data[0];
    set_ioc_spi_mode_ll[3].req_ctrl   = 0;
    set_ioc_spi_mode_ll[3].dst_addr   = 0xF4040108;
    set_ioc_spi_mode_ll[3].swap_table = 0;
    set_ioc_spi_mode_ll[3].linked_ptr = (uint32_t)&stop_timer_cap_dma_trigger_ll[3];
    set_ioc_spi_mode_ll[3].reserved0  = 0;

    stop_timer_cap_dma_trigger_ll[3].ctrl       = 0x48A01F;
    stop_timer_cap_dma_trigger_ll[3].trans_size = 1;
    stop_timer_cap_dma_trigger_ll[3].src_addr   = (uint32_t)&stop_timer_dma_trigger_data[0];
    stop_timer_cap_dma_trigger_ll[3].req_ctrl   = 0;
    stop_timer_cap_dma_trigger_ll[3].dst_addr   = 0xF00040C0; /* GPTMR1 CH3 CR */
    stop_timer_cap_dma_trigger_ll[3].swap_table = 0;
    stop_timer_cap_dma_trigger_ll[3].linked_ptr = (uint32_t)&start_timer_cap_dma_trigger_ll[3];
    stop_timer_cap_dma_trigger_ll[3].reserved0  = 0;

    start_timer_cap_dma_trigger_ll[3].ctrl       = 0x4AA01F;
    start_timer_cap_dma_trigger_ll[3].trans_size = 1;
    start_timer_cap_dma_trigger_ll[3].src_addr   = (uint32_t)&start_timer_dma_trigger_data[0];
    start_timer_cap_dma_trigger_ll[3].req_ctrl   = 0x02020000;
    start_timer_cap_dma_trigger_ll[3].dst_addr   = 0xF00040C0; /* GPTMR1 CH3 CR */
    start_timer_cap_dma_trigger_ll[3].swap_table = 0;
    start_timer_cap_dma_trigger_ll[3].linked_ptr = (uint32_t)&start_spi_recv_data_ll[3];
    start_timer_cap_dma_trigger_ll[3].reserved0  = 0;

    start_spi_recv_data_ll[3].ctrl       = 0x4AA01F;
    start_spi_recv_data_ll[3].trans_size = 1;
    start_spi_recv_data_ll[3].src_addr   = (uint32_t)&start_spi_recv_data[0];
    start_spi_recv_data_ll[3].req_ctrl   = 0x02020000;
    start_spi_recv_data_ll[3].dst_addr   = 0xF0078024; /* SPI2 CMD */
    start_spi_recv_data_ll[3].swap_table = 0;
    start_spi_recv_data_ll[3].linked_ptr = (uint32_t)&set_ioc_spi_mode_ll[3];
    start_spi_recv_data_ll[3].reserved0  = 0;

    /* DMA control channel: HDMA1 CH2, MUX2 = GPTMR1_2 */
    HPM_HDMA1->CHCTRL[2].LLPOINTER   = (uint32_t)&set_ioc_spi_mode_ll[3];
    HPM_HDMA1->CHCTRL[2].DSTADDR     = 0xF0078024; /* SPI2 CMD */
    HPM_HDMA1->CHCTRL[2].CHANREQCTRL = 2 << 24 | 2 << 16;
    HPM_HDMA1->CHCTRL[2].SRCADDR     = (uint32_t)&start_spi_recv_data[0];
    HPM_HDMA1->CHCTRL[2].TRANSIZE    = 1;
    HPM_HDMA1->CHCTRL[2].CTRL        = 0x4AA01F;

    /* ---- Data chain (HDMA1 CH3): a/b ping-pong ---- */
    /* Path A */
    set_ioc_trgm_mode_ll[3][0].ctrl       = 0x48A01F;
    set_ioc_trgm_mode_ll[3][0].trans_size = 1;
    set_ioc_trgm_mode_ll[3][0].src_addr   = (uint32_t)&set_ioc_trgm_mode_data[0];
    set_ioc_trgm_mode_ll[3][0].req_ctrl   = 0;
    set_ioc_trgm_mode_ll[3][0].dst_addr   = 0xF4040108;
    set_ioc_trgm_mode_ll[3][0].swap_table = 0;
    set_ioc_trgm_mode_ll[3][0].linked_ptr = (uint32_t)&start_timer_cmp0_dma_ll[3][0];
    set_ioc_trgm_mode_ll[3][0].reserved0  = 0;

    start_timer_cmp0_dma_ll[3][0].ctrl       = 0x48A01F;
    start_timer_cmp0_dma_ll[3][0].trans_size = 1;
    start_timer_cmp0_dma_ll[3][0].src_addr   = (uint32_t)&start_timer_cmp0_dma_trigger_data[0];
    start_timer_cmp0_dma_ll[3][0].req_ctrl   = 0;
    start_timer_cmp0_dma_ll[3][0].dst_addr   = 0xF00040C0; /* GPTMR1 CH3 CR */
    start_timer_cmp0_dma_ll[3][0].swap_table = 0;
    start_timer_cmp0_dma_ll[3][0].linked_ptr = (uint32_t)&set_spi_a_b_ll[3][1];
    start_timer_cmp0_dma_ll[3][0].reserved0  = 0;

    set_spi_a_b_ll[3][1].ctrl       = 0x4AA01F;
    set_spi_a_b_ll[3][1].trans_size = 1;
    set_spi_a_b_ll[3][1].src_addr   = (uint32_t)&HPM_SPI2->DATA;
    set_spi_a_b_ll[3][1].req_ctrl   = 0x03030000;
    set_spi_a_b_ll[3][1].dst_addr   = (uint32_t)&receive_buff[3][1];
    set_spi_a_b_ll[3][1].swap_table = 0;
    set_spi_a_b_ll[3][1].linked_ptr = (uint32_t)&set_ioc_trgm_mode_ll[3][1];
    set_spi_a_b_ll[3][1].reserved0  = 0;

    /* Path B */
    set_ioc_trgm_mode_ll[3][1].ctrl       = 0x48A01F;
    set_ioc_trgm_mode_ll[3][1].trans_size = 1;
    set_ioc_trgm_mode_ll[3][1].src_addr   = (uint32_t)&set_ioc_trgm_mode_data[0];
    set_ioc_trgm_mode_ll[3][1].req_ctrl   = 0;
    set_ioc_trgm_mode_ll[3][1].dst_addr   = 0xF4040108;
    set_ioc_trgm_mode_ll[3][1].swap_table = 0;
    set_ioc_trgm_mode_ll[3][1].linked_ptr = (uint32_t)&start_timer_cmp0_dma_ll[3][1];
    set_ioc_trgm_mode_ll[3][1].reserved0  = 0;

    start_timer_cmp0_dma_ll[3][1].ctrl       = 0x48A01F;
    start_timer_cmp0_dma_ll[3][1].trans_size = 1;
    start_timer_cmp0_dma_ll[3][1].src_addr   = (uint32_t)&start_timer_cmp0_dma_trigger_data[0];
    start_timer_cmp0_dma_ll[3][1].req_ctrl   = 0;
    start_timer_cmp0_dma_ll[3][1].dst_addr   = 0xF00040C0; /* GPTMR1 CH3 CR */
    start_timer_cmp0_dma_ll[3][1].swap_table = 0;
    start_timer_cmp0_dma_ll[3][1].linked_ptr = (uint32_t)&set_spi_a_b_ll[3][0];
    start_timer_cmp0_dma_ll[3][1].reserved0  = 0;

    set_spi_a_b_ll[3][0].ctrl       = 0x4AA01F;
    set_spi_a_b_ll[3][0].trans_size = 1;
    set_spi_a_b_ll[3][0].src_addr   = (uint32_t)&HPM_SPI2->DATA;
    set_spi_a_b_ll[3][0].req_ctrl   = 0x03030000;
    set_spi_a_b_ll[3][0].dst_addr   = (uint32_t)&receive_buff[3][0];
    set_spi_a_b_ll[3][0].swap_table = 0;
    set_spi_a_b_ll[3][0].linked_ptr = (uint32_t)&set_ioc_trgm_mode_ll[3][0];
    set_spi_a_b_ll[3][0].reserved0  = 0;

    /* DMA data channel: HDMA1 CH3, MUX3 = SPI2_RX */
    HPM_HDMA1->CHCTRL[3].LLPOINTER   = (uint32_t)&set_ioc_trgm_mode_ll[3][0];
    HPM_HDMA1->CHCTRL[3].DSTADDR     = (uint32_t)&receive_buff[3][0];
    HPM_HDMA1->CHCTRL[3].CHANREQCTRL = 3 << 24 | 3 << 16;
    HPM_HDMA1->CHCTRL[3].SRCADDR     = (uint32_t)&HPM_SPI2->DATA;
    HPM_HDMA1->CHCTRL[3].TRANSIZE    = 1;
    HPM_HDMA1->CHCTRL[3].CTRL        = 0x4AA01F;
}

void esc_dshot_init(void)
{
    clock_add_to_group(clock_gptmr0, 0);
    clock_add_to_group(clock_gptmr1, 0);
    clock_add_to_group(clock_hdma0, 0);
    clock_add_to_group(clock_hdma1, 0);
    clock_add_to_group(clock_spi0, 0);
    clock_add_to_group(clock_spi1, 0);
    clock_add_to_group(clock_spi2, 0);
    clock_add_to_group(clock_spi3, 0);

    /* 1. TRGM routing (order: 12, 10, 6, 1) */
    HPM_TRGM0->TRGOCFG[HPM_TRGM0_OUTPUT_SRC_GPTMR0_IN2] = HPM_TRGM0_INPUT_SRC_TRGM0_P12; //[0] S1
    HPM_TRGM0->TRGOCFG[HPM_TRGM0_OUTPUT_SRC_GPTMR0_IN3] = HPM_TRGM0_INPUT_SRC_TRGM0_P10; //[1] S2
    HPM_TRGM0->TRGOCFG[HPM_TRGM0_OUTPUT_SRC_GPTMR1_IN2] = HPM_TRGM0_INPUT_SRC_TRGM0_P06; //[2] S3 (motor 3)
    HPM_TRGM0->TRGOCFG[HPM_TRGM0_OUTPUT_SRC_GPTMR1_IN3] = HPM_TRGM0_INPUT_SRC_TRGM0_P01; //[3] S4 (motor 4)

    HPM_TRGM0->FILTCFG[HPM_TRGM0_FILTER_SRC_TRGM_P12] = 7 << 13 | 1 << 12 | 18;
    HPM_TRGM0->FILTCFG[HPM_TRGM0_FILTER_SRC_TRGM_P10] = 7 << 13 | 1 << 12 | 18;
    HPM_TRGM0->FILTCFG[HPM_TRGM0_FILTER_SRC_TRGM_P06] = 7 << 13 | 1 << 12 | 18;
    HPM_TRGM0->FILTCFG[HPM_TRGM0_FILTER_SRC_TRGM_P01] = 7 << 13 | 1 << 12 | 18;

    /* 2. Init DMAMUX */
    /* HDMA0: MUX0/1=[0] GPTMR0_2+SPI0_RX,  MUX2/3=[1] GPTMR0_3+SPI3_RX */
    HPM_DMAMUX->MUXCFG[DMAMUX_MUXCFG_HDMA0_MUX0] = 1 << 31 | HPM_DMA_SRC_GPTMR0_2;
    HPM_DMAMUX->MUXCFG[DMAMUX_MUXCFG_HDMA0_MUX1] = 1 << 31 | HPM_DMA_SRC_SPI0_RX;
    HPM_DMAMUX->MUXCFG[DMAMUX_MUXCFG_HDMA0_MUX2] = 1 << 31 | HPM_DMA_SRC_GPTMR0_3;
    HPM_DMAMUX->MUXCFG[DMAMUX_MUXCFG_HDMA0_MUX3] = 1 << 31 | HPM_DMA_SRC_SPI3_RX;

    /* HDMA1: MUX0/1=[2] GPTMR1_2+SPI1_RX,  MUX2/3=[3] GPTMR1_3+SPI2_RX */
    HPM_DMAMUX->MUXCFG[DMAMUX_MUXCFG_HDMA1_MUX0] = 1 << 31 | HPM_DMA_SRC_GPTMR1_2;
    HPM_DMAMUX->MUXCFG[DMAMUX_MUXCFG_HDMA1_MUX1] = 1 << 31 | HPM_DMA_SRC_SPI1_RX;
    HPM_DMAMUX->MUXCFG[DMAMUX_MUXCFG_HDMA1_MUX2] = 1 << 31 | HPM_DMA_SRC_GPTMR1_3;
    HPM_DMAMUX->MUXCFG[DMAMUX_MUXCFG_HDMA1_MUX3] = 1 << 31 | HPM_DMA_SRC_SPI2_RX;

    /* 3. Build DMA linked descriptor chains — one motor at a time */
    esc_dshot_init_motor1();
    esc_dshot_init_motor2();
    esc_dshot_init_motor3();
    esc_dshot_init_motor4();

    /* 4. Init SPI (4 channels) */
    HPM_SPI0->TIMING = ESC_DSHOT_SPI_TIMING_DIV;
    HPM_SPI0->TRANSFMT = 31 << 8;
    HPM_SPI0->TRANSCTRL = 2 << 24;
    HPM_SPI0->CTRL = 1 << 8 | 1 << 3;

    HPM_SPI1->TIMING = ESC_DSHOT_SPI_TIMING_DIV;
    HPM_SPI1->TRANSFMT = 31 << 8;
    HPM_SPI1->TRANSCTRL = 2 << 24;
    HPM_SPI1->CTRL = 1 << 8 | 1 << 3;

    HPM_SPI2->TIMING = ESC_DSHOT_SPI_TIMING_DIV;
    HPM_SPI2->TRANSFMT = 31 << 8;
    HPM_SPI2->TRANSCTRL = 2 << 24;
    HPM_SPI2->CTRL = 1 << 8 | 1 << 3;

    HPM_SPI3->TIMING = ESC_DSHOT_SPI_TIMING_DIV;
    HPM_SPI3->TRANSFMT = 31 << 8;
    HPM_SPI3->TRANSCTRL = 2 << 24;
    HPM_SPI3->CTRL = 1 << 8 | 1 << 3;

    /* 5. Init GPTMR (4 timer capture channels) */
    HPM_GPTMR0->CHANNEL[2].CNTUPTVAL = 0;
    HPM_GPTMR0->CHANNEL[2].RLD = 0xFFFFFF;
    HPM_GPTMR0->CHANNEL[2].CMP[0] = ESC_DSHOT_FRAME_INTERVAL_TIMING;
    HPM_GPTMR0->CHANNEL[2].CR = 0x800004A4;

    HPM_GPTMR0->CHANNEL[3].CNTUPTVAL = 0;
    HPM_GPTMR0->CHANNEL[3].RLD = 0xFFFFFF;
    HPM_GPTMR0->CHANNEL[3].CMP[0] = ESC_DSHOT_FRAME_INTERVAL_TIMING;
    HPM_GPTMR0->CHANNEL[3].CR = 0x800004A4;

    HPM_GPTMR1->CHANNEL[2].CNTUPTVAL = 0;
    HPM_GPTMR1->CHANNEL[2].RLD = 0xFFFFFF;
    HPM_GPTMR1->CHANNEL[2].CMP[0] = ESC_DSHOT_FRAME_INTERVAL_TIMING;
    HPM_GPTMR1->CHANNEL[2].CR = 0x800004A4;

    HPM_GPTMR1->CHANNEL[3].CNTUPTVAL = 0;
    HPM_GPTMR1->CHANNEL[3].RLD = 0xFFFFFF;
    HPM_GPTMR1->CHANNEL[3].CMP[0] = ESC_DSHOT_FRAME_INTERVAL_TIMING;
    HPM_GPTMR1->CHANNEL[3].CR = 0x800004A4;
}
