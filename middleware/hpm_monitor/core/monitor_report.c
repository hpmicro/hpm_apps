/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include <string.h>
#include "monitor_log.h"
#include "monitor_mem.h"
#include "monitor_timer.h"
#include "monitor_ticktime.h"
#include "monitor_list.h"
#include "monitor_report.h"

/*==============================================================================
 * V3 Report Offsets
 *
 * V3 Report Frame Layout (built internally for NOTIFY/STREAM/BUFFER output):
 *   [V3 Header 22B] [Payload Hdr 10B] [DESC_0 8B] ... [DATA_AREA] [END 2B]
 *
 * CHANNEL_HEAD_OFFSET: where channel data area starts (past 1 desc)
 * PACKET_HEAD_OFFSET(N): where data area starts (past N descs)
 *============================================================================*/
#define MONITOR_REPORT_CHANNEL_HEAD_OFFSET \
    (MONITOR_V3_PAYLOAD_OFFSET + MONITOR_PAYLOAD_HDR_V3_SIZE + DATA_DESC_V3_SIZE)

#define MONITOR_REPORT_PACKET_HEAD_OFFSET(count) \
    (MONITOR_V3_PAYLOAD_OFFSET + MONITOR_PAYLOAD_HDR_V3_SIZE + (DATA_DESC_V3_SIZE * (count)))

#define MONITOR_NOTIFY_JITTER_PERIOD_MAX      (4)
#define MONTTOR_NOTIFY_REPORT_INTERVAL_MAX    (100000) /* 100ms */

enum
{
    TYPE_NOTIFY  = 1,
    TYPE_STREAM  = 2,
    TYPE_BUFFER  = 3,
    TYPE_TRIGGER = 4,
    TYPE_MAX,
};

/*==============================================================================
 * Internal data structures
 *============================================================================*/

typedef struct
{
    uint8_t  enable;
    uint8_t  first_tick;
    uint8_t  data_type;
    montiro_report_data_t packet;
    monitor_trigger_t trigger;
    StaticDataLinkedList data_list;
    uint16_t report_index;
} monitor_report_t;

static MONITOR_NOCACHE_RAM_SECTION MONITOR_ATTR_ALIGN(4) monitor_report_t MONITOR_PRIVATE_VAR_NAME(monitor_report);
static volatile uint8_t MONITOR_PRIVATE_VAR_NAME(report_init) = 0;

#define MONITOR_REPORT_CTX (&MONITOR_PRIVATE_VAR_NAME(monitor_report))

/*==============================================================================
 * DMA sample callback
 *============================================================================*/
static void monitor_sample_cb(int ret, uint8_t index)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    static int old_result = 0;

    if (ctx->enable == TYPE_STREAM || ctx->enable == TYPE_BUFFER)
    {
        uint32_t buf_idx = ctx->packet.channel.pkt_count + index;
        if (data_list_get_of_addr(&ctx->data_list, ctx->packet.mem_addr[buf_idx]) != NULL)
        {
            old_result = -1;
            return;
        }
        if (ret == 0 && old_result != 0)
            ret = old_result;
        if (data_list_add(&ctx->data_list, ctx->packet.mem_addr[buf_idx],
                          ctx->packet.mem_len[buf_idx], ret, -1, tick_time_us_read32()))
        {
            old_result = 0;
        }
        else
        {
            old_result = -1;
        }
    }
}

/*==============================================================================
 * Descriptor helpers — read a single value from memory or channel
 *============================================================================*/
static uint16_t monitor_report_read_value(stored_data_desc_t *desc, uint8_t *dest)
{
    if (desc->mode == DESC_MODE_ADDR)
    {
        return monitor_get_value(desc->type, desc->addr_or_ch, dest);
    }
    else if (desc->mode == DESC_MODE_CHANNEL)
    {
        /* Channel data is pushed by app via monitor_channel_add_data,
         * not read synchronously. Zero-fill for now. */
        memset(dest, 0, desc->data_len);
        return RESULT_SUCCESS;
    }
    return RESULT_PAYLOAD_ERR;
}

static bool monitor_report_desc_is_valid(stored_data_desc_t *data)
{
    data_desc_v3_t desc;

    if (data == NULL)
        return false;

    desc.type = data->type;
    desc.mode = data->mode;
    desc.data_len = data->data_len;
    desc.addr_or_ch = data->addr_or_ch;

    return monitor_desc_validate(&desc) == RESULT_SUCCESS;
}

/*==============================================================================
 * Channel / Notify / Sample add helpers
 *
 * monitor_channel_add: used during NOTIFY/STREAM/BUFFER setup to record a
 * channel-mode descriptor. If the channel is registered, we use its freq/count;
 * if not, we accept it anyway with defaults derived from the payload header.
 *
 * SET/GET operations bypass the registry completely — any 16-bit channel ID
 * is forwarded directly to the app's get/set callback.
 *============================================================================*/
static int monitor_channel_add(stored_data_desc_t *data, uint32_t payload_freq)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    const monitor_var_info_t *info;
    uint16_t ch;

    if (data == NULL || data->mode != DESC_MODE_CHANNEL || !monitor_report_desc_is_valid(data))
        return -1;

    if ((ctx->packet.channel.pkt_count + ctx->packet.notify.pkt_count +
         ctx->packet.sample.pkt_count) >= MONITOR_REPORT_MAXCOUNT)
    {
        MONITOR_LOG_ERR("BAD, channel maximum limit!\r\n");
        return -2;
    }

    ch = (uint16_t)data->addr_or_ch;
    info = monitor_ch_info_find_by_channel(ch);

    if (info != NULL)
    {
        /* Registered channel — use stored freq and count */
        ctx->packet.channel.data_freq[ctx->packet.channel.pkt_count] = info->freq_t;
    }
    else
    {
        /* Non-registered channel — use freq from payload header,
         * count=0 triggers auto-sizing in config phase */
        ctx->packet.channel.data_freq[ctx->packet.channel.pkt_count] = payload_freq;
        MONITOR_LOG_DBG("ch 0x%04x not in registry, using payload freq:%d Hz\r\n",
                        ch, payload_freq);
    }

    memcpy(&ctx->packet.data[ctx->packet.channel.pkt_count], data, sizeof(stored_data_desc_t));
    ctx->packet.channel.pkt_count++;
    return 0;
}

