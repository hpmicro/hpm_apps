/*
 * Copyright (c) 2022-2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include "hpm_soc.h"
#include "usbd_core.h"
#include "usbd_cdc.h"
#include "usb_config.h"
#include "monitor_task.h"
#include "monitor.h"
#include "monitor_ticktime.h"

/*!< endpoint address */
#define CDC_IN_EP 0x81
#define CDC_OUT_EP 0x01
#define CDC_INT_EP 0x83

/*!< config descriptor size */
#define USB_CONFIG_SIZE (9 + CDC_ACM_DESCRIPTOR_LEN)

static const uint8_t device_descriptor[] = {
    USB_DEVICE_DESCRIPTOR_INIT(USB_2_0, 0xEF, 0x02, 0x01, USBD_VID, USBD_PID, 0x0100, 0x01)};

static const uint8_t config_descriptor_hs[] = {
    USB_CONFIG_DESCRIPTOR_INIT(USB_CONFIG_SIZE, 0x02, 0x01, USB_CONFIG_BUS_POWERED, USBD_MAX_POWER),
    CDC_ACM_DESCRIPTOR_INIT(0x00, CDC_INT_EP, CDC_OUT_EP, CDC_IN_EP, USB_BULK_EP_MPS_HS, 0x02),
};

static const uint8_t config_descriptor_fs[] = {
    USB_CONFIG_DESCRIPTOR_INIT(USB_CONFIG_SIZE, 0x02, 0x01, USB_CONFIG_BUS_POWERED, USBD_MAX_POWER),
    CDC_ACM_DESCRIPTOR_INIT(0x00, CDC_INT_EP, CDC_OUT_EP, CDC_IN_EP, USB_BULK_EP_MPS_FS, 0x02),
};

static const uint8_t device_quality_descriptor[] = {
    USB_DEVICE_QUALIFIER_DESCRIPTOR_INIT(USB_2_0, 0xEF, 0x02, 0x01, 0x01),
};

static const uint8_t other_speed_config_descriptor_hs[] = {
    USB_OTHER_SPEED_CONFIG_DESCRIPTOR_INIT(USB_CONFIG_SIZE, 0x02, 0x01, USB_CONFIG_BUS_POWERED, USBD_MAX_POWER),
    CDC_ACM_DESCRIPTOR_INIT(0x00, CDC_INT_EP, CDC_OUT_EP, CDC_IN_EP, USB_BULK_EP_MPS_FS, 0x02),
};

static const uint8_t other_speed_config_descriptor_fs[] = {
    USB_OTHER_SPEED_CONFIG_DESCRIPTOR_INIT(USB_CONFIG_SIZE, 0x02, 0x01, USB_CONFIG_BUS_POWERED, USBD_MAX_POWER),
    CDC_ACM_DESCRIPTOR_INIT(0x00, CDC_INT_EP, CDC_OUT_EP, CDC_IN_EP, USB_BULK_EP_MPS_HS, 0x02),
};

static const char* string_descriptors[] = {
    (const char[]){0x09, 0x04}, /* Langid */
    "HPMicro",                  /* Manufacturer */
    "HPMicro CDC DEMO",         /* Product */
    "2024051702",               /* Serial Number */
};

static const uint8_t* device_descriptor_callback(uint8_t speed)
{
    (void)speed;

    return device_descriptor;
}

static const uint8_t* config_descriptor_callback(uint8_t speed)
{
    if (speed == USB_SPEED_HIGH)
    {
        return config_descriptor_hs;
    }
    else if (speed == USB_SPEED_FULL)
    {
        return config_descriptor_fs;
    }
    else
    {
        return NULL;
    }
}

static const uint8_t* device_quality_descriptor_callback(uint8_t speed)
{
    (void)speed;

    return device_quality_descriptor;
}

static const uint8_t* other_speed_config_descriptor_callback(uint8_t speed)
{
    if (speed == USB_SPEED_HIGH)
    {
        return other_speed_config_descriptor_hs;
    }
    else if (speed == USB_SPEED_FULL)
    {
        return other_speed_config_descriptor_fs;
    }
    else
    {
        return NULL;
    }
}

