/**
 * @file i2c_slave.c
 * @brief RAM-backed I2C EEPROM emulation at address 0x50.
 */

#include "i2c_slave.h"

#include <stdio.h>
#include "board.h"
#include "hpm_clock_drv.h"
#include "hpm_i2c_drv.h"

#define TEST_I2C               BOARD_APP_I2C_BASE
#define TEST_I2C_IRQ           BOARD_APP_I2C_IRQ
#define TEST_I2C_SLAVE_ADDRESS (0x50U)

#define EEPROM_SIZE 256U

static uint8_t eeprom_mem[EEPROM_SIZE];

/* Emulator state, updated in the ISR and consumed by poll */
static volatile uint32_t rx_cnt;    /* bytes received in the current write phase */
static volatile bool     rx_active; /* current phase: master -> slave (write) */
static volatile bool     tx_active; /* current phase: slave -> master (read) */
static volatile uint32_t tx_sent;   /* bytes transmitted in the current read phase */
static volatile uint8_t  last_reg;  /* register offset for the next read */

/* Event log, printed from poll (never from the ISR) */
static volatile bool     evt_pending;
static volatile bool     evt_was_write;
static volatile uint8_t  evt_reg;
static volatile uint32_t evt_len;

static void log_event(bool is_write, uint8_t reg, uint32_t len)
{
    evt_pending   = true;
    evt_was_write = is_write;
    evt_reg       = reg;
    evt_len       = len;
}

static void init_slave_i2c_pins(void)
{
    HPM_IOC->PAD[IOC_PAD_PY02].FUNC_CTL = IOC_PY02_FUNC_CTL_I2C0_SCL | IOC_PAD_FUNC_CTL_LOOP_BACK_MASK;
    HPM_PIOC->PAD[IOC_PAD_PY02].FUNC_CTL = PIOC_PY02_FUNC_CTL_SOC_PY_02;
    HPM_IOC->PAD[IOC_PAD_PY02].PAD_CTL = IOC_PAD_PAD_CTL_OD_SET(1) |
                                         IOC_PAD_PAD_CTL_PE_SET(1) |
                                         IOC_PAD_PAD_CTL_PS_SET(1);
    HPM_IOC->PAD[IOC_PAD_PY03].FUNC_CTL = IOC_PY03_FUNC_CTL_I2C0_SDA | IOC_PAD_FUNC_CTL_LOOP_BACK_MASK;
    HPM_PIOC->PAD[IOC_PAD_PY03].FUNC_CTL = PIOC_PY03_FUNC_CTL_SOC_PY_03;
    HPM_IOC->PAD[IOC_PAD_PY03].PAD_CTL = IOC_PAD_PAD_CTL_OD_SET(1) |
                                         IOC_PAD_PAD_CTL_PE_SET(1) |
                                         IOC_PAD_PAD_CTL_PS_SET(1);
}

