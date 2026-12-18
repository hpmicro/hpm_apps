/**
 * @file spi_slave.c
 * @brief SPI slave previous-frame echo and mode configuration.
 */

#include "spi_slave.h"

#include <stdio.h>
#include "board.h"
#include "hpm_spi_drv.h"

#define TEST_SPI     BOARD_APP_SPI_BASE /* HPM_SPI7 */
#define TEST_SPI_IRQ BOARD_APP_SPI_IRQ  /* IRQn_SPI7 */

#define MAX_TRANS 512

static uint8_t rx_buf[MAX_TRANS];
static volatile uint32_t rx_cnt;

/* Single-round echo:
 *   On CS-release, the received frame is loaded into TX FIFO for the NEXT
 *   frame. MISO always shifts out the PREVIOUS frame's data (one-frame delay).
 *   This is standard SPI full-duplex behaviour: master and slave exchange
 *   simultaneously, slave cannot echo the same frame it is currently receiving. */

static volatile bool end_pending;

SDK_DECLARE_EXT_ISR_M(TEST_SPI_IRQ, spi_isr)
void spi_isr(void)
{
    uint32_t st = TEST_SPI->INTRST;

    /* RX byte: store into rx_buf. */
    if (st & 0x04U) {
        uint8_t b = (uint8_t)(TEST_SPI->DATA & 0xFFU);
        if (rx_cnt < MAX_TRANS) {
            rx_buf[rx_cnt++] = b;
        }
        TEST_SPI->INTRST = 0x04U;
    }

    /* CS released: load rx_buf into TX FIFO for next frame. */
    if (st & 0x10U) {
        TEST_SPI->INTRST = 0x10U; /* W1C clear ENDINT */

        /* Wait a few cycles so the last byte shifts from shifter into RX FIFO.
         * At 500kHz SCLK (16us/byte), 10k nop ~= 16us on 600MHz CPU. */
        for (volatile uint32_t d = 0; d < 10000; d++) {
            __asm__ volatile ("nop");
        }

        /* Drain RX FIFO: read remaining bytes not yet serviced by RX ISR. */
        while ((TEST_SPI->STATUS & (SPI_STATUS_RXNUM_7_6_MASK | SPI_STATUS_RXNUM_5_0_MASK)) != 0) {
            uint8_t b = (uint8_t)(TEST_SPI->DATA & 0xFFU);
            if (rx_cnt < MAX_TRANS) {
                rx_buf[rx_cnt++] = b;
            }
        }

        /* Reset TX FIFO and bulk-load the received frame. */
        TEST_SPI->CTRL |= SPI_CTRL_TXFIFORST_MASK;
        TEST_SPI->CTRL &= ~SPI_CTRL_TXFIFORST_MASK;
        for (uint32_t i = 0; i < rx_cnt; i++) {
            while (TEST_SPI->STATUS & SPI_STATUS_TXFULL_MASK) {
                /* wait until TX FIFO has space */
            }
            TEST_SPI->DATA = rx_buf[i];
        }
        rx_cnt = 0;
        end_pending = true;
    }
}

/* Current mode (defaults match the usb6in1 boot defaults: mode 0, MSB first).
 * Kept in statics so slave_cmd.c can re-apply them without touching the
 * one-time clock/pin setup. */
static uint8_t spi_cpol_now;
static uint8_t spi_cpha_now;

static void spi_slave_apply_format(void)
{
    spi_format_config_t format_config = {0};

    spi_slave_get_default_format_config(&format_config);
    format_config.common_config.data_len_in_bits = 8U;
    format_config.common_config.mode = spi_slave_mode;
    format_config.common_config.cpol = spi_cpol_now ? spi_sclk_high_idle : spi_sclk_low_idle;
    format_config.common_config.cpha = spi_cpha_now ? spi_sclk_sampling_even_clk_edges
                                                    : spi_sclk_sampling_odd_clk_edges;
    spi_format_init(TEST_SPI, &format_config);
}

void spi_slave_set_mode(uint8_t cpol, uint8_t cpha)
{
    spi_cpol_now = cpol ? 1U : 0U;
    spi_cpha_now = cpha ? 1U : 0U;
    spi_slave_apply_format();
    /* Re-arm: TX FIFO preload + interrupt enables are cleared by the re-init */
    TEST_SPI->DATA = 0U;
    rx_cnt = 0;
    end_pending = false;
    TEST_SPI->INTREN = 0x14U;
    printf("[spi-slave] mode applied: CPOL=%u CPHA=%u (MSB, 8bit)\n",
           (unsigned)spi_cpol_now, (unsigned)spi_cpha_now);
}

void spi_slave_init(void)
{
    spi_control_config_t control_config = {0};

    spi_cpol_now = 0U;
    spi_cpha_now = 0U;

    board_init_spi_clock(TEST_SPI);
    board_init_spi_pins(TEST_SPI);
    intc_m_enable_irq_with_priority(TEST_SPI_IRQ, 7);

    printf("[spi-slave] SPI7 single-round echo ready (CS=PF27/J4[6], SCLK=PF26/P5[23], MISO=PF28/P5[21], MOSI=PF29/P5[19])\n");

    spi_slave_apply_format();

    spi_slave_get_default_control_config(&control_config);
    control_config.slave_config.slave_data_only = true;
    control_config.common_config.dummy_cnt = spi_dummy_count_1;
    control_config.common_config.trans_mode = spi_trans_write_read_together;
    if (spi_control_init(TEST_SPI, &control_config, MAX_TRANS, MAX_TRANS) != status_success) {
        printf("[spi-slave] control init FAIL\n");
        while (1) {
        }
    }

    spi_set_rx_fifo_threshold(TEST_SPI, 1U);

    /* First frame: TX FIFO pre-filled with 0x00. */
    TEST_SPI->DATA = 0U;
    rx_cnt = 0;
    end_pending = false;
    TEST_SPI->INTREN = 0x14U; /* enable RXFIFOINT + ENDINT */
}

void spi_slave_poll(void)
{
    if (!end_pending) {
        return;
    }
    end_pending = false;
    if (rx_cnt > 0) {
        printf("[spi-slave] RX %u: ", (unsigned)rx_cnt);
        for (uint32_t i = 0; i < rx_cnt; i++) {
            printf("%02X ", rx_buf[i]);
        }
        printf("\n");
    }
}
