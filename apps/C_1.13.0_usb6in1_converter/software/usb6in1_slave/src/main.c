/**
 * @file main.c
 * @brief Test slave initialization, UART console and periodic service.
 */

/*
 * Combined slave emulator for verifying the usb6in1 tunnels.
 */

#include <stdio.h>
#include "board.h"
#include "hpm_debug_console.h"
#include "hpm_gptmr_drv.h"
#include "can_slave.h"
#include "spi_slave.h"
#include "i2c_slave.h"
#include "slave_cmd.h"

#define TICK_GPTMR HPM_GPTMR4
#define TICK_IRQ   IRQn_GPTMR4
#define TICK_CH    0U

static volatile uint32_t s_tick;

SDK_DECLARE_EXT_ISR_M(TICK_IRQ, tick_isr)
void tick_isr(void)
{
    if (gptmr_check_status(TICK_GPTMR, GPTMR_CH_RLD_STAT_MASK(TICK_CH))) {
        gptmr_clear_status(TICK_GPTMR, GPTMR_CH_RLD_STAT_MASK(TICK_CH));
        s_tick = 1;
    }
}

static void tick_init(void)
{
    uint32_t freq = board_init_gptmr_clock(TICK_GPTMR);

    gptmr_channel_config_t cfg;
    gptmr_channel_get_default_config(TICK_GPTMR, &cfg);
    cfg.reload = freq / 100U; /* 10 ms */
    cfg.enable_cmp_output = false;
    gptmr_channel_config(TICK_GPTMR, TICK_CH, &cfg, false);
    gptmr_enable_irq(TICK_GPTMR, GPTMR_CH_RLD_IRQ_MASK(TICK_CH));
    intc_m_enable_irq_with_priority(TICK_IRQ, 1);
    gptmr_start_counter(TICK_GPTMR, TICK_CH);
}

int main(void)
{
    board_init();

    /* Route application printf output over the UART1 link to the master. */
    board_init_uart(HPM_UART1);
    console_config_t console_cfg = {
        .type = CONSOLE_TYPE_UART,
        .base = (uint32_t)HPM_UART1,
        .src_freq_in_hz = clock_get_frequency(clock_uart1),
        .baudrate = 115200U,
    };
    if (console_init(&console_cfg) != status_success) {
        printf("[slave-emu] UART1 console init FAIL\n");
        return 1;
    }
    printf("[slave-emu] UART1 bridge ready (TX=PY07, RX=PY06, 115200 8N1)\n");

    can_slave_init();
    spi_slave_init();
    i2c_slave_init();
    tick_init();
    printf("[slave-emu] CAN + SPI + I2C emulators ready\n");
    while (1) {
        if (s_tick != 0U) {
            s_tick = 0;
            can_slave_poll();
            spi_slave_poll();
            i2c_slave_poll();
            slave_cmd_poll(); /* host-pushed CFG lines over the UART bridge */
        }
    }
}