static int monitor_notify_add(stored_data_desc_t *data)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    if (data == NULL || !monitor_report_desc_is_valid(data)) return -1;
    if ((ctx->packet.channel.pkt_count + ctx->packet.notify.pkt_count) >= MONITOR_REPORT_MAXCOUNT)
    {
        MONITOR_LOG_ERR("BAD, notify maximum limit!\r\n");
        return -2;
    }
    memcpy(&ctx->packet.data[ctx->packet.channel.pkt_count + ctx->packet.notify.pkt_count],
           data, sizeof(stored_data_desc_t));
    ctx->packet.notify.pkt_count++;
    return 0;
}

static int monitor_sample_add(stored_data_desc_t *data)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    if (data == NULL || !monitor_report_desc_is_valid(data)) return -1;
    if ((ctx->packet.channel.pkt_count + ctx->packet.sample.pkt_count) >= MONITOR_REPORT_MAXCOUNT)
    {
        MONITOR_LOG_ERR("BAD, sample maximum limit!\r\n");
        return -2;
    }
    /* STREAM/BUFFER/TRIGGER variables are DMA sampled: each one needs a GPTMR
     * channel as sampling trigger plus a DMA channel, so the count is capped by
     * the platform (8 on HDMA0 parts such as HPM5100, 16 elsewhere). Reject it
     * here, during setup, so the host gets RESULT_CONFIG_ERR instead of a
     * channel that is configured with no trigger and never updates. */
    if (ctx->packet.sample.pkt_count >= MONITOR_STREAM_BUFFER_MAXCOUNT)
    {
        MONITOR_LOG_ERR("BAD, stream/buffer channel limit reached (%d)!\r\n",
                        MONITOR_STREAM_BUFFER_MAXCOUNT);
        return -3;   /* callers map -3 to RESULT_CONFIG_ERR */
    }
    memcpy(&ctx->packet.data[ctx->packet.channel.pkt_count + ctx->packet.sample.pkt_count],
           data, sizeof(stored_data_desc_t));
    ctx->packet.sample.pkt_count++;
    return 0;
}

/*==============================================================================
 * Lifecycle
 *============================================================================*/
void monitor_trigger_clear(void) { /* reserved */ }

void monitor_report_clear(void)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    monitor_mem_reset();
    init_static_data_list(&ctx->data_list);
    ctx->data_type = 0;
    ctx->enable = 0;
    ctx->first_tick = 0;
    memset(&ctx->packet, 0, sizeof(montiro_report_data_t));
    memset(&ctx->trigger, 0, sizeof(monitor_trigger_t));
}

/*==============================================================================
 * NOTIFY setup — parses V3 payload, separates channel vs address entries
 *============================================================================*/
int monitor_notify_set(uint8_t *input, uint32_t length)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    monitor_payload_v3_t *payload = monitor_profile_get_payload(input);
    uint8_t *cursor;
    uint8_t i;
    (void)length;

    if (payload->pkt_count == 0) return -1;

    cursor = (uint8_t *)(payload + 1);

    /* first pass: collect channel-mode entries */
    for (i = 0; i < payload->pkt_count; i++)
    {
        data_desc_v3_t *desc = (data_desc_v3_t *)cursor;
        if (desc->mode == DESC_MODE_CHANNEL)
        {
            stored_data_desc_t stored;
            stored.type      = desc->type;
            stored.mode      = desc->mode;
            stored.data_len  = desc->data_len;
            stored.addr_or_ch = desc->addr_or_ch;
            monitor_channel_add(&stored, payload->freq);
        }
        cursor += DATA_DESC_V3_SIZE;
    }

    /* second pass: collect address-mode entries (direct memory sampling) */
    cursor = (uint8_t *)(payload + 1);
    for (i = 0; i < payload->pkt_count; i++)
    {
        data_desc_v3_t *desc = (data_desc_v3_t *)cursor;
        if (desc->mode == DESC_MODE_ADDR)
        {
            stored_data_desc_t stored;
            stored.type      = desc->type;
            stored.mode      = desc->mode;
            stored.data_len  = desc->data_len;
            stored.addr_or_ch = desc->addr_or_ch;
            monitor_notify_add(&stored);
        }
        cursor += DATA_DESC_V3_SIZE;
    }

    if (ctx->packet.notify.pkt_count > 0)
        ctx->packet.notify.freq = payload->freq;

    ctx->data_type = TYPE_NOTIFY;
    return 0;
}

/*==============================================================================
 * STREAM setup
 *============================================================================*/
int monitor_stream_set(uint8_t *input, uint32_t length)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    monitor_payload_v3_t *payload = monitor_profile_get_payload(input);
    uint8_t *cursor;
    uint8_t i;
    (void)length;

    if (payload->pkt_count == 0) return -1;

    cursor = (uint8_t *)(payload + 1);

    for (i = 0; i < payload->pkt_count; i++)
    {
        data_desc_v3_t *desc = (data_desc_v3_t *)cursor;
        if (desc->mode == DESC_MODE_CHANNEL)
        {
            stored_data_desc_t stored;
            stored.type      = desc->type;
            stored.mode      = desc->mode;
            stored.data_len  = desc->data_len;
            stored.addr_or_ch = desc->addr_or_ch;
            monitor_channel_add(&stored, payload->freq);
        }
        cursor += DATA_DESC_V3_SIZE;
    }

    cursor = (uint8_t *)(payload + 1);
    for (i = 0; i < payload->pkt_count; i++)
    {
        data_desc_v3_t *desc = (data_desc_v3_t *)cursor;
        if (desc->mode == DESC_MODE_ADDR)
        {
            stored_data_desc_t stored;
            stored.type      = desc->type;
            stored.mode      = desc->mode;
            stored.data_len  = desc->data_len;
            stored.addr_or_ch = desc->addr_or_ch;
            if (monitor_sample_add(&stored) != 0)
            {
                /* e.g. more STREAM/BUFFER variables than the platform can DMA
                 * sample: drop the partial setup and let the host see the error
                 * (-3 -> RESULT_CONFIG_ERR) instead of silently losing a channel. */
                monitor_report_clear();
                return -3;
            }
        }
        cursor += DATA_DESC_V3_SIZE;
    }

    if (ctx->packet.sample.pkt_count > 0)
    {
        ctx->packet.sample.data_freq  = payload->freq;
        ctx->packet.sample.data_count = payload->dat_count;
    }
    ctx->data_type = TYPE_STREAM;
    return 0;
}

/*==============================================================================
 * BUFFER setup
 *============================================================================*/
