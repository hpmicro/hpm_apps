/**
 * @file usb_ep.c
 * @brief USB endpoint callbacks and tunnel task handoff.
 */

/*
 * usb6in1_converter USB endpoint layer (endpoint routing)
 *
 * Each tunnel owns an independent IN/OUT endpoint pair, buffer and
 * semaphores:
 *   OUT endpoint callback: copy packet into the tunnel tun buffer, then
 *   give cmd_sem to wake the tunnel task.
 *   IN endpoint callback: give in_sem when a packet is fully sent
 *   (ZLP handling kept).
 *
 * Event handling (USBD_EVENT_CONFIGURED): arm all OUT endpoint reads.
 */

#include "usbd_core.h"
#include <string.h>
#include "FreeRTOS.h"
#include "semphr.h"
#include "usb_desc.h"
#include "cdc_acm.h"
#include "tun_proto.h"

/* OUT endpoint receive buffer. A frame is at most TUN_HEADER_LEN + payload
 * (4 + 512 = 516B), so 640B leaves slack without wasting 2KB per tunnel per
 * buffer (there are 5 tunnels x 2 buffers). Raising TUN_MAX_PAYLOAD requires
 * raising this too - the check below makes that impossible to forget. */
#define TUN_RX_BUF_SIZE 640
#if TUN_RX_BUF_SIZE < (TUN_HEADER_LEN + TUN_MAX_PAYLOAD)
#error "TUN_RX_BUF_SIZE must cover TUN_HEADER_LEN + TUN_MAX_PAYLOAD"
#endif

/* ==================== SPI tunnel handoff ==================== */
USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t spi_read_buf[TUN_RX_BUF_SIZE];
USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t spi_tun_buf[TUN_RX_BUF_SIZE];
SemaphoreHandle_t spi_cmd_sem; /* OUT cmd arrived -> wake spi_task */
SemaphoreHandle_t spi_in_sem;  /* IN packet sent -> release spi send wait */

/* ==================== PWM tunnel handoff ==================== */
USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t pwm_read_buf[TUN_RX_BUF_SIZE];
USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t pwm_tun_buf[TUN_RX_BUF_SIZE];
SemaphoreHandle_t pwm_cmd_sem; /* OUT cmd arrived -> wake pwm_task */
SemaphoreHandle_t pwm_in_sem;  /* IN packet sent -> release pwm send wait */

/* ==================== CAN tunnel handoff ==================== */
USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t can_read_buf[TUN_RX_BUF_SIZE];
USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t can_tun_buf[TUN_RX_BUF_SIZE];
SemaphoreHandle_t can_cmd_sem; /* OUT cmd arrived -> wake can_task */
SemaphoreHandle_t can_in_sem;  /* IN packet sent -> release usb_tx_task */

/* ==================== I2C tunnel handoff ==================== */
USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t i2c_read_buf[TUN_RX_BUF_SIZE];
USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t i2c_tun_buf[TUN_RX_BUF_SIZE];
SemaphoreHandle_t i2c_cmd_sem; /* OUT cmd arrived -> wake i2c_task */
SemaphoreHandle_t i2c_in_sem;  /* IN packet sent -> release i2c send wait */

/* ==================== GPIO tunnel handoff ==================== */
USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t gpio_read_buf[TUN_RX_BUF_SIZE];
USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t gpio_tun_buf[TUN_RX_BUF_SIZE];
SemaphoreHandle_t gpio_cmd_sem; /* OUT cmd arrived -> wake gpio_task */
SemaphoreHandle_t gpio_in_sem;  /* IN packet sent -> release gpio send wait */

/* ==================== OUT callbacks (PC -> board) ==================== */
void usbd_winusb_spi_out(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    memcpy(spi_tun_buf, spi_read_buf, nbytes);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(spi_cmd_sem, &woken);
    portYIELD_FROM_ISR(woken);
    usbd_ep_start_read(busid, ep, spi_read_buf, TUN_RX_BUF_SIZE);
}

void usbd_winusb_pwm_out(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    memcpy(pwm_tun_buf, pwm_read_buf, nbytes);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(pwm_cmd_sem, &woken);
    portYIELD_FROM_ISR(woken);
    usbd_ep_start_read(busid, ep, pwm_read_buf, TUN_RX_BUF_SIZE);
}

void usbd_winusb_can_out(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    memcpy(can_tun_buf, can_read_buf, nbytes);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(can_cmd_sem, &woken);
    portYIELD_FROM_ISR(woken);
    usbd_ep_start_read(busid, ep, can_read_buf, TUN_RX_BUF_SIZE);
}

void usbd_winusb_i2c_out(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    memcpy(i2c_tun_buf, i2c_read_buf, nbytes);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(i2c_cmd_sem, &woken);
    portYIELD_FROM_ISR(woken);
    usbd_ep_start_read(busid, ep, i2c_read_buf, TUN_RX_BUF_SIZE);
}

