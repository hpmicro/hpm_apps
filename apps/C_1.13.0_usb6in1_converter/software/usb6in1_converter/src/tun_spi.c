/**
 * @file tun_spi.c
 * @brief SPI master transfer, runtime configuration and diagnostics.
 */

/*
 * usb6in1_converter SPI tunnel
 *
 * Data flow: USB OUT -> spi_tun_buf + spi_cmd_sem -> spi_task parses
 *            -> TUN_ID_SPI -> full-duplex transfer -> response frame ->
 *               EP_SPI_IN
 *
 * SPI uses SPI2 on PB10(CS)/PB11(SCLK)/PB12(MISO)/PB13(MOSI), so
 * PA26/PA27 stay permanently on PWM (no pin arbitration).
 *
 * Parameters (SCLK/CPOL/CPHA/bit order) are runtime-configurable via
 * SPI_OP_CONFIG; defaults: SCLK 500kHz, CPOL=0, CPHA=0, 8-bit, MSB first.
 * SPI_OP_STATUS returns the currently effective parameters.
 */

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "hpm_clock_drv.h"
#include "hpm_gpio_drv.h"
#include "hpm_ioc_regs.h"
#include "hpm_iomux.h"
#include "hpm_spi.h"
#include "usb_desc.h"
#include "tun_proto.h"

#define SPI_BASE     HPM_SPI2

/* Default SCLK 500kHz. The slave is frame-mirror (bulk TX FIFO load on
 * CS-release), so SCLK is no longer gated by per-byte ISR latency; the
 * upper limit is set by the slave SPI hardware and wiring. */
#define SPI_DEFAULT_SCLK_HZ (500000UL)
#define SPI_SCLK_MIN_HZ     1000UL
#define SPI_SCLK_MAX_HZ     32000000UL

/* SPI2 pins: SCLK=PB11, MISO=PB12, MOSI=PB13; CS0=PB10 driven as GPIO
 * (UART2_DE is unused on this board, so PB10 is free for the CS line) */
#define SPI_CS_PIN    IOC_PAD_PB10
#define SPI_CS_ACTIVE 0U /* CS is active low */

#define TUN_RESP_BUF_SIZE (TUN_RESP_HEADER_LEN + TUN_MAX_PAYLOAD + 8)

/* ==================== SPI transfer buffers (non-cacheable) ==================== */
ATTR_PLACE_AT_NONCACHEABLE uint8_t spi_tx_buf[TUN_MAX_PAYLOAD];
ATTR_PLACE_AT_NONCACHEABLE uint8_t spi_rx_buf[TUN_MAX_PAYLOAD];
ATTR_PLACE_AT_NONCACHEABLE uint8_t spi_resp_buf[TUN_RESP_BUF_SIZE];

/* SPI DMA complete semaphore (given in callback, taken by spi_task) */
static SemaphoreHandle_t spi_rx_sem;
static bool spi_hw_ok = false; /* SPI init result; failure does not block USB enumeration */

/* ==================== Runtime-configurable parameters ==================== */
static uint32_t spi_cfg_sclk = SPI_DEFAULT_SCLK_HZ;
static uint8_t  spi_cfg_cpol = 0;
static uint8_t  spi_cfg_cpha = 0;
static uint8_t  spi_cfg_lsb  = 0; /* 1 = LSB first */

/* Diagnostics (see SPI_STATUS_RESP_LEN): cumulative since boot */
static uint32_t spi_xfer_cnt;
static uint16_t spi_timeout_cnt;
static uint16_t spi_err_cnt;
static uint32_t spi_bytes;

/* ==================== Handoff symbols from usb_ep.c ==================== */
extern SemaphoreHandle_t spi_cmd_sem;
extern SemaphoreHandle_t spi_in_sem;
extern uint8_t spi_tun_buf[];
void usb_ep_start_write(uint8_t ep, uint8_t *data, uint32_t len);

/* ==================== CS line (PB10, GPIO, active low) ==================== */
static void spi2_cs_set(uint8_t active)
{
    gpio_write_pin(HPM_GPIO0, GPIO_GET_PORT_INDEX(SPI_CS_PIN),
                   GPIO_GET_PIN_INDEX(SPI_CS_PIN), active);
}