int monitor_buffer_set(uint8_t *input, uint32_t length)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    monitor_payload_v3_t *payload = monitor_profile_get_payload(input);
    uint8_t *cursor;
    uint8_t i;
    (void)length;

    if (payload->pkt_count == 0) return -1;

    cursor = (uint8_t *)(payload + 1);

    for (i = 0; i < payload->pkt_count; i++)
    {
        data_desc_v3_t *desc = (data_desc_v3_t *)cursor;
        if (desc->mode == DESC_MODE_CHANNEL)
        {
            stored_data_desc_t stored;
            stored.type      = desc->type;
            stored.mode      = desc->mode;
            stored.data_len  = desc->data_len;
            stored.addr_or_ch = desc->addr_or_ch;
            monitor_channel_add(&stored, payload->freq);
        }
        cursor += DATA_DESC_V3_SIZE;
    }

    cursor = (uint8_t *)(payload + 1);
    for (i = 0; i < payload->pkt_count; i++)
    {
        data_desc_v3_t *desc = (data_desc_v3_t *)cursor;
        if (desc->mode == DESC_MODE_ADDR)
        {
            stored_data_desc_t stored;
            stored.type      = desc->type;
            stored.mode      = desc->mode;
            stored.data_len  = desc->data_len;
            stored.addr_or_ch = desc->addr_or_ch;
            if (monitor_sample_add(&stored) != 0)
            {
                /* e.g. more STREAM/BUFFER variables than the platform can DMA
                 * sample: drop the partial setup and let the host see the error
                 * (-3 -> RESULT_CONFIG_ERR) instead of silently losing a channel. */
                monitor_report_clear();
                return -3;
            }
        }
        cursor += DATA_DESC_V3_SIZE;
    }

    if (ctx->packet.sample.pkt_count > 0)
    {
        ctx->packet.sample.data_freq  = payload->freq;
        ctx->packet.sample.data_count = payload->dat_count;
    }
    ctx->data_type = TYPE_BUFFER;
    return 0;
}

/*==============================================================================
 * Report channel config — build V3 frames in allocated buffers
 *
 * For registered channels, freq and count come from the registry.
 * For non-registered channels, freq comes from the payload header (already
 * stored in data_freq[]), and count defaults to auto-sizing (~100ms worth).
 *============================================================================*/
static int monitor_report_channel_config(void)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    const monitor_var_info_t *info;
    float report_ms = 0;
    uint8_t *start_point;
    uint16_t i;

    if (ctx->packet.channel.pkt_count <= 0) return 0;

    for (i = 0; i < ctx->packet.channel.pkt_count; i++)
    {
        uint16_t ch = (uint16_t)ctx->packet.data[i].addr_or_ch;
        info = monitor_ch_info_find_by_channel(ch);

        if (info != NULL && info->count_t > 0)
        {
            /* Registered with explicit count */
            ctx->packet.channel.data_count[i] = info->count_t;
            ctx->packet.channel.is_double_mem[i] = 0;
        }
        else
        {
            /* Auto-size: compute data_count from freq to target ~100ms per report */
            uint32_t freq = ctx->packet.channel.data_freq[i];
            if (freq == 0) freq = 1000; /* default 1kHz if unspecified */
#define CHANNEL_REPORT_STEP               (0.1)
#define CHANNLE_REPORT_MAX                (0.5)
#define CHANNEL_REPORT_DATACOUNT_MIN_LIMIT (1000)
            report_ms = 0;
            do {
                if (report_ms >= CHANNLE_REPORT_MAX) break;
                report_ms += CHANNEL_REPORT_STEP;
                ctx->packet.channel.data_count[i] = (uint32_t)(freq * report_ms);
            } while (report_ms < CHANNLE_REPORT_MAX &&
                     ctx->packet.channel.data_count[i] < CHANNEL_REPORT_DATACOUNT_MIN_LIMIT);
            ctx->packet.channel.is_double_mem[i] = 1;
            MONITOR_LOG_DBG("ch 0x%04x auto-size: freq=%d Hz, report_ms=%d ms, datacount=%d\r\n",
                            ch, freq, (int)(report_ms * 1000),
                            ctx->packet.channel.data_count[i]);
        }
    }

    for (i = 0; i < ctx->packet.channel.pkt_count; i++)
    {
        int type_sz = monitor_type_convert_byte((DATA_TYPE)ctx->packet.data[i].type);
        if (type_sz <= 0)
            return -5;
        ctx->packet.channel.mem_single_len[i] =
            MONITOR_REPORT_CHANNEL_HEAD_OFFSET +
            (ctx->packet.channel.data_count[i] * (uint32_t)type_sz) + 2;

        if (ctx->packet.channel.is_double_mem[i])
        {
            ctx->packet.mem_len[i] = ALIGN_4(ctx->packet.channel.mem_single_len[i]) * 2;
            ctx->packet.channel.mem_cur_index[i] = 0;
            ctx->packet.channel.data_index[i] = 0;
        }
        else
        {
            ctx->packet.mem_len[i] = ctx->packet.channel.mem_single_len[i];
        }

        ctx->packet.mem_addr[i] = (uint32_t)monitor_mem_alloc(ctx->packet.mem_len[i]);
        if (ctx->packet.mem_addr[i] == 0)
        {
            MONITOR_LOG_ERR("BAD, channel mem alloc fail!\r\n");
            return -4;
        }

        start_point = (uint8_t *)(ctx->packet.mem_addr[i]);
        monitor_profile_set_header(start_point);
        monitor_profile_set_frm_len(start_point, (uint16_t)ctx->packet.channel.mem_single_len[i]);

        {
            monitor_payload_v3_t *p = monitor_profile_get_payload(start_point);
            p->pkt_count = 1;
            p->flag      = PAYLOAD_FLAG_BLOCK;
            p->dat_count = (uint16_t)ctx->packet.channel.data_count[i];
            p->freq      = ctx->packet.channel.data_freq[i];
            p->rsvd      = 0;
        }

        /* Write data_desc_v3_t */
        {
            data_desc_v3_t *desc = (data_desc_v3_t *)(start_point + MONITOR_V3_PAYLOAD_OFFSET
                                                       + MONITOR_PAYLOAD_HDR_V3_SIZE);
            memcpy(desc, &ctx->packet.data[i], DATA_DESC_V3_SIZE);
        }

        if (ctx->packet.channel.is_double_mem[i])
        {
            memcpy((uint8_t *)(ctx->packet.mem_addr[i] +
                   ALIGN_4(ctx->packet.channel.mem_single_len[i])),
                   start_point, ctx->packet.channel.mem_single_len[i]);
        }
    }

    MONITOR_LOG_INFO("channel config, ch_count:%d\r\n", ctx->packet.channel.pkt_count);
    return 0;
}

/*==============================================================================
 * Report notify config — double-buffer for CPU-based NOTIFY sampling
 *============================================================================*/
