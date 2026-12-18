/**
 * @file usb_desc.h
 * @brief USB endpoint addresses, interface indices and DMA buffer attributes.
 */

/*
 * usb6in1_converter USB descriptor and endpoint allocation
 *
 * Interface layout:
 *   Interface 0-1 : CDC ACM (UART tunnel)
 *   Interface 2   : WinUSB Bulk (SPI tunnel, TUN_ID_SPI=0x01)
 *   Interface 3   : WinUSB Bulk (PWM tunnel, TUN_ID_PWM=0x03)
 *   Interface 4   : WinUSB Bulk (CAN tunnel, TUN_ID_CAN=0x02)
 *   Interface 5   : WinUSB Bulk (I2C tunnel, TUN_ID_I2C=0x04)
 *   Interface 6   : WinUSB Bulk (GPIO tunnel, TUN_ID_GPIO=0x05)
 *
 * Endpoint allocation:
 *   CDC:  OUT 0x02 / IN 0x81 / INT 0x83
 *   SPI:  OUT 0x01 / IN 0x84
 *   PWM:  OUT 0x05 / IN 0x85
 *   CAN:  OUT 0x06 / IN 0x86
 *   I2C:  OUT 0x07 / IN 0x87
 *   GPIO: OUT 0x08 / IN 0x88
 */

#ifndef USB_DESC_H
#define USB_DESC_H

#include "hpm_common.h"

#define USBD_PID_USB6IN1 0x6FFF /* HPM_APPS PID */

/* USB/DMA scratch buffers are placed in AHB_SRAM instead of DLM.
 *
 * DLM (core-local data RAM) is the scarcest pool on HPM5300 (128KB, and this
 * app runs a 48KB FreeRTOS heap out of it). AHB_SRAM is the system SRAM that
 * the DMA masters reach directly - it already holds the 16KB UART RX ring.
 * HPM5300 has no data cache, so USB_NOCACHE_RAM_SECTION ("non-cacheable") is
 * a portability leftover here, not a coherency requirement; these buffers are
 * written by the CPU before a transfer and consumed by DMA after it, so an
 * AHB_SRAM placement is equivalent and much cheaper in DLM terms. */
#define TUN_DMA_BUF_ATTR ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 32)

/* Endpoint addresses */
#define EP_SPI_OUT 0x01
#define EP_SPI_IN  0x84
#define EP_PWM_OUT 0x05
#define EP_PWM_IN  0x85
#define EP_CAN_OUT 0x06
#define EP_CAN_IN  0x86
#define EP_I2C_OUT 0x07
#define EP_I2C_IN  0x87
#define EP_GPIO_OUT 0x08
#define EP_GPIO_IN  0x88

/* Interface numbers (0-1 CDC, 2 SPI, 3 PWM, 4 CAN, 5 I2C, 6 GPIO) */
#define INTF_SPI  2
#define INTF_PWM  3
#define INTF_CAN  4
#define INTF_I2C  5
#define INTF_GPIO 6

#endif /* USB_DESC_H */
