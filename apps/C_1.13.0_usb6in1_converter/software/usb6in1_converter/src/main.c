/**
 * @file main.c
 * @brief USB composite device startup and FreeRTOS task orchestration.
 */

/*
 * usb6in1_converter USB 6-in-1 composite device
 *
 * USB: interface 0-1 CDC (UART tunnel), interfaces 2-6 WinUSB (SPI, PWM,
 * CAN, I2C, GPIO tunnels). Pin map: SPI2 on PB10-13 (PA26/PA27 stay on
 * PWM permanently, so SPI and PWM can run at the same time).
 *
 * Tasks: one per tunnel + usb_tx_task (CAN IN arbitration) + uart bridge +
 * LED heartbeat.
 */

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include <stdio.h>
#include "board.h"
#include "usb_config.h"
#include "usbd_core.h"
#include "usb_desc.h"
#include "cdc_acm.h"
#include "hpm_dma_mgr.h"
#include "uart_dma.h"
#include "tun_proto.h"

#define LED_FLASH_PERIOD_IN_MS 300
#define UART_TASK_PRIORITY (configMAX_PRIORITIES - 3U)
#define SPI_TASK_PRIORITY  (configMAX_PRIORITIES - 5U)
#define PWM_TASK_PRIORITY  (configMAX_PRIORITIES - 5U)
#define CAN_TASK_PRIORITY  (configMAX_PRIORITIES - 5U)
#define TX_TASK_PRIORITY   (configMAX_PRIORITIES - 4U) 
#define I2C_TASK_PRIORITY  (configMAX_PRIORITIES - 5U)
#define GPIO_TASK_PRIORITY (configMAX_PRIORITIES - 5U)
#define LED_TASK_PRIORITY  (configMAX_PRIORITIES - 6U)

/* ==================== Task functions (tunnel modules) ==================== */
void spi_task(void *pvParameters);
void pwm_task(void *pvParameters);
void can_task(void *pvParameters);
void usb_tx_task(void *pvParameters);
void i2c_task(void *pvParameters);
void gpio_task(void *pvParameters);
void spi_hw_init(void);
void pwm_hw_init(void);
void can_hw_init(void);
void i2c_hw_init(void);
void gpio_hw_init(void);

/* ==================== USB handoff (defined in usb_ep.c, created here) ==================== */
extern SemaphoreHandle_t spi_cmd_sem;
extern SemaphoreHandle_t spi_in_sem;
extern SemaphoreHandle_t pwm_cmd_sem;
extern SemaphoreHandle_t pwm_in_sem;
extern SemaphoreHandle_t can_cmd_sem;
extern SemaphoreHandle_t can_in_sem;
extern SemaphoreHandle_t i2c_cmd_sem;
extern SemaphoreHandle_t i2c_in_sem;
extern SemaphoreHandle_t gpio_cmd_sem;
extern SemaphoreHandle_t gpio_in_sem;
QueueHandle_t usb_tx_queue; /* CAN TX queue (consumed by tun_can.c, created here) */

/* ==================== Interface/endpoint (defined in usb_ep.c) ==================== */
extern struct usbd_interface spi_intf;
extern struct usbd_interface pwm_intf;
extern struct usbd_interface can_intf;
extern struct usbd_interface i2c_intf;
extern struct usbd_interface gpio_intf;
extern struct usbd_endpoint spi_out_ep;
extern struct usbd_endpoint spi_in_ep;
extern struct usbd_endpoint pwm_out_ep;
extern struct usbd_endpoint pwm_in_ep;
extern struct usbd_endpoint can_out_ep;
extern struct usbd_endpoint can_in_ep;
extern struct usbd_endpoint i2c_out_ep;
extern struct usbd_endpoint i2c_in_ep;
extern struct usbd_endpoint gpio_out_ep;
extern struct usbd_endpoint gpio_in_ep;
extern struct usbd_endpoint cdc_out_ep;
extern struct usbd_endpoint cdc_in_ep;

extern const struct usb_descriptor usb6in1_descriptor;
extern void usbd_event_handler(uint8_t busid, uint8_t event);

/* ==================== Register all interfaces/endpoints and start the
 *                        USB stack ==================== */
static void usb6in1_init(uint8_t busid, uint32_t reg_base)
{
    usbd_desc_register(busid, &usb6in1_descriptor); /* 1. Composite descriptor (incl. MS OS 2.0) */

    cdc_acm_add_intf(busid);                        /* 2. CDC intf 0-1 + endpoints */
    usbd_add_interface(busid, &spi_intf);           /* 3. SPI intf 2 */
    usbd_add_endpoint(busid, &spi_out_ep);
    usbd_add_endpoint(busid, &spi_in_ep);
    usbd_add_interface(busid, &pwm_intf);           /* 4. PWM intf 3 */
    usbd_add_endpoint(busid, &pwm_out_ep);
    usbd_add_endpoint(busid, &pwm_in_ep);
    usbd_add_interface(busid, &can_intf);           /* 5. CAN intf 4 */
    usbd_add_endpoint(busid, &can_out_ep);
    usbd_add_endpoint(busid, &can_in_ep);
    usbd_add_interface(busid, &i2c_intf);           /* 6. I2C intf 5 */
    usbd_add_endpoint(busid, &i2c_out_ep);
    usbd_add_endpoint(busid, &i2c_in_ep);
    usbd_add_interface(busid, &gpio_intf);          /* 7. GPIO intf 6 */
    usbd_add_endpoint(busid, &gpio_out_ep);
    usbd_add_endpoint(busid, &gpio_in_ep);

    usbd_initialize(busid, reg_base, usbd_event_handler); /* 8. Start */
}