static int monitor_report_notify_config(void)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    uint8_t *start_point;

    ctx->packet.notify.buff = (uint8_t *)monitor_mem_alloc(MONITOR_PROFILE_MAXSIZE);
    if (ctx->packet.notify.buff == 0)
    {
        MONITOR_LOG_ERR("BAD, notify buff mem alloc fail!\r\n");
        return -1;
    }

    ctx->packet.notify.timing_us = (ctx->packet.notify.freq > 0)
        ? (uint32_t)(1000000 / ctx->packet.notify.freq) : 0;
    ctx->packet.notify.offset = MONITOR_REPORT_PACKET_HEAD_OFFSET(ctx->packet.notify.pkt_count);
    ctx->packet.notify.length = 0;
    ctx->packet.notify.stepsize = 0;

    start_point = ctx->packet.notify.buff;
    {
        monitor_payload_v3_t *p = (monitor_payload_v3_t *)(start_point + MONITOR_V3_PAYLOAD_OFFSET);
        p->pkt_count = (uint8_t)ctx->packet.notify.pkt_count;
        p->flag      = PAYLOAD_FLAG_BLOCK;
        p->dat_count = 0;
        p->freq      = ctx->packet.notify.freq;
        p->rsvd      = 0;
    }

    /* Write data_desc_v3_t descriptors */
    {
        uint8_t *cursor = start_point + MONITOR_V3_PAYLOAD_OFFSET + MONITOR_PAYLOAD_HDR_V3_SIZE;
        for (uint16_t i = 0; i < ctx->packet.notify.pkt_count; i++)
        {
            stored_data_desc_t *sd = &ctx->packet.data[ctx->packet.channel.pkt_count + i];
            data_desc_v3_t *desc = (data_desc_v3_t *)cursor;
            desc->type      = sd->type;
            desc->mode      = sd->mode;
            desc->data_len  = sd->data_len;
            desc->addr_or_ch = sd->addr_or_ch;
            ctx->packet.notify.stepsize += sd->data_len;
            cursor += DATA_DESC_V3_SIZE;
        }
    }

    if (ctx->packet.notify.stepsize == 0)
    {
        MONITOR_LOG_ERR("BAD, notify stepsize is zero!\r\n");
        return -2;
    }

    if ((ctx->packet.notify.offset + ctx->packet.notify.stepsize + 2) > (MONITOR_PROFILE_MAXSIZE / 2))
    {
        ctx->packet.notify.buf_count = 1;
        ctx->packet.notify.buf_index = 0;
        ctx->packet.notify.dat_count =
            (MONITOR_PROFILE_MAXSIZE - ctx->packet.notify.offset - 2) / ctx->packet.notify.stepsize;
        if (ctx->packet.notify.dat_count == 0)
            return -3;
        ((monitor_payload_v3_t *)(start_point + MONITOR_V3_PAYLOAD_OFFSET))->dat_count =
            (uint16_t)ctx->packet.notify.dat_count;
    }
    else
    {
        ctx->packet.notify.buf_count = 2;
        ctx->packet.notify.cur_count = 0;
        ctx->packet.notify.buf_index = 0;
        ctx->packet.notify.dat_count =
            ((MONITOR_PROFILE_MAXSIZE / ctx->packet.notify.buf_count) - ctx->packet.notify.offset - 2)
            / ctx->packet.notify.stepsize;
        if (ctx->packet.notify.dat_count == 0)
            return -3;
        ((monitor_payload_v3_t *)(start_point + MONITOR_V3_PAYLOAD_OFFSET))->dat_count =
            (uint16_t)ctx->packet.notify.dat_count;
        memcpy(ctx->packet.notify.buff + (MONITOR_PROFILE_MAXSIZE / ctx->packet.notify.buf_count),
               ctx->packet.notify.buff, ctx->packet.notify.offset);
    }

    ctx->packet.notify.last_sample_us = ctx->packet.notify.last_report_us = 0;
    MONITOR_LOG_INFO("notify config, sample count:%d, ch_count:%d, sample_bufcount:%d\r\n",
                     ctx->packet.notify.pkt_count, ctx->packet.channel.pkt_count,
                     ctx->packet.notify.buf_count);
    return 0;
}

/*==============================================================================
 * Report sample config (STREAM / BUFFER)
 *============================================================================*/
static int monitor_report_sample_config(uint32_t data_count, uint8_t mem_count, uint8_t is_loop)
{
    uint32_t memsize;
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    uint32_t i, j;
    uint8_t *start_point;

    if (ctx->packet.sample.pkt_count <= 0)
    {
        MONITOR_LOG_ERR("BAD, sample count is 0!\r\n");
        return -1;
    }

    /* Defence in depth: never hand more than the platform limit to the timer/DMA
     * layer, otherwise monitor_get_dmamux_trgm_src() returns 0 and the extra
     * channels silently sample nothing. */
    if (ctx->packet.sample.pkt_count > MONITOR_STREAM_BUFFER_MAXCOUNT)
    {
        MONITOR_LOG_ERR("BAD, too many STREAM/BUFFER channels: %d > %d\r\n",
                        ctx->packet.sample.pkt_count, MONITOR_STREAM_BUFFER_MAXCOUNT);
        return -6;
    }

    ctx->packet.sample.data_count = data_count;
    ctx->packet.sample.mem_cur_index = 0;
    ctx->packet.sample.mem_count = mem_count;
    memsize = 0;

    for (i = 0; i < ctx->packet.sample.pkt_count; i++)
    {
        stored_data_desc_t *sd = &ctx->packet.data[ctx->packet.channel.pkt_count + i];
        int type_sz = monitor_type_convert_byte((DATA_TYPE)sd->type);
        if (type_sz <= 0)
            return -4;
        /* 协议 V3 FRM_LEN 为 16bit，整帧长度不得超过 65535，否则长度字段溢出导致解析失败 */
        if ((uint32_t)data_count * (uint32_t)type_sz + MONITOR_REPORT_CHANNEL_HEAD_OFFSET + 2 > 65535)
        {
            MONITOR_LOG_ERR("sample frame too large: data_count=%u type_sz=%d (frame > 65535), reduce sample points\r\n",
                            (unsigned)data_count, type_sz);
            return -5;
        }
        ctx->packet.sample.mem_payload_offset[i] = memsize;
        ctx->packet.sample.mem_payload_len[i] =
            MONITOR_REPORT_CHANNEL_HEAD_OFFSET +
            (ctx->packet.sample.data_count * (uint32_t)type_sz) + 2;
        memsize += ctx->packet.sample.mem_payload_len[i];
        memsize = ALIGN_4(memsize);
    }

    MONITOR_LOG_INFO("data_count:%d, sample_count:%d, memcount:%d, memsize:%d\r\n",
                     data_count, ctx->packet.sample.pkt_count, mem_count, memsize);

    for (i = 0; i < ctx->packet.sample.mem_count; i++)
    {
        uint32_t buf_idx = ctx->packet.channel.pkt_count + i;
        ctx->packet.mem_addr[buf_idx] = (uint32_t)monitor_mem_alloc(memsize);
        if (ctx->packet.mem_addr[buf_idx] == 0)
        {
            MONITOR_LOG_ERR("BAD, mem alloc fail!\r\n");
            return -2;
        }
        ctx->packet.mem_len[buf_idx] = memsize;
        memset((void *)ctx->packet.mem_addr[buf_idx], 0, ctx->packet.mem_len[buf_idx]);

        MONITOR_LOG_INFO("sample config, addr:0x%08x, size:%d\r\n",
                         ctx->packet.mem_addr[buf_idx], ctx->packet.mem_len[buf_idx]);

        for (j = 0; j < ctx->packet.sample.pkt_count; j++)
        {
            stored_data_desc_t *sd = &ctx->packet.data[ctx->packet.channel.pkt_count + j];
            start_point = (uint8_t *)(ctx->packet.mem_addr[buf_idx] + ctx->packet.sample.mem_payload_offset[j]);

            monitor_profile_set_header(start_point);
            monitor_profile_set_frm_len(start_point, (uint16_t)ctx->packet.sample.mem_payload_len[j]);

            {
                monitor_payload_v3_t *p = monitor_profile_get_payload(start_point);
                p->pkt_count = 1;
                p->flag      = PAYLOAD_FLAG_BLOCK;
                p->dat_count = (uint16_t)ctx->packet.sample.data_count;
                p->freq      = ctx->packet.sample.data_freq;
                p->rsvd      = 0;
            }

            {
                data_desc_v3_t *desc = (data_desc_v3_t *)(start_point + MONITOR_V3_PAYLOAD_OFFSET
                                                           + MONITOR_PAYLOAD_HDR_V3_SIZE);
                desc->type      = sd->type;
                desc->mode      = sd->mode;
                desc->data_len  = sd->data_len;
                desc->addr_or_ch = sd->addr_or_ch;
            }
        }
    }

    return monitor_timer_sample_data_config(&ctx->packet, monitor_sample_cb, is_loop, true);
}