void usbd_winusb_gpio_out(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    memcpy(gpio_tun_buf, gpio_read_buf, nbytes);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(gpio_cmd_sem, &woken);
    portYIELD_FROM_ISR(woken);
    usbd_ep_start_read(busid, ep, gpio_read_buf, TUN_RX_BUF_SIZE);
}

/* ==================== IN callbacks (board -> PC, send complete) ==================== */
static void usbd_winusb_spi_in(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    if (((nbytes % usbd_get_ep_mps(busid, ep)) == 0) && nbytes) {
        /* Full packet -> send ZLP to terminate (re-entered with nbytes=0) */
        usbd_ep_start_write(busid, ep, NULL, 0);
        return;
    }
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(spi_in_sem, &woken);
    portYIELD_FROM_ISR(woken);
}

static void usbd_winusb_pwm_in(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    if (((nbytes % usbd_get_ep_mps(busid, ep)) == 0) && nbytes) {
        usbd_ep_start_write(busid, ep, NULL, 0);
        return;
    }
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(pwm_in_sem, &woken);
    portYIELD_FROM_ISR(woken);
}

static void usbd_winusb_can_in(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    if (((nbytes % usbd_get_ep_mps(busid, ep)) == 0) && nbytes) {
        usbd_ep_start_write(busid, ep, NULL, 0);
        return;
    }
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(can_in_sem, &woken);
    portYIELD_FROM_ISR(woken);
}

static void usbd_winusb_i2c_in(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    if (((nbytes % usbd_get_ep_mps(busid, ep)) == 0) && nbytes) {
        usbd_ep_start_write(busid, ep, NULL, 0);
        return;
    }
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(i2c_in_sem, &woken);
    portYIELD_FROM_ISR(woken);
}

static void usbd_winusb_gpio_in(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    if (((nbytes % usbd_get_ep_mps(busid, ep)) == 0) && nbytes) {
        usbd_ep_start_write(busid, ep, NULL, 0);
        return;
    }
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(gpio_in_sem, &woken);
    portYIELD_FROM_ISR(woken);
}

/* Send one frame via the tunnel's IN endpoint (async; completion is
 * reported by the IN callback). Used by all tunnel tasks. */
void usb_ep_start_write(uint8_t ep, uint8_t *data, uint32_t len)
{
    usbd_ep_start_write(0, ep, data, len);
}

/* ==================== Endpoint structs ==================== */
struct usbd_endpoint spi_out_ep = {.ep_addr = EP_SPI_OUT, .ep_cb = usbd_winusb_spi_out};
struct usbd_endpoint spi_in_ep  = {.ep_addr = EP_SPI_IN,  .ep_cb = usbd_winusb_spi_in};
struct usbd_endpoint pwm_out_ep = {.ep_addr = EP_PWM_OUT, .ep_cb = usbd_winusb_pwm_out};
struct usbd_endpoint pwm_in_ep  = {.ep_addr = EP_PWM_IN,  .ep_cb = usbd_winusb_pwm_in};
struct usbd_endpoint can_out_ep = {.ep_addr = EP_CAN_OUT, .ep_cb = usbd_winusb_can_out};
struct usbd_endpoint can_in_ep  = {.ep_addr = EP_CAN_IN,  .ep_cb = usbd_winusb_can_in};
struct usbd_endpoint i2c_out_ep  = {.ep_addr = EP_I2C_OUT, .ep_cb = usbd_winusb_i2c_out};
struct usbd_endpoint i2c_in_ep   = {.ep_addr = EP_I2C_IN,  .ep_cb = usbd_winusb_i2c_in};
struct usbd_endpoint gpio_out_ep = {.ep_addr = EP_GPIO_OUT, .ep_cb = usbd_winusb_gpio_out};
struct usbd_endpoint gpio_in_ep  = {.ep_addr = EP_GPIO_IN,  .ep_cb = usbd_winusb_gpio_in};

struct usbd_interface spi_intf;
struct usbd_interface pwm_intf;
struct usbd_interface can_intf;
struct usbd_interface i2c_intf;
struct usbd_interface gpio_intf;

/* ==================== Unified event handler ==================== */
void usbd_event_handler(uint8_t busid, uint8_t event)
{
    switch (event) {
        case USBD_EVENT_CONFIGURED:
            /* CDC OUT uses its own 512B buffer; each WinUSB OUT uses 2048B */
            usbd_ep_start_read(busid, CDC_OUT_EP, usbd_get_read_buffer_ptr(), usbd_get_ep_mps(busid, CDC_OUT_EP));
            usbd_ep_start_read(busid, EP_SPI_OUT, spi_read_buf, TUN_RX_BUF_SIZE);
            usbd_ep_start_read(busid, EP_PWM_OUT, pwm_read_buf, TUN_RX_BUF_SIZE);
            usbd_ep_start_read(busid, EP_CAN_OUT, can_read_buf, TUN_RX_BUF_SIZE);
            usbd_ep_start_read(busid, EP_I2C_OUT, i2c_read_buf, TUN_RX_BUF_SIZE);
            usbd_ep_start_read(busid, EP_GPIO_OUT, gpio_read_buf, TUN_RX_BUF_SIZE);
            break;

        default:
            break;
    }
}
