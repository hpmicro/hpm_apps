/**
 * @file slave_cmd.c
 * @brief UART1 command parsing for host-controlled test configuration.
 */

/*
 * Slave-side configuration channel.
 *
 * The slave application communicates with the PC through the UART1 bridge
 * (6e00 UART1 -> 5300 UART2 -> USB CDC), which also carries application logs.
 * The usb6in1 host app writes one ASCII line there whenever the user applies a
 * CAN or SPI configuration, so both ends end up with the same parameters in a
 * single click.
 *
 * Supported lines (terminated by '\n' or '\r'):
 *   CFG CAN <baud> FD <data_baud>      CAN FD with a faster data phase
 *   CFG CAN <baud> CLASSIC             classic CAN
 *   CFG CAN <baud>                     classic CAN (short form)
 *   CFG SPI <cpol> <cpha>              SPI mode (0/1 each)
 *   CAN PAUSE / CAN RESUME             pause / resume CAN traffic
 *   PING                               liveness check
 *
 * Every command answers with a line starting with "[cfg]" so the host log shows
 * whether it took effect.
 */

#include "slave_cmd.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "board.h"
#include "hpm_uart_drv.h"
#include "can_slave.h"
#include "spi_slave.h"

/* main() routes application printf output to this UART as well. */
#define CMD_UART HPM_UART1

#define CMD_LINE_MAX 48U

static char s_line[CMD_LINE_MAX];
static uint32_t s_len;

static void cmd_handle_line(char *line)
{
    unsigned a = 0, b = 0;

    if (strcmp(line, "PING") == 0) {
        printf("[cfg] PONG\n");
        return;
    }

    if (strcmp(line, "CAN PAUSE") == 0) {
        can_slave_pause();
        printf("[cfg] CAN PAUSE -> ok\n");
        return;
    }
    if (strcmp(line, "CAN RESUME") == 0) {
        printf("[cfg] CAN RESUME -> %s\n", can_slave_resume() == 0 ? "ok" : "FAIL");
        return;
    }

    if (strncmp(line, "CFG CAN ", 8) == 0) {
        char format[16] = {0};
        char data_baud[16] = {0};
        char extra;
        int fields = sscanf(line, "CFG CAN %u %15s %15s %c", &a, format, data_baud, &extra);
        bool fd = fields == 3 && strcmp(format, "FD") == 0 &&
                  sscanf(data_baud, "%u%c", &b, &extra) == 1;
        bool classic = fields == 1 || (fields == 2 && strcmp(format, "CLASSIC") == 0);
        if (!fd && !classic) {
            printf("[cfg] ERR CAN syntax\n");
            return;
        }
        if ((a < 1000U) || (a > 1000000U)) {
            printf("[cfg] ERR CAN range\n");
            return;
        }
        if (fd) {
            if ((b < a) || (b > 8000000U)) {
                printf("[cfg] ERR CAN range\n");
                return;
            }
            int result = can_slave_set_config(a, true, b);
            printf("[cfg] CAN baud=%u FD data=%u -> %s\n", a, b, result == 0 ? "ok" : "FAIL");
        } else {
            int result = can_slave_set_config(a, false, a);
            printf("[cfg] CAN baud=%u classic -> %s\n", a, result == 0 ? "ok" : "FAIL");
        }
        return;
    }

    if (sscanf(line, "CFG SPI %u %u", &a, &b) == 2) {
        if ((a > 1U) || (b > 1U)) {
            printf("[cfg] ERR SPI range\n");
            return;
        }
        spi_slave_set_mode((uint8_t)a, (uint8_t)b);
        printf("[cfg] SPI cpol=%u cpha=%u -> ok\n", a, b);
        return;
    }

    if (strncmp(line, "CFG", 3) == 0) {
        printf("[cfg] ERR unknown: %s\n", line);
    }
}

void slave_cmd_poll(void)
{
    uint8_t c;

    while (uart_try_receive_byte(CMD_UART, &c) == status_success) {
        if ((c == '\n') || (c == '\r')) {
            if (s_len > 0U) {
                s_line[s_len] = '\0';
                cmd_handle_line(s_line);
                s_len = 0U;
            }
            continue;
        }
        if (s_len < (CMD_LINE_MAX - 1U)) {
            s_line[s_len++] = (char)c;
        } else {
            s_len = 0U; /* overlong line: drop it */
        }
    }
}