/* ==================== SPI2 pinmux (overrides UART2_DE on PB10) ==================== */
static void spi2_pins_init(void)
{
    HPM_IOC->PAD[SPI_CS_PIN].FUNC_CTL = IOC_PB10_FUNC_CTL_GPIO_B_10;
    HPM_IOC->PAD[SPI_CS_PIN].PAD_CTL = IOC_PAD_PAD_CTL_SR_SET(1) | IOC_PAD_PAD_CTL_SPD_SET(3);
    gpio_set_pin_output_with_initial(HPM_GPIO0, GPIO_GET_PORT_INDEX(SPI_CS_PIN),
                                     GPIO_GET_PIN_INDEX(SPI_CS_PIN), !SPI_CS_ACTIVE);

    HPM_IOC->PAD[IOC_PAD_PB11].FUNC_CTL = IOC_PB11_FUNC_CTL_SPI2_SCLK | IOC_PAD_FUNC_CTL_LOOP_BACK_MASK;
    HPM_IOC->PAD[IOC_PAD_PB11].PAD_CTL = IOC_PAD_PAD_CTL_SR_SET(1) | IOC_PAD_PAD_CTL_SPD_SET(3);
    HPM_IOC->PAD[IOC_PAD_PB12].FUNC_CTL = IOC_PB12_FUNC_CTL_SPI2_MISO;
    HPM_IOC->PAD[IOC_PAD_PB12].PAD_CTL = IOC_PAD_PAD_CTL_SR_SET(1) | IOC_PAD_PAD_CTL_SPD_SET(3);
    HPM_IOC->PAD[IOC_PAD_PB13].FUNC_CTL = IOC_PB13_FUNC_CTL_SPI2_MOSI;
    HPM_IOC->PAD[IOC_PAD_PB13].PAD_CTL = IOC_PAD_PAD_CTL_SR_SET(1) | IOC_PAD_PAD_CTL_SPD_SET(3);
}

/* ==================== Send one response frame (wait for IN complete) ==================== */
static void spi_send_resp(uint8_t id, uint8_t op, uint8_t status, const uint8_t *payload, uint32_t plen)
{
    spi_resp_buf[0] = id;
    spi_resp_buf[1] = op;
    spi_resp_buf[2] = status;
    spi_resp_buf[3] = (uint8_t)(plen & 0xFF);
    spi_resp_buf[4] = (uint8_t)((plen >> 8) & 0xFF);
    if ((plen > 0) && (payload != NULL)) {
        memcpy(&spi_resp_buf[TUN_RESP_HEADER_LEN], payload, plen);
    }
    usb_ep_start_write(EP_SPI_IN, spi_resp_buf, TUN_RESP_HEADER_LEN + plen);
    xSemaphoreTake(spi_in_sem, pdMS_TO_TICKS(1000));
}

/* ==================== SPI DMA complete callback ==================== */
static void spi_rxdma_complete_callback(uint32_t channel)
{
    (void)channel;
    BaseType_t higher_prio_task_woken = pdFALSE;
    xSemaphoreGiveFromISR(spi_rx_sem, &higher_prio_task_woken);
    portYIELD_FROM_ISR(higher_prio_task_woken);
}

/* ==================== Apply a new parameter set (re-init SPI2) ==================== */
static bool spi_apply_config(uint32_t sclk, uint8_t cpol, uint8_t cpha, uint8_t lsb)
{
    spi_initialize_config_t cfg;

    hpm_spi_get_default_init_config(&cfg);
    cfg.direction = (lsb != 0U) ? spi_lsb_first : spi_msb_first;
    cfg.mode = spi_master_mode;
    cfg.clk_phase = (cpha != 0U) ? spi_sclk_sampling_even_clk_edges : spi_sclk_sampling_odd_clk_edges;
    cfg.clk_polarity = (cpol != 0U) ? spi_sclk_high_idle : spi_sclk_low_idle;
    cfg.data_len = 8;
    if (hpm_spi_initialize(SPI_BASE, &cfg) != status_success) {
        return false;
    }
    if (hpm_spi_set_sclk_frequency(SPI_BASE, sclk) != status_success) {
        /* roll back to the previous (known-good) parameter set */
        (void)spi_apply_config(spi_cfg_sclk, spi_cfg_cpol, spi_cfg_cpha, spi_cfg_lsb);
        return false;
    }
    spi_cfg_sclk = sclk;
    spi_cfg_cpol = cpol;
    spi_cfg_cpha = cpha;
    spi_cfg_lsb  = lsb;
    return true;
}

