/**
 * @file slave_cmd.h
 * @brief Periodic UART1 command service entry point.
 */

/*
 * Slave-side configuration channel (see slave_cmd.c).
 *
 * Polled from the 10ms tick in main(): the host app writes ASCII command
 * lines over the UART1 bridge when the user applies a CAN or SPI
 * configuration, so the slave follows the host instead of needing a rebuild.
 */

#ifndef SLAVE_CMD_H
#define SLAVE_CMD_H

/** @brief Consume UART1 command bytes and execute complete CR/LF-terminated lines. */
void slave_cmd_poll(void);

#endif /* SLAVE_CMD_H */