static const char* string_descriptor_callback(uint8_t speed, uint8_t index)
{
    (void)speed;

    if (index >= (sizeof(string_descriptors) / sizeof(char*)))
    {
        return NULL;
    }
    return string_descriptors[index];
}

const struct usb_descriptor cdc_descriptor = {
    .device_descriptor_callback = device_descriptor_callback,
    .config_descriptor_callback = config_descriptor_callback,
    .device_quality_descriptor_callback = device_quality_descriptor_callback,
    .other_speed_descriptor_callback = other_speed_config_descriptor_callback,
    .string_descriptor_callback = string_descriptor_callback,
};

static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t read_buffer[MONITOR_PROFILE_MAXSIZE];
// static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t write_buffer[2048];
static volatile bool ep_tx_busy_flag;

/* 发送分片：大帧拆成多片逐片发送，避免瞬时冲击主机 USB CDC 接收缓冲导致丢字节 */
#define MONITOR_TX_CHUNK (8196)
#define MONITOR_TX_INTERVAL_MS (5)

typedef struct
{
    uint8_t* data;
    uint32_t remaining;
    uint32_t total_len;
    uint8_t zlp_pending;
} monitor_tx_t;
static monitor_tx_t s_tx;
static volatile uint8_t s_tx_pending_next; /* 中断里标记：有下一片待主循环发送 */
static uint32_t s_tx_last_send_ms;         /* 上一次发送时刻，用于片间节流 */
static int usbd_channel_input(uint8_t* data, uint32_t length);

static void usbd_event_handler(uint8_t busid, uint8_t event)
{
    switch (event)
    {
        case USBD_EVENT_RESET:
            break;
        case USBD_EVENT_CONNECTED:
            break;
        case USBD_EVENT_DISCONNECTED:
            break;
        case USBD_EVENT_RESUME:
            break;
        case USBD_EVENT_SUSPEND:
            break;
        case USBD_EVENT_CONFIGURED:
            /* setup first out ep read transfer */
            usbd_ep_start_read(busid, CDC_OUT_EP, &read_buffer[0], usbd_get_ep_mps(busid, CDC_OUT_EP));
            break;
        case USBD_EVENT_SET_REMOTE_WAKEUP:
            break;
        case USBD_EVENT_CLR_REMOTE_WAKEUP:
            break;

        default:
            break;
    }
}

int usbd_channel_output(uint8_t* data, uint32_t length)
{
    if (ep_tx_busy_flag)
        return -1;

    s_tx.data = data;
    s_tx.remaining = length;
    s_tx.total_len = length;
    s_tx.zlp_pending = 0;
    s_tx_pending_next = 0;
    s_tx_last_send_ms = tick_time_ms_read32();

    /* 发送第一片 */
    uint32_t chunk = (length > MONITOR_TX_CHUNK) ? MONITOR_TX_CHUNK : length;
    usbd_ep_start_write(0, CDC_IN_EP, data, chunk);
    s_tx.data += chunk;
    s_tx.remaining -= chunk;
    ep_tx_busy_flag = true;
    return 0;
}

void usbd_cdc_acm_bulk_out(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    usbd_ep_start_read(busid, ep, &read_buffer[0], MONITOR_PROFILE_MAXSIZE);
    // usbd_ep_start_read(busid, ep, &read_buffer[0], usbd_get_ep_mps(busid, ep));

    usbd_channel_input(read_buffer, (uint16_t)nbytes);
    // usbd_ep_start_write(busid, CDC_IN_EP, &read_buffer[0], nbytes);
}