/*==============================================================================
 * Report config dispatcher
 *============================================================================*/
/* 离开采样型模式（STREAM/BUFFER/TRIGGER）时必须同时停掉采样 DMA/GPTMR。
 * 只清 monitor_report 状态的话，仍在运行的采样 DMA 会继续写入随后被下一个
 * 模式（例如切回 NOTIFY 时的通道缓冲）重新分配的内存池，新模式的帧被破坏，
 * 上位机校验帧长/CRC 失败后表现为"没有波形"且没有任何报错。 */
static void monitor_report_stop_sampler(void)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    if (ctx->enable == TYPE_STREAM || ctx->enable == TYPE_BUFFER || ctx->enable == TYPE_TRIGGER)
    {
        monitor_timer_sample_destroy();
    }
}

static int monitor_report_config(uint8_t type)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    int ret;

    /* 运行中重配置（如主机采集期间增删变量）：先完整清掉旧采集，
     * 释放内存池与数据链，否则旧通道缓冲不释放会导致 mem_alloc 耗尽 */
    if (ctx->enable != 0) {
        monitor_report_stop_sampler();
        monitor_report_clear();
    }

    init_static_data_list(&ctx->data_list);
    monitor_report_send_reset();

    if (ctx->data_type != type)
    {
        MONITOR_LOG_ERR("BAD, report type mismatch, current:%d, config:%d\r\n", ctx->data_type, type);
        return -3;
    }

    if (ctx->packet.channel.pkt_count > 0)
    {
        ret = monitor_report_channel_config();
        if (ret != 0) { MONITOR_LOG_ERR("BAD! channel config fail:%d!\r\n", ret); return -2; }
    }

    if (type == TYPE_NOTIFY)
    {
        MONITOR_LOG_DBG("notify report config\r\n");
        if (ctx->packet.notify.pkt_count <= 0) return 0;
        ret = monitor_report_notify_config();
        if (ret != 0) { MONITOR_LOG_ERR("BAD! notify config fail:%d!\r\n", ret); return -1; }
    }
    else if (type == TYPE_STREAM)
    {
        MONITOR_LOG_DBG("stream report config\r\n");
        if (ctx->packet.sample.pkt_count <= 0) return 0;
        ret = monitor_report_sample_config(ctx->packet.sample.data_count, 2, 1);
        if (ret != 0) { MONITOR_LOG_ERR("BAD! sample config fail:%d!\r\n", ret); return -1; }
    }
    else if (type == TYPE_BUFFER)
    {
        MONITOR_LOG_DBG("buffer report config\r\n");
        if (ctx->packet.sample.pkt_count <= 0) return 0;
        ret = monitor_report_sample_config(ctx->packet.sample.data_count, 1, 0);
        if (ret != 0) { MONITOR_LOG_ERR("BAD! sample config fail:%d!\r\n", ret); return -1; }
    }
    else if (type == TYPE_TRIGGER)
    {
        MONITOR_LOG_DBG("trigger report config\r\n");
        ret = monitor_report_sample_config(ctx->packet.sample.data_count / 4, 4, 1);
        if (ret != 0) { MONITOR_LOG_ERR("BAD! sample config fail:%d!\r\n", ret); return -1; }
    }
    else
    {
        MONITOR_LOG_ERR("BAD, report type no support:%d!\r\n", type);
        return -4;
    }
    return 0;
}

/*==============================================================================
 * Start / Stop
 *============================================================================*/