/* ==================== UART <-> CDC bridge task ==================== */
static void uart_task(void *pvParameters)
{
    (void)pvParameters;

    while (1) {
        xSemaphoreTake(uart_rx_sem, pdMS_TO_TICKS(2));
        uart_handle_rx_data();
        uart_handle_tx_data();
    }
}

/* ==================== LED heartbeat ==================== */
static void led_task(void *pvParameters)
{
    (void)pvParameters;

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(LED_FLASH_PERIOD_IN_MS));
        board_led_toggle();
    }
}

int main(void)
{
    board_init();
    board_init_led_pins();
    board_init_usb((USB_Type *)CONFIG_HPM_USBD_BASE);

    /* 1. Peripheral init. SPI2 pinmux (PB10-13) runs after the UART
     *    pinmux so PB10 (UART2_DE, unused) is repurposed as SPI CS.
     *    dma_mgr is shared by UART (RX/TX) and SPI; init it once before
     *    any DMA resource is requested. */
    pwm_hw_init();
    can_hw_init();
    i2c_hw_init();
    gpio_hw_init();
    init_board_app_uart();
    dma_mgr_init();
    init_board_app_dma();
    spi_hw_init();

    /* 2. Semaphores / CAN TX queue */
    spi_cmd_sem = xSemaphoreCreateBinary();
    spi_in_sem  = xSemaphoreCreateBinary();
    pwm_cmd_sem = xSemaphoreCreateBinary();
    pwm_in_sem  = xSemaphoreCreateBinary();
    can_cmd_sem = xSemaphoreCreateBinary();
    can_in_sem  = xSemaphoreCreateBinary();
    i2c_cmd_sem = xSemaphoreCreateBinary();
    i2c_in_sem  = xSemaphoreCreateBinary();
    gpio_cmd_sem = xSemaphoreCreateBinary();
    gpio_in_sem  = xSemaphoreCreateBinary();
    uart_rx_sem = xSemaphoreCreateBinary();
    usb_tx_queue = xQueueCreate(CAN_TXQ_DEPTH, CAN_TXQ_ITEM_SIZE);
    if ((spi_cmd_sem == NULL) || (spi_in_sem == NULL) || (pwm_cmd_sem == NULL) ||
        (pwm_in_sem == NULL) || (can_cmd_sem == NULL) || (can_in_sem == NULL) ||
        (i2c_cmd_sem == NULL) || (i2c_in_sem == NULL) || (gpio_cmd_sem == NULL) ||
        (gpio_in_sem == NULL) || (uart_rx_sem == NULL) || (usb_tx_queue == NULL)) {
        printf("sem/queue create failed\n");
        for (;;) {
        }
    }

    /* 3. USB init (composite device) */
    intc_set_irq_priority(CONFIG_HPM_USBD_IRQn, 1);
    usb6in1_init(0, CONFIG_HPM_USBD_BASE);

    printf("usb6in1_converter composite: CDC+SPI+PWM+CAN+I2C+GPIO ready.\n");

    /* 4. Tasks (creation failure only warns; USB enumeration does not
     *    depend on the tasks) */
    if (xTaskCreate(uart_task, "uart_task", 1536U, NULL, UART_TASK_PRIORITY, NULL) != pdPASS) {
        printf("uart_task creation failed!\n");
    }
    if (xTaskCreate(spi_task, "spi_task", 1536U, NULL, SPI_TASK_PRIORITY, NULL) != pdPASS) {
        printf("spi_task creation failed!\n");
    }
    if (xTaskCreate(pwm_task, "pwm_task", 1536U, NULL, PWM_TASK_PRIORITY, NULL) != pdPASS) {
        printf("pwm_task creation failed!\n");
    }
    if (xTaskCreate(can_task, "can_task", 1536U, NULL, CAN_TASK_PRIORITY, NULL) != pdPASS) {
        printf("can_task creation failed!\n");
    }
    if (xTaskCreate(usb_tx_task, "usb_tx_task", 768U, NULL, TX_TASK_PRIORITY, NULL) != pdPASS) {
        printf("usb_tx_task creation failed!\n");
    }
    if (xTaskCreate(i2c_task, "i2c_task", 1536U, NULL, I2C_TASK_PRIORITY, NULL) != pdPASS) {
        printf("i2c_task creation failed!\n");
    }
    if (xTaskCreate(gpio_task, "gpio_task", 768U, NULL, GPIO_TASK_PRIORITY, NULL) != pdPASS) {
        printf("gpio_task creation failed!\n");
    }
    /* LED heartbeat (PA23 only heartbeats; no conflict with the GPIO
     * tunnel pins PA12/PA10/PA31) */
    if (xTaskCreate(led_task, "led_task", 512U, NULL, LED_TASK_PRIORITY, NULL) != pdPASS) {
        printf("led_task creation failed!\n");
    }

    vTaskStartScheduler();

    for (;;) {
    }
    return 0;
}