void usbd_cdc_acm_bulk_in(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)nbytes; /* 发送完整性与分片状态由 s_tx 状态机维护，无需单次 IN 字节数 */
    if (s_tx.zlp_pending)
    {
        /* ZLP 完成，整帧发送结束 */
        s_tx.zlp_pending = 0;
        s_tx.data = NULL;
        s_tx.remaining = 0;
        s_tx.total_len = 0;
        ep_tx_busy_flag = false;
    }
    else if (s_tx.remaining > 0)
    {
        /* 本片完成；下一片交给主循环按间隔调度发送 */
        s_tx_pending_next = 1;
        /* ep_tx_busy_flag 保持 true，防止 buffer 取新帧 */
    }
    else
    {
        /* 全部数据片发完 */
        if (s_tx.total_len && (s_tx.total_len % usbd_get_ep_mps(busid, ep)) == 0)
        {
            /* 帧长是 MPS 整数倍，需发 ZLP 表示传输结束 */
            s_tx.zlp_pending = 1;
            usbd_ep_start_write(busid, ep, NULL, 0);
        }
        else
        {
            s_tx.data = NULL;
            s_tx.remaining = 0;
            s_tx.total_len = 0;
            ep_tx_busy_flag = false;
        }
    }
}

/*!< endpoint call back */
struct usbd_endpoint cdc_out_ep = {.ep_addr = CDC_OUT_EP, .ep_cb = usbd_cdc_acm_bulk_out};

struct usbd_endpoint cdc_in_ep = {.ep_addr = CDC_IN_EP, .ep_cb = usbd_cdc_acm_bulk_in};

static struct usbd_interface intf0;
static struct usbd_interface intf1;
extern void USBD_IRQHandler(uint8_t busid);

/* function ------------------------------------------------------------------*/

void cdc_acm_init(uint8_t busid, uint32_t reg_base)
{
    usbd_desc_register(busid, &cdc_descriptor);
    usbd_add_interface(busid, usbd_cdc_acm_init_intf(busid, &intf0));
    usbd_add_interface(busid, usbd_cdc_acm_init_intf(busid, &intf1));
    usbd_add_endpoint(busid, &cdc_out_ep);
    usbd_add_endpoint(busid, &cdc_in_ep);
    usbd_initialize(busid, reg_base, usbd_event_handler);
}

int usbd_channel_input(uint8_t* data, uint32_t length)
{
    uint32_t drop, expect;
    monitor_task_input_process(data, length, &drop, &expect);
    return 0;
}

/* 主循环调度：按间隔发送下一片，避免背靠背瞬时冲击主机 CDC 接收缓冲 */
void monitor_usb_tx_poll(void)
{
    if (!s_tx_pending_next)
        return;

    uint32_t now_ms = tick_time_ms_read32();
    if ((uint32_t)(now_ms - s_tx_last_send_ms) < MONITOR_TX_INTERVAL_MS)
        return;

    s_tx_pending_next = 0;
    s_tx_last_send_ms = now_ms;
    uint32_t chunk = (s_tx.remaining > MONITOR_TX_CHUNK) ? MONITOR_TX_CHUNK : s_tx.remaining;
    usbd_ep_start_write(0, CDC_IN_EP, s_tx.data, chunk);
    s_tx.data += chunk;
    s_tx.remaining -= chunk;
    ep_tx_busy_flag = true;
}

int monitor_init(void)
{
    board_init_usb(MONITOR_USB_BASE);
    intc_set_irq_priority(MONITOR_USB_IRQ, MONITOR_USB_PRIORITY);

    monitor_task_init();

    monitor_task_output_register(usbd_channel_output);

    cdc_acm_init(MONITOR_USB_BUSID, (uint32_t)MONITOR_USB_BASE);

#ifdef CONFIG_USB_POLLING_ENABLE
    intc_m_disable_irq(MONITOR_USB_IRQ);
#endif
    return 0;
}

void monitor_handle(void)
{
    monitor_task_handle();
    monitor_usb_tx_poll();
#ifdef CONFIG_USB_POLLING_ENABLE
    USBD_IRQHandler(MONITOR_USB_BUSID);
#endif
}

bool monitor_send_is_idle(void)
{
    if (ep_tx_busy_flag)
        return false;
    return true;
}