/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#ifndef ESC_DSHOT_H
#define ESC_DSHOT_H

#include <stdint.h>

#define ESC_DSHOT_SPI_TIMING_DIV 49 //div = spi_freq/spi_sclk/2-1 div, SPI SCLK needs to be twice the DSHOT frequency.
#define ESC_DSHOT_FRAME_INTERVAL_TIMING 240

/**
 * @brief Initialize DShot communication hardware for all 4 motors.
 *
 * Configures clock groups, TRGM routing, DMAMUX, and HDMA linked
 * descriptor chains for 4-channel symmetric DShot capture.
 */
void esc_dshot_init(void);

/**
 * @brief Process raw DShot timer capture value.
 *
 * @param data  32-bit timer capture value from SPI RX
 * @return      Decoded DShot frame (11-bit throttle + CRC), or -1 on CRC fail
 */
int16_t esc_dshot_process(uint32_t data);

/**
 * @brief Get the latest valid DShot data for a specific motor.
 *
 * @param motor  Motor index (0-3)
 * @return       Decoded DShot value, or -1 on CRC fail
 */
int16_t esc_dshot_get(uint8_t motor);

#endif /* ESC_DSHOT_H */