int monitor_notify_start(void) {
    int ret; monitor_report_t *ctx = MONITOR_REPORT_CTX;
    ret = monitor_report_config(TYPE_NOTIFY);
    if (ret == 0) { ctx->enable = TYPE_NOTIFY; ctx->first_tick = 1; }
    return ret;
}
int monitor_notify_stop(void) {
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    /* 从 STREAM/BUFFER/TRIGGER 切回 NOTIFY 时，主机通常只发 NOTIFY 的 disable；
     * 这里必须把采样 DMA/GPTMR 一并停掉，否则它会继续写坏之后分配的通道缓冲 */
    monitor_report_stop_sampler();
    monitor_report_clear(); ctx->enable = 0; return 0;
}
int monitor_stream_start(void) {
    int ret; monitor_report_t *ctx = MONITOR_REPORT_CTX;
    /* DMA 启动前清零时间基准：第一帧从 t=0 开始采样，sample_cb 上报的
     * timing=帧时长（正小值），上位机按"帧末"推算起点=0，帧与帧无缝衔接。
     * 若等到第一个采样回调才清，第一帧 timing=0 会被上位机 clamp 到 0，
     * 与第二帧（起点=delta）在 x 轴上重叠，导致开始瞬间波形畸变。 */
    tick_time_clear();
    ctx->first_tick = 0;   /* stream/buffer 由 start 统一清 tick，禁用 first_tick 通路，避免通道上报再清一次 */
    ret = monitor_report_config(TYPE_STREAM);
    if (ret == 0) { ctx->enable = TYPE_STREAM; }
    return ret;
}
int monitor_stream_stop(void) {
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    monitor_timer_sample_destroy();
    monitor_report_clear(); ctx->enable = 0; return 0;
}
int monitor_buffer_start(void) {
    int ret; monitor_report_t *ctx = MONITOR_REPORT_CTX;
    tick_time_clear();
    ctx->first_tick = 0;
    ret = monitor_report_config(TYPE_BUFFER);
    if (ret == 0) { ctx->enable = TYPE_BUFFER; }
    return ret;
}
int monitor_buffer_stop(void) {
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    monitor_timer_sample_destroy();
    monitor_report_clear(); ctx->enable = 0; return 0;
}
int monitor_trigger_start(void) {
    int ret; monitor_report_t *ctx = MONITOR_REPORT_CTX;
    ret = monitor_report_config(TYPE_TRIGGER);
    if (ret == 0) ctx->enable = TYPE_TRIGGER;
    return ret;
}
int monitor_trigger_stop(void) {
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    monitor_timer_sample_destroy();
    monitor_report_clear(); ctx->enable = 0; return 0;
}

/*==============================================================================
 * Report packet process — build V3 frames for output
 *============================================================================*/
static int monitor_report_packet_process(uint16_t cmd, ListDataNode *Node, uint8_t **output)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    montiro_report_data_t *data = &ctx->packet;
    uint16_t i;
    int ch_index = -1;
    uint8_t *buffer = (uint8_t *)Node->addr;

    if (Node == NULL) return -1;

    if (Node->ch_or_sample < 0) /* sample (DMA) */
    {
        if (data->sample.pkt_count <= 0)
        {
            data_list_remove_node(&ctx->data_list, Node);
            return 0;
        }

        for (i = 0; i < data->sample.pkt_count; i++)
        {
            uint8_t *frame = buffer + data->sample.mem_payload_offset[i];
            monitor_profile_set_header(frame);
            monitor_profile_set_cmd(frame, cmd);
            monitor_profile_set_frm_len(frame, (uint16_t)data->sample.mem_payload_len[i]);

            if (Node->result == 0)
                monitor_profile_set_result(frame, RESULT_SUCCESS);
            else if (Node->result == -1)
                monitor_profile_set_result(frame, RESULT_LOSS);
            else
                monitor_profile_set_result(frame, RESULT_RUNNING_ERR);

            monitor_profile_set_index(frame, ctx->report_index++);
            monitor_profile_set_timing(frame, Node->tick_us);
            monitor_profile_set_end(frame);
            monitor_profile_set_crc32(frame, monitor_profile_crc32(frame));
        }
        *output = buffer;
        return (int)Node->len;
    }
    else /* channel */
    {
        for (i = 0; i < data->channel.pkt_count; i++)
        {
            if ((uint16_t)data->data[i].addr_or_ch == (uint16_t)MONITOR_PAYLOAD_CH_DATA(Node->ch_or_sample))
            {
                ch_index = (int)i;
                break;
            }
        }
        if (ch_index < 0)
        {
            data_list_remove_node(&ctx->data_list, Node);
            return 0;
        }

        {
            uint8_t *frame = buffer;
            monitor_profile_set_header(frame);
            monitor_profile_set_cmd(frame, cmd);
            monitor_profile_set_frm_len(frame, (uint16_t)Node->len);

            if (Node->result == 0)
                monitor_profile_set_result(frame, RESULT_SUCCESS);
            else if (Node->result == -1)
                monitor_profile_set_result(frame, RESULT_LOSS);
            else
                monitor_profile_set_result(frame, RESULT_RUNNING_ERR);

            monitor_profile_set_index(frame, ctx->report_index++);
            monitor_profile_set_timing(frame, Node->tick_us);
            monitor_profile_set_end(frame);
            monitor_profile_set_crc32(frame, monitor_profile_crc32(frame));
        }
        *output = buffer;
        return (int)Node->len;
    }
}

/*==============================================================================
 * NOTIFY data reporting (V3 frames)
 *============================================================================*/
static int monitor_nofity_report(uint32_t start_addr, uint32_t tick, uint8_t **output)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    uint8_t *frame = (uint8_t *)start_addr;

    ctx->report_index++;
    monitor_profile_set_header(frame);
    monitor_profile_set_result(frame, RESULT_SUCCESS);
    monitor_profile_set_cmd(frame, CMD_NOTIFY);
    monitor_profile_set_index(frame, ctx->report_index);
    monitor_profile_set_timing(frame, tick);

    {
        uint32_t payload_len = ctx->packet.notify.offset - MONITOR_V3_PAYLOAD_OFFSET;
        monitor_profile_set_frm_len(frame, MONITOR_V3_FRAME_LEN(payload_len));
    }

    monitor_profile_set_end(frame);
    monitor_profile_set_crc32(frame, monitor_profile_crc32(frame));
    *output = frame;

    ctx->packet.notify.cur_count = 0;
    ctx->packet.notify.offset = MONITOR_REPORT_PACKET_HEAD_OFFSET(ctx->packet.notify.pkt_count);

    if (ctx->packet.notify.buf_index >= ctx->packet.notify.buf_count - 1)
        ctx->packet.notify.buf_index = 0;
    else
        ctx->packet.notify.buf_index++;

    return (int)monitor_profile_get_frm_len(frame);
}

int monitor_notify_ch_handle(uint8_t **output)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    int ret = 0;
    if (ctx->enable == TYPE_NOTIFY)
    {
        ListDataNode *Node = data_list_get_valid(&ctx->data_list);
        if (Node != NULL)
        {
            if (Node->ch_or_sample >= 0)
                ret = monitor_report_packet_process(CMD_NOTIFY, Node, output);
            else
                data_list_remove_node(&ctx->data_list, Node);
        }
    }
    return ret;
}