/* ==================== Send the current parameters (CONFIG response) ==================== */
static void spi_send_params(uint8_t op)
{
    uint8_t pl[SPI_PARAMS_LEN];

    pl[0] = (uint8_t)(spi_cfg_sclk & 0xFF);
    pl[1] = (uint8_t)((spi_cfg_sclk >> 8) & 0xFF);
    pl[2] = (uint8_t)((spi_cfg_sclk >> 16) & 0xFF);
    pl[3] = (uint8_t)((spi_cfg_sclk >> 24) & 0xFF);
    pl[4] = spi_cfg_cpol;
    pl[5] = spi_cfg_cpha;
    pl[6] = spi_cfg_lsb;
    pl[7] = 8; /* data bits (fixed) */
    spi_send_resp(TUN_ID_SPI, op, SPI_ST_OK, pl, sizeof(pl));
}

/* ==================== SPI hardware init (called by main) ==================== */
void spi_hw_init(void)
{
    spi_initialize_config_t init_config;

    clock_add_to_group(clock_spi2, 0);
    spi2_pins_init();
    hpm_spi_get_default_init_config(&init_config);
    init_config.direction = spi_msb_first;
    init_config.mode = spi_master_mode;
    init_config.clk_phase = spi_sclk_sampling_odd_clk_edges;
    init_config.clk_polarity = spi_sclk_low_idle;
    init_config.data_len = 8;
    if (hpm_spi_initialize(SPI_BASE, &init_config) != status_success) {
        printf("spi hw init FAIL (continue)\n");
        return;
    }
    hpm_spi_set_sclk_frequency(SPI_BASE, SPI_DEFAULT_SCLK_HZ);

    spi_rx_sem = xSemaphoreCreateBinary();
    if (spi_rx_sem == NULL) {
        printf("spi sem create FAIL (continue)\n");
        return;
    }
    hpm_spi_dma_mgr_install_callback(SPI_BASE, NULL, spi_rxdma_complete_callback);
    spi_hw_ok = true;
    printf("spi hw init OK (sclk=%uHz)\n", (unsigned)SPI_DEFAULT_SCLK_HZ);
}

/* ==================== SPI_OP_XFER: single-round full-duplex ==================== */
/* Standard SPI master: send TX on MOSI while simultaneously receiving RX on
 * MISO in one transaction. The RX buffer is returned directly to host. */
static void spi_handle_xfer(uint32_t len)
{
    if (!spi_hw_ok) {
        spi_send_resp(TUN_ID_SPI, SPI_OP_XFER, SPI_ST_ERR, NULL, 0);
        return;
    }
    if (len > TUN_MAX_PAYLOAD) {
        len = TUN_MAX_PAYLOAD;
    }

    memcpy(spi_tx_buf, &spi_tun_buf[TUN_HEADER_LEN], len);

    /* Single-round full-duplex: TX and RX happen simultaneously. */
    spi2_cs_set(SPI_CS_ACTIVE);
    if (hpm_spi_transmit_receive_nonblocking(SPI_BASE, spi_tx_buf, spi_rx_buf, len) != status_success) {
        printf("spi xfer fail\n");
        spi2_cs_set(!SPI_CS_ACTIVE);
        spi_err_cnt++;
        spi_send_resp(TUN_ID_SPI, SPI_OP_XFER, SPI_ST_ERR, NULL, 0);
        return;
    }
    if (xSemaphoreTake(spi_rx_sem, pdMS_TO_TICKS(1000)) != pdTRUE) {
        printf("spi xfer timeout\n");
        spi2_cs_set(!SPI_CS_ACTIVE);
        spi_timeout_cnt++;
        spi_send_resp(TUN_ID_SPI, SPI_OP_XFER, SPI_ST_ERR, NULL, 0);
        return;
    }
    spi2_cs_set(!SPI_CS_ACTIVE);

    spi_xfer_cnt++;
    spi_bytes += len;
    spi_send_resp(TUN_ID_SPI, SPI_OP_XFER, SPI_ST_OK, spi_rx_buf, len);
}

