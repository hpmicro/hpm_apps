/**
 * @file can_slave.h
 * @brief Test slave CAN initialization and runtime configuration API.
 */

/*
 * CAN slave emulator (MCAN4, PZ00/PZ01).
 *
 * The baudrate is agreed in advance, exactly like a real USB-CAN
 * adapter: the host picks a rate and the peer is configured to match.
 * No auto-detection. Any frame received on the bus is printed and echoed
 * back with its attributes preserved (ext/RTR/FD/BRS), so a single
 * usb6in1 send verifies both directions.
 *
 * The rate can also be changed at run time from the host: the usb6in1 app
 * sends "CFG CAN <baud> [FD <data_baud>]" over the UART bridge and
 * slave_cmd.c calls can_slave_set_config() (so both ends follow one click).
 */

#ifndef CAN_SLAVE_H
#define CAN_SLAVE_H

#include <stdbool.h>
#include <stdint.h>

/** @brief Initialize the CAN test node and enable its configured test traffic. */
void can_slave_init(void);
/** @brief Service pending echo and periodic traffic once per 10 ms tick. */
void can_slave_poll(void);

/**
 * @brief Reconfigure the test node while preserving its pause state.
 * @param baud Arbitration rate in bits per second.
 * @param fd Enable CAN FD when true.
 * @param data_baud FD data rate; zero selects the arbitration rate.
 * @return Zero on success, non-zero on initialization failure.
 */
int can_slave_set_config(uint32_t baud, bool fd, uint32_t data_baud);
/** @brief Stop CAN communication and discard pending echo state. */
void can_slave_pause(void);
/** @brief Reinitialize with saved parameters and resume communication; return zero on success. */
int can_slave_resume(void);

#endif /* CAN_SLAVE_H */