int monitor_notify_handle(uint8_t **output)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    uint32_t start_addr;
    int ret = 0;
    uint32_t current_time = tick_time_us_read32();

    if (ctx->enable != TYPE_NOTIFY) return 0;

    if (ctx->first_tick)
    {
        ctx->first_tick = 0;
        tick_time_clear();
        current_time = 0;
        ctx->packet.notify.last_sample_us = current_time;
        ctx->packet.notify.last_report_us = current_time;
    }

    uint32_t time_since_last_report = current_time - ctx->packet.notify.last_report_us;
    uint32_t time_since_last_sample = current_time - ctx->packet.notify.last_sample_us;

    start_addr = (uint32_t)(ctx->packet.notify.buff +
                 ((MONITOR_PROFILE_MAXSIZE / ctx->packet.notify.buf_count) * ctx->packet.notify.buf_index));

    /* Check if we should force-report (jitter or timeout) */
    if ((ctx->packet.notify.offset > MONITOR_REPORT_PACKET_HEAD_OFFSET(ctx->packet.notify.pkt_count)) &&
        (((ctx->packet.notify.timing_us > 0) &&
          (time_since_last_sample >= (ctx->packet.notify.timing_us * MONITOR_NOTIFY_JITTER_PERIOD_MAX))) ||
         (time_since_last_report >= MONTTOR_NOTIFY_REPORT_INTERVAL_MAX)))
    {
        monitor_payload_v3_t *p = monitor_profile_get_payload((uint8_t *)start_addr);
        p->dat_count = (uint16_t)ctx->packet.notify.cur_count;
        ret = monitor_nofity_report(start_addr, ctx->packet.notify.last_report_us, output);
        ctx->packet.notify.last_report_us = current_time;
    }
    /* Check if it's time to sample */
    else if (ctx->packet.notify.timing_us > 0 &&
             time_since_last_sample >= ctx->packet.notify.timing_us)
    {
        ctx->packet.notify.last_sample_us = current_time;

        /* Read values from each descriptor (memory or channel) */
        monitor_payload_v3_t *p = monitor_profile_get_payload((uint8_t *)start_addr);
        uint8_t *data_area = (uint8_t *)start_addr + ctx->packet.notify.offset;
        uint32_t sample_offset = 0;

        for (uint16_t i = 0; i < (uint16_t)p->pkt_count; i++)
        {
            stored_data_desc_t *sd = &ctx->packet.data[ctx->packet.channel.pkt_count + i];
            monitor_report_read_value(sd, data_area + sample_offset);
            sample_offset += sd->data_len;
        }
        ctx->packet.notify.offset += sample_offset;
        ctx->packet.notify.cur_count++;

        /* Check if buffer is full */
        if (ctx->packet.notify.cur_count >= ctx->packet.notify.dat_count)
        {
            p->dat_count = (uint16_t)ctx->packet.notify.cur_count;
            ret = monitor_nofity_report(start_addr, ctx->packet.notify.last_report_us, output);
            ctx->packet.notify.last_report_us = current_time;
        }
    }

    return ret;
}

/*==============================================================================
 * STREAM / BUFFER send tracking
 *============================================================================*/
typedef struct {
    ListDataNode *node;
    uint16_t next_index;
    uint8_t  finalized;
} monitor_sample_send_ctx_t;

static monitor_sample_send_ctx_t s_buffer_send = {0};
static monitor_sample_send_ctx_t s_stream_send = {0};

void monitor_report_send_reset(void)
{
    s_buffer_send.node = NULL; s_buffer_send.next_index = 0; s_buffer_send.finalized = 0;
    s_stream_send.node = NULL; s_stream_send.next_index = 0; s_stream_send.finalized = 0;
}

static bool monitor_sample_send_pending(monitor_sample_send_ctx_t *sc)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    if (sc->node == NULL) return false;
    if (sc->node->ch_or_sample < 0)
        return sc->next_index < ctx->packet.sample.pkt_count;
    return false;
}

static uint32_t monitor_sample_send_node_addr(monitor_sample_send_ctx_t *sc)
{
    return (sc->node != NULL) ? sc->node->addr : 0;
}

bool monitor_buffer_send_pending(void) { return monitor_sample_send_pending(&s_buffer_send); }
uint32_t monitor_buffer_send_node_addr(void) { return monitor_sample_send_node_addr(&s_buffer_send); }
bool monitor_stream_send_pending(void) { return monitor_sample_send_pending(&s_stream_send); }
uint32_t monitor_stream_send_node_addr(void) { return monitor_sample_send_node_addr(&s_stream_send); }

static int monitor_sample_output_step(uint16_t cmd, monitor_sample_send_ctx_t *sc, uint8_t **output)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    montiro_report_data_t *data = &ctx->packet;

    if (sc->node != NULL && sc->node->ch_or_sample < 0 &&
        sc->next_index < data->sample.pkt_count)
    {
        uint8_t *buffer = (uint8_t *)sc->node->addr;
        *output = buffer + data->sample.mem_payload_offset[sc->next_index];
        int len = (int)data->sample.mem_payload_len[sc->next_index];
        sc->next_index++;
        return len;
    }

    sc->node = data_list_get_valid(&ctx->data_list);
    sc->next_index = 0;
    sc->finalized = 0;

    if (sc->node == NULL) return 0;

    if (sc->node->ch_or_sample < 0)
    {
        if (!sc->finalized)
        {
            uint8_t *dummy;
            monitor_report_packet_process(cmd, sc->node, &dummy);
            sc->finalized = 1;
        }
        if (data->sample.pkt_count <= 0)
        {
            data_list_remove_node(&ctx->data_list, sc->node);
            sc->node = NULL;
            return 0;
        }
        uint8_t *buffer = (uint8_t *)sc->node->addr;
        *output = buffer + data->sample.mem_payload_offset[0];
        int len = (int)data->sample.mem_payload_len[0];
        sc->next_index = 1;
        return len;
    }

    {
        ListDataNode *channel_node = sc->node;
        sc->node = NULL;
        return monitor_report_packet_process(cmd, channel_node, output);
    }
}

int monitor_stream_handle(uint8_t **output)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    if (ctx->enable == TYPE_STREAM)
        return monitor_sample_output_step(CMD_STREAM, &s_stream_send, output);
    return 0;
}

int monitor_buffer_handle(uint8_t **output)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    if (ctx->enable == TYPE_BUFFER)
        return monitor_sample_output_step(CMD_BUFFER, &s_buffer_send, output);
    return 0;
}

void monitor_report_done(uint32_t free_addr)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    data_list_remove_of_addr(&ctx->data_list, free_addr);
    monitor_report_send_reset();
    if (ctx->enable == TYPE_STREAM)
    {
        if (ctx->packet.sample.pkt_count > 0 && !monitor_timer_sample_is_running())
            monitor_timer_sample_restart();
    }
}

