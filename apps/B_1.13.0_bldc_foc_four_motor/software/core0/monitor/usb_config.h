/*
 * Copyright (c) 2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * CherryUSB device configuration for HPM Monitor; HPM Monitor 的 CherryUSB 设备配置。
 */

#ifndef FOUR_MOTOR_USB_CONFIG_H
#define FOUR_MOTOR_USB_CONFIG_H

#include <stdio.h>

#define CONFIG_USB_PRINTF(...)              do { } while (0)
#define CONFIG_USB_DBG_LEVEL                (0)
#define CONFIG_USB_ALIGN_SIZE               (4U)
#define CONFIG_USBDEV_ADVANCE_DESC

#define USBD_VID                            (0x34B7U)
#define USBD_PID                            (0xFFFFU)
#define USBD_MAX_POWER                      (100U)

#define USB_NOCACHE_RAM_SECTION             __attribute__((section(".noncacheable")))

#define CONFIG_USBDEV_REQUEST_BUFFER_LEN    (512U)
#define CONFIG_USBDEV_MAX_BUS               (1U)
#define CONFIG_USBDEV_EP_NUM                (8U)

/**
 * @brief CherryUSB builds its common USB core with host structures enabled as well.
 * These limits are required by that core even though Monitor uses USB device CDC only.
 *        ;CherryUSB 公共核心即使仅用 CDC 设备模式，也需要主机侧结构容量定义。
 */
#define CONFIG_USBHOST_MAX_RHPORTS           (1U)
#define CONFIG_USBHOST_MAX_EXTHUBS           (1U)
#define CONFIG_USBHOST_MAX_EHPORTS           (4U)
#define CONFIG_USBHOST_MAX_INTERFACES        (8U)
#define CONFIG_USBHOST_MAX_INTF_ALTSETTINGS  (2U)
#define CONFIG_USBHOST_MAX_ENDPOINTS         (8U)
#define CONFIG_USBHOST_MAX_CDC_ACM_CLASS     (4U)
#define CONFIG_USBHOST_MAX_HID_CLASS         (4U)
#define CONFIG_USBHOST_MAX_MSC_CLASS         (2U)
#define CONFIG_USBHOST_MAX_AUDIO_CLASS       (1U)
#define CONFIG_USBHOST_MAX_VIDEO_CLASS       (1U)
#define CONFIG_USBHOST_DEV_NAMELEN           (16U)
#define CONFIG_USBHOST_REQUEST_BUFFER_LEN    (512U)
#define CONFIG_USBHOST_CONTROL_TRANSFER_TIMEOUT (500U)
#define CONFIG_USBHOST_MSC_TIMEOUT           (5000U)
#define CONFIG_USBHOST_MAX_BUS               (1U)
#define CONFIG_USBHOST_PIPE_NUM              (5U)
#define CONFIG_USB_EHCI_HPMICRO              (1U)
#define CONFIG_USB_EHCI_HCCR_OFFSET          (0x100U)
#define CONFIG_USB_EHCI_FRAME_LIST_SIZE      (1024U)
#define CONFIG_USB_EHCI_QTD_NUM              (8U)

#ifndef CONFIG_HPM_USBD_BASE
#define CONFIG_HPM_USBD_BASE                HPM_USB0
#endif
#ifndef CONFIG_HPM_USBD_IRQn
#define CONFIG_HPM_USBD_IRQn                IRQn_USB0
#endif

#endif /* FOUR_MOTOR_USB_CONFIG_H */
