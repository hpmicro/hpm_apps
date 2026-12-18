/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef __MONITOR_REPORT_H
#define __MONITOR_REPORT_H

#include "monitor_profile.h"

/*==============================================================================
 * V3 report data structures
 *============================================================================*/

typedef struct
{
    uint32_t timing_us;
    uint32_t last_sample_us;
    uint32_t last_report_us;
    uint32_t length;
    uint32_t pkt_count;
    uint32_t dat_count;
    uint32_t cur_count;
    uint8_t  buf_count;
    uint8_t  buf_index;
    uint32_t offset;
    uint32_t stepsize;
    uint8_t *buff;
    uint32_t buf_size;
} monitor_notify_t;

typedef struct
{
    uint8_t  type;
    uint8_t  mode;
    uint8_t  expr;
    uint8_t  rsvd;
    uint32_t addr_or_ch;
    uint8_t  data[8];
} __attribute__((packed)) data_trigger_rsv_t;

typedef struct
{
    uint16_t count;
    data_trigger_rsv_t data[MONITOR_TRIGGER_MAXCOUNT];
    uint8_t  trg_prev_vals[MONITOR_TRIGGER_MAXCOUNT][8];
    bool     trg_inited[MONITOR_TRIGGER_MAXCOUNT];
    bool     trg_result[MONITOR_TRIGGER_MAXCOUNT];
} monitor_trigger_t;

typedef struct
{
    uint16_t pkt_count;
    uint32_t data_count;
    uint32_t data_freq;
    uint8_t  mem_cur_index;
    uint8_t  mem_count;
    uint32_t mem_payload_offset[MONITOR_REPORT_MAXCOUNT];
    uint32_t mem_payload_len[MONITOR_REPORT_MAXCOUNT];
} sample_private_t;

typedef struct
{
    uint16_t pkt_count;
    uint8_t  mem_cur_index[MONITOR_REPORT_MAXCOUNT];
    uint8_t  is_double_mem[MONITOR_REPORT_MAXCOUNT];
    uint32_t data_freq[MONITOR_REPORT_MAXCOUNT];
    uint32_t data_count[MONITOR_REPORT_MAXCOUNT];
    uint32_t mem_single_len[MONITOR_REPORT_MAXCOUNT];
    uint32_t data_index[MONITOR_REPORT_MAXCOUNT];
} channel_private_t;

typedef struct
{
    uint32_t timing_us;
    uint32_t last_sample_us;
    uint32_t last_report_us;
    uint32_t length;
    uint32_t pkt_count;
    uint32_t freq;
    uint32_t dat_count;
    uint32_t cur_count;
    uint8_t  buf_count;
    uint8_t  buf_index;
    uint32_t offset;
    uint32_t stepsize;
    uint8_t *buff;
    uint32_t buf_size;
} notify_private_t;

/* V3: internal descriptor storage — mirrors data_desc_v3_t wire format */
typedef struct
{
    uint8_t  type;
    uint8_t  mode;         /* DESC_MODE_ADDR or DESC_MODE_CHANNEL */
    uint16_t data_len;
    uint32_t addr_or_ch;   /* memory address or channel ID */
} __attribute__((packed, aligned(1))) stored_data_desc_t;

typedef struct
{
    sample_private_t  sample;
    channel_private_t channel;
    notify_private_t  notify;
    uint32_t          mem_addr[MONITOR_REPORT_MAXCOUNT];
    uint32_t          mem_len[MONITOR_REPORT_MAXCOUNT];
    stored_data_desc_t data[MONITOR_REPORT_MAXCOUNT];
} montiro_report_data_t;

/*==============================================================================
 * API
 *============================================================================*/

void monitor_trigger_clear(void);
void monitor_report_clear(void);

int monitor_notify_set(uint8_t *input, uint32_t length);
int monitor_stream_set(uint8_t *input, uint32_t length);
int monitor_buffer_set(uint8_t *input, uint32_t length);

int monitor_notify_start(void);
int monitor_notify_stop(void);
int monitor_stream_start(void);
int monitor_stream_stop(void);
int monitor_buffer_start(void);
int monitor_buffer_stop(void);
int monitor_trigger_start(void);
int monitor_trigger_stop(void);

int  monitor_notify_handle(uint8_t **output);
int  monitor_notify_ch_handle(uint8_t **output);
int  monitor_stream_handle(uint8_t **output);
int  monitor_buffer_handle(uint8_t **output);

bool     monitor_buffer_send_pending(void);
uint32_t monitor_buffer_send_node_addr(void);
bool     monitor_stream_send_pending(void);
uint32_t monitor_stream_send_node_addr(void);

void monitor_report_send_reset(void);
void monitor_report_done(uint32_t free_addr);
int  monitor_trigger_handle(void);

int  monitor_channel_report_array(uint16_t ch, void *array, uint32_t count);
int  monitor_channel_add_data(uint16_t ch, void *data);

void *monitor_custom_mem_alloc(uint16_t ch, uint32_t size);
void  monitor_custom_mem_free(void *addr);

bool monitor_report_addr_is_released(uint32_t addr);
bool monitor_report_ch_is_released(uint16_t ch);

void monitor_report_init(void);

#endif /* __MONITOR_REPORT_H */
