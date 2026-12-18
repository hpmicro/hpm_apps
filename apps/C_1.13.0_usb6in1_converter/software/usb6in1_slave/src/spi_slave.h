/**
 * @file spi_slave.h
 * @brief SPI slave initialization and CPOL/CPHA configuration API.
 */

/*
 * SPI7 uses PF27 CS / PF26 SCLK / PF28 MISO / PF29 MOSI.
 * Received data is loaded into the TX FIFO after CS release and returned
 * during the next transaction. The initial frame uses preloaded idle data.
 * Keep consecutive frame lengths equal when checking the delayed echo.
 */

#ifndef SPI_SLAVE_H
#define SPI_SLAVE_H

#include <stdint.h>

/** @brief Initialize SPI7 for MSB-first, 8-bit previous-frame echo. */
void spi_slave_init(void);
/** @brief Service completed SPI transaction reporting. */
void spi_slave_poll(void);

/* Re-apply the SPI mode at run time (the host pushes it over the UART bridge,
 * see slave_cmd.c). Bit order stays MSB-first, frame size stays 8 bit. */
/** @brief Apply CPOL and CPHA (each 0 or 1) and reset the receive frame state. */
void spi_slave_set_mode(uint8_t cpol, uint8_t cpha);

#endif /* SPI_SLAVE_H */