SDK_DECLARE_EXT_ISR_M(TEST_I2C_IRQ, i2c_isr)
void i2c_isr(void)
{
    volatile uint32_t status = i2c_get_status(TEST_I2C);

    /* A master addressed us; direction decides whether we send or receive */
    if (status & I2C_EVENT_ADDRESS_HIT) {
        /*
         * Direction is from the slave's point of view:
         *   SLAVE_READ  (0) = master is writing to us -> we receive
         *   SLAVE_WRITE (1) = master is reading from us -> we transmit
         */
        if (I2C_DIR_SLAVE_READ == i2c_get_direction(TEST_I2C)) {
            rx_active = true;               /* receive phase */
            rx_cnt    = 0;
            i2c_enable_irq(TEST_I2C, I2C_EVENT_FIFO_FULL);
        } else {
            rx_active = false;              /* transmit phase */
            tx_active = true;
            tx_sent   = 0;
            i2c_enable_irq(TEST_I2C, I2C_EVENT_FIFO_EMPTY);
        }
        i2c_clear_status(TEST_I2C, I2C_EVENT_ADDRESS_HIT);
        /*
         * Keep ADDRHIT always enabled: a repeated START (register read
         * sequence) raises a second address hit that must also be serviced,
         * and disabling it here would dead-lock the slave until a STOP.
         */
        i2c_enable_irq(TEST_I2C, I2C_EVENT_ADDRESS_HIT);
    }

    /* Receive: [reg][data...], first byte is the offset */
    if (status & I2C_EVENT_FIFO_FULL) {
        while (!i2c_fifo_is_empty(TEST_I2C)) {
            uint8_t b = i2c_read_byte(TEST_I2C);
            if (rx_active) {
                if (rx_cnt == 0) {
                    last_reg = b;
                } else {
                    eeprom_mem[(last_reg + rx_cnt - 1) & (EEPROM_SIZE - 1)] = b;
                }
                rx_cnt++;
            }
        }
    }

    /* Transmit: reply with mem[last_reg...], wrapped at the end */
    if ((status & I2C_EVENT_FIFO_EMPTY) &&
        (i2c_get_irq_setting(TEST_I2C) & I2C_EVENT_FIFO_EMPTY)) {
        while (!i2c_fifo_is_full(TEST_I2C)) {
            i2c_write_byte(TEST_I2C, eeprom_mem[(last_reg + tx_sent) & (EEPROM_SIZE - 1)]);
            tx_sent++;
        }
    }

    /* Transaction complete (STOP; also fires on repeated START on some SoCs) */
    if (status & I2C_EVENT_TRANSACTION_COMPLETE) {
        /* Drain residual FIFO bytes not covered by the FIFO_FULL edge */
        if (rx_active) {
            while (!i2c_fifo_is_empty(TEST_I2C)) {
                uint8_t b = i2c_read_byte(TEST_I2C);
                if (rx_cnt == 0) {
                    last_reg = b;
                } else {
                    eeprom_mem[(last_reg + rx_cnt - 1) & (EEPROM_SIZE - 1)] = b;
                }
                rx_cnt++;
            }
        }
        if (rx_active && (rx_cnt > 1)) {
            log_event(true, last_reg, rx_cnt - 1);      /* write */
        } else if (tx_active) {
            log_event(false, last_reg, tx_sent);        /* read */
        }
        rx_active = false;
        tx_active = false;
        i2c_disable_irq(TEST_I2C, I2C_EVENT_FIFO_FULL | I2C_EVENT_FIFO_EMPTY);
        i2c_enable_irq(TEST_I2C, I2C_EVENT_ADDRESS_HIT | I2C_EVENT_TRANSACTION_COMPLETE);
        i2c_clear_status(TEST_I2C, I2C_EVENT_TRANSACTION_COMPLETE);
    }
}

void i2c_slave_init(void)
{
    uint32_t freq;
    i2c_config_t config;

    freq = board_init_i2c_clock(TEST_I2C);
    init_slave_i2c_pins();

    config.i2c_mode = i2c_mode_normal;
    config.is_10bit_addressing = false;
    if (i2c_init_slave(TEST_I2C, freq, &config, TEST_I2C_SLAVE_ADDRESS) != status_success) {
        printf("[i2c-slave] init FAIL\n");
        while (1) {
        }
    }

    printf("[i2c-slave] I2C0 EEPROM emu ready (addr=0x%02X, %uB, SCL=PY02/P5[28], SDA=PY03/P5[27])\n",
           TEST_I2C_SLAVE_ADDRESS, EEPROM_SIZE);
    intc_m_enable_irq_with_priority(TEST_I2C_IRQ, 1);
    i2c_enable_irq(TEST_I2C, I2C_EVENT_ADDRESS_HIT | I2C_EVENT_TRANSACTION_COMPLETE);
}

void i2c_slave_poll(void)
{
    if (!evt_pending) {
        return;
    }
    evt_pending = false;
    if (evt_was_write) {
        printf("[i2c-slave] W@0x%02X n=%u\n", evt_reg, (unsigned)evt_len);
    } else {
        printf("[i2c-slave] R@0x%02X n=%u\n", evt_reg, (unsigned)evt_len);
    }
}