/* ==================== SPI_OP_CONFIG: apply a new parameter set ==================== */
static void spi_handle_config(uint32_t len)
{
    const uint8_t *p;
    uint32_t sclk;
    uint8_t cpol, cpha, lsb;

    if (!spi_hw_ok) {
        spi_send_resp(TUN_ID_SPI, SPI_OP_CONFIG, SPI_ST_ERR, NULL, 0);
        return;
    }
    if (len != SPI_CFG_PAYLOAD_LEN) {
        spi_send_resp(TUN_ID_SPI, SPI_OP_CONFIG, SPI_ST_ERR, NULL, 0);
        return;
    }
    p = &spi_tun_buf[TUN_HEADER_LEN];
    sclk = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    cpol = p[4];
    cpha = p[5];
    lsb  = p[6];

    if ((sclk < SPI_SCLK_MIN_HZ) || (sclk > SPI_SCLK_MAX_HZ) ||
        (cpol > 1) || (cpha > 1) || (lsb > 1)) {
        spi_send_resp(TUN_ID_SPI, SPI_OP_CONFIG, SPI_ST_ERR, NULL, 0);
        return;
    }
    if (!spi_apply_config(sclk, cpol, cpha, lsb)) {
        spi_send_resp(TUN_ID_SPI, SPI_OP_CONFIG, SPI_ST_ERR, NULL, 0);
        return;
    }
    spi_send_params(SPI_OP_CONFIG);
}

/* ==================== SPI_OP_STATUS: current parameters + diagnostics ==================== */
static void spi_handle_status(void)
{
    uint8_t pl[SPI_STATUS_RESP_LEN];

    if (!spi_hw_ok) {
        spi_send_resp(TUN_ID_SPI, SPI_OP_STATUS, SPI_ST_ERR, NULL, 0);
        return;
    }

    /* First 8 bytes: unchanged parameter block (older hosts read only these) */
    pl[0] = (uint8_t)(spi_cfg_sclk & 0xFF);
    pl[1] = (uint8_t)((spi_cfg_sclk >> 8) & 0xFF);
    pl[2] = (uint8_t)((spi_cfg_sclk >> 16) & 0xFF);
    pl[3] = (uint8_t)((spi_cfg_sclk >> 24) & 0xFF);
    pl[4] = spi_cfg_cpol;
    pl[5] = spi_cfg_cpha;
    pl[6] = spi_cfg_lsb;
    pl[7] = 8; /* data bits (fixed) */

    /* Diagnostics block */
    pl[8]  = (uint8_t)(spi_xfer_cnt & 0xFF);
    pl[9]  = (uint8_t)((spi_xfer_cnt >> 8) & 0xFF);
    pl[10] = (uint8_t)((spi_xfer_cnt >> 16) & 0xFF);
    pl[11] = (uint8_t)((spi_xfer_cnt >> 24) & 0xFF);
    pl[12] = (uint8_t)(spi_timeout_cnt & 0xFF);
    pl[13] = (uint8_t)((spi_timeout_cnt >> 8) & 0xFF);
    pl[14] = (uint8_t)(spi_err_cnt & 0xFF);
    pl[15] = (uint8_t)((spi_err_cnt >> 8) & 0xFF);
    pl[16] = (uint8_t)(spi_bytes & 0xFF);
    pl[17] = (uint8_t)((spi_bytes >> 8) & 0xFF);
    pl[18] = (uint8_t)((spi_bytes >> 16) & 0xFF);
    pl[19] = (uint8_t)((spi_bytes >> 24) & 0xFF);

    spi_send_resp(TUN_ID_SPI, SPI_OP_STATUS, SPI_ST_OK, pl, sizeof(pl));
}

/* ==================== SPI tunnel task ==================== */
void spi_task(void *pvParameters)
{
    (void)pvParameters;

    while (1) {
        if (xSemaphoreTake(spi_cmd_sem, pdMS_TO_TICKS(20)) != pdTRUE) {
            continue;
        }
        if (spi_tun_buf[0] != TUN_ID_SPI) {
            continue;
        }
        uint32_t len = (uint32_t)spi_tun_buf[2] | ((uint32_t)spi_tun_buf[3] << 8);
        switch (spi_tun_buf[1]) {
        case SPI_OP_XFER:
            spi_handle_xfer(len);
            break;
        case SPI_OP_CONFIG:
            spi_handle_config(len);
            break;
        case SPI_OP_STATUS:
            spi_handle_status();
            break;
        default:
            break;
        }
    }
}