int monitor_trigger_handle(void) { return 0; }

/*==============================================================================
 * Channel data API (V3)
 *============================================================================*/

int monitor_channel_add_data(uint16_t ch, void *data)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    StaticDataLinkedList *data_list = &ctx->data_list;
    uint32_t data_addr;
    static uint8_t lost_data[MONITOR_REPORT_MAXCOUNT];
    int ch_index = -1;
    int type_sz;

    if (MONITOR_PRIVATE_VAR_NAME(report_init) == 0 ||
        ctx->enable == 0 || ctx->packet.channel.pkt_count <= 0)
        return 0;
    if (data == NULL)
        return -1;

    for (uint16_t i = 0; i < ctx->packet.channel.pkt_count; i++)
    {
        if ((uint16_t)ctx->packet.data[i].addr_or_ch == ch)
        {
            ch_index = (int)i;
            break;
        }
    }
    if (ch_index < 0) return -2;

    type_sz = monitor_type_convert_byte((DATA_TYPE)ctx->packet.data[ch_index].type);
    if (type_sz <= 0)
        return -4;

    if (data_list_get_of_addr(data_list,
            (ctx->packet.mem_addr[ch_index] +
             (ctx->packet.channel.mem_cur_index[ch_index] *
              ALIGN_4(ctx->packet.channel.mem_single_len[ch_index])))) != NULL)
    {
        lost_data[ch_index] = 1;
        return -3;
    }

    data_addr = ctx->packet.mem_addr[ch_index] +
                (ctx->packet.channel.mem_cur_index[ch_index] *
                 ALIGN_4(ctx->packet.channel.mem_single_len[ch_index])) +
                MONITOR_REPORT_CHANNEL_HEAD_OFFSET +
                 (ctx->packet.channel.data_index[ch_index] * (uint32_t)type_sz);

    memcpy((void *)data_addr, data, (size_t)type_sz);

    ctx->packet.channel.data_index[ch_index]++;

    if (ctx->packet.channel.data_index[ch_index] >= ctx->packet.channel.data_count[ch_index])
    {
        ctx->packet.channel.data_index[ch_index] = 0;

        if (ctx->first_tick) { tick_time_clear(); ctx->first_tick = 0; }

        if (data_list_add(data_list,
                          (ctx->packet.mem_addr[ch_index] +
                           (ctx->packet.channel.mem_cur_index[ch_index] *
                            ALIGN_4(ctx->packet.channel.mem_single_len[ch_index]))),
                          ctx->packet.channel.mem_single_len[ch_index],
                          lost_data[ch_index], ch, tick_time_us_read32()))
        {
            lost_data[ch_index] = 0;
        }
        else { lost_data[ch_index] = 1; }
        if (ctx->packet.channel.is_double_mem[ch_index])
        {
            ctx->packet.channel.mem_cur_index[ch_index] =
                ctx->packet.channel.mem_cur_index[ch_index] == 0 ? 1 : 0;
        }
    }
    return lost_data[ch_index] == 0 ? 0 : -1;
}

int monitor_channel_report_array(uint16_t ch, void *array, uint32_t count)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    StaticDataLinkedList *data_list = &ctx->data_list;
    static uint8_t lost_data[MONITOR_REPORT_MAXCOUNT];

    if (MONITOR_PRIVATE_VAR_NAME(report_init) == 0 ||
        ctx->enable == 0 || ctx->packet.channel.pkt_count <= 0)
        return 0;
    if (array == NULL)
        return -1;

    for (uint16_t i = 0; i < ctx->packet.channel.pkt_count; i++)
    {
        if ((uint16_t)ctx->packet.data[i].addr_or_ch == ch)
        {
            int type_sz = monitor_type_convert_byte((DATA_TYPE)ctx->packet.data[i].type);
            if (type_sz <= 0)
                return -2;

            if (count != ctx->packet.channel.data_count[i])
            {
                MONITOR_LOG_ERR("ch array count mismatch, ch:%d, config:%d, report:%d\r\n",
                                ch, ctx->packet.channel.data_count[i], count);
                return -1;
            }
            if (data_list_get_of_addr(data_list, ctx->packet.mem_addr[i]) != NULL)
            {
                lost_data[i] = 1;
                return -1;
            }
            memcpy((void *)(ctx->packet.mem_addr[i] + MONITOR_REPORT_CHANNEL_HEAD_OFFSET),
                   array,
                   count * (uint32_t)type_sz);
            if (ctx->first_tick) { tick_time_clear(); ctx->first_tick = 0; }
            if (data_list_add(data_list, ctx->packet.mem_addr[i],
                              ctx->packet.channel.mem_single_len[i],
                              lost_data[i], ch, tick_time_us_read32()))
            {
                lost_data[i] = 0;
                return 0;
            }
            else { lost_data[i] = 1; return -1; }
        }
    }
    return -1;
}

bool monitor_report_addr_is_released(uint32_t addr)
{
    if (addr == 0) return false;
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    return (data_list_get_of_addr(&ctx->data_list, addr) == NULL);
}

bool monitor_report_ch_is_released(uint16_t ch)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    StaticDataLinkedList *data_list = &ctx->data_list;
    int ch_index = -1;

    if (MONITOR_PRIVATE_VAR_NAME(report_init) == 0 ||
        ctx->enable == 0 || ctx->packet.channel.pkt_count <= 0)
        return true;

    for (uint16_t i = 0; i < ctx->packet.channel.pkt_count; i++)
    {
        if ((uint16_t)ctx->packet.data[i].addr_or_ch == ch)
        {
            ch_index = (int)i;
            break;
        }
    }
    if (ch_index < 0) return true;

    if (ctx->packet.channel.is_double_mem[ch_index])
    {
        if (data_list_get_of_addr(data_list,
                (ctx->packet.mem_addr[ch_index] +
                 (ctx->packet.channel.mem_cur_index[ch_index] *
                  ALIGN_4(ctx->packet.channel.mem_single_len[ch_index])))) != NULL)
            return false;
    }
    else
    {
        if (data_list_get_of_addr(data_list, ctx->packet.mem_addr[ch_index]) != NULL)
            return false;
    }
    return true;
}

void monitor_report_init(void)
{
    monitor_report_t *ctx = MONITOR_REPORT_CTX;
    memset(ctx, 0, sizeof(monitor_report_t));
    init_static_data_list(&ctx->data_list);
    monitor_mem_reset();
    MONITOR_PRIVATE_VAR_NAME(report_init) = 1;
}
