/**
 * @file i2c_slave.h
 * @brief I2C EEPROM emulator initialization and polling API.
 */

/*
 * I2C slave emulator (I2C0, PY02 SCL / PY03 SDA).
 *
 * Emulates a 256-byte EEPROM (AT24C02-like) at 7-bit address 0x50:
 *   write: [reg][data...]        -> data stored at mem[reg...]
 *   read : [reg] + repeated start -> slave replies mem[reg...]
 *
 * HPM6E00 uses a dual-IOC pad: HPM_IOC picks the function, HPM_PIOC picks
 * the SOC mux. The board init_i2c0_pins() enables LOOP_BACK; the slave pin
 * setup here replicates it fully with open-drain + pull-up.
 *
 * poll() prints the last completed transaction.
 */

#ifndef I2C_SLAVE_H
#define I2C_SLAVE_H

/** @brief Initialize the 256-byte RAM EEPROM emulator at I2C address 0x50. */
void i2c_slave_init(void);
/** @brief Report the latest completed EEPROM transaction. */
void i2c_slave_poll(void);

#endif /* I2C_SLAVE_H */
