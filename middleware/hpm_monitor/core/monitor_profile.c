/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include <string.h>
#include "monitor_report.h"
#include "monitor_profile.h"
#include "monitor_auth.h"
#include "monitor_log.h"

/*==============================================================================
 * Channel GET/SET callbacks (V3 — for DESC_MODE_CHANNEL)
 *============================================================================*/
static monitor_channel_get_cb_t s_channel_get_cb = NULL;
static monitor_channel_set_cb_t s_channel_set_cb = NULL;

void monitor_channel_register_get_cb(monitor_channel_get_cb_t callback)
{
    s_channel_get_cb = callback;
}

void monitor_channel_register_set_cb(monitor_channel_set_cb_t callback)
{
    s_channel_set_cb = callback;
}

/*==============================================================================
 * Special constants (placed in .rodata for ELF tooling)
 *============================================================================*/

/* pid | vid */
__attribute__ ((section(".rodata"), used))
const uint32_t d7d75a2a6eebafc3d2ec0a0be089e05322057c4c308d648b374b362ea7eff5fa = (MONITOR_PID << 16) | MONITOR_VID;

/* compile timestamp YYYYMMDDHHMMSS */
__attribute__ ((section(".rodata"), used))
const uint64_t be8443a5d67825271edb6f6bee202d6125a38e6aa8f2acbd54652d113af8793b = (((__DATE__[7u] - '0') * 10000000000000ul) +
                                                                                   ((__DATE__[8u] - '0') * 1000000000000ul) +
                                                                                   ((__DATE__[9u] - '0') * 100000000000ul) +
                                                                                   ((__DATE__[10u] - '0') * 10000000000ul) +
                                                                                   (((__DATE__[2u] == 'n' && __DATE__[1u] == 'a')   ? 1u
                                                                                     : (__DATE__[2u] == 'b')                        ? 2u
                                                                                     : (__DATE__[2u] == 'r' && __DATE__[1u] == 'a') ? 3u
                                                                                     : (__DATE__[2u] == 'r')                        ? 4u
                                                                                     : (__DATE__[2u] == 'y')                        ? 5u
                                                                                     : (__DATE__[2u] == 'n')                        ? 6u
                                                                                     : (__DATE__[2u] == 'l')                        ? 7u
                                                                                     : (__DATE__[2u] == 'g')                        ? 8u
                                                                                     : (__DATE__[2u] == 'p')                        ? 9u
                                                                                     : (__DATE__[2u] == 't')                        ? 10u
                                                                                     : (__DATE__[2u] == 'v')                        ? 11u
                                                                                                                                    : 12u) *
                                                                                    100000000ul) +
                                                                                   ((__DATE__[4u] == ' ' ? 0 : __DATE__[4u] - '0') * 10000000ul) +
                                                                                   ((__DATE__[5u] - '0') * 1000000ul) +
                                                                                   ((__TIME__[0u] - '0') * 100000ul) +
                                                                                   ((__TIME__[1u] - '0') * 10000ul) +
                                                                                   ((__TIME__[3u] - '0') * 1000ul) +
                                                                                   ((__TIME__[4u] - '0') * 100ul) +
                                                                                   ((__TIME__[6u] - '0') * 10ul) +
                                                                                   ((__TIME__[7u] - '0') * 1ul));

/*==============================================================================
 * Channel registry
 *============================================================================*/
monitor_var_info_t MONITOR_PRIVATE_VAR_NAME(monitor_registry)[MONITOR_CHANNEL_MAXCOUNT];
uint32_t MONITOR_PRIVATE_VAR_NAME(monitor_registry_count);

/*==============================================================================
 * CRC32 (polynomial 0xBEAF5AA5, same as V2)
 *============================================================================*/
static uint32_t private_crc32(uint8_t *data, uint32_t length)
{
    const uint32_t polynomial = 0xbeaf5aa5;
    uint32_t crc = 0xFFFFFFFF;
    for (uint32_t i = 0; i < length; i++)
    {
        crc ^= data[i];
        for (int j = 0; j < 8; j++)
        {
            crc = (crc >> 1) ^ (polynomial & ~((crc & 1) - 1));
        }
    }
    return crc;
}

/*==============================================================================
 * Type helpers
 *============================================================================*/
bool payload_is_channel_type(uint32_t value)
{
    return ((value & MONITOR_PAYLOAD_CH_MASK) == MONITOR_PAYLOAD_CH_MASK);
}

int monitor_type_convert_byte(DATA_TYPE type)
{
    switch (type)
    {
    case TYPE_BOOL:   return (int)sizeof(bool);
    case TYPE_UINT8:  return (int)sizeof(uint8_t);
    case TYPE_INT8:   return (int)sizeof(int8_t);
    case TYPE_UINT16: return (int)sizeof(uint16_t);
    case TYPE_INT16:  return (int)sizeof(int16_t);
    case TYPE_UINT32: return (int)sizeof(uint32_t);
    case TYPE_INT32:  return (int)sizeof(int32_t);
    case TYPE_UINT64: return (int)sizeof(uint64_t);
    case TYPE_INT64:  return (int)sizeof(int64_t);
    case TYPE_FLOAT:  return (int)sizeof(float);
    case TYPE_DOUBLE: return (int)sizeof(double);
    default:          return -1;
    }
}

uint16_t monitor_desc_validate(const data_desc_v3_t *desc)
{
    int type_sz;

    if (desc == NULL)
        return RESULT_PAYLOAD_ERR;

    if (desc->mode != DESC_MODE_ADDR && desc->mode != DESC_MODE_CHANNEL)
        return RESULT_PAYLOAD_ERR;

    type_sz = monitor_type_convert_byte((DATA_TYPE)desc->type);
    if (type_sz <= 0)
        return RESULT_DATA_TYPE_ERR;

    if (desc->data_len != (uint16_t)type_sz)
        return RESULT_DATA_LEN_ERR;

    return RESULT_SUCCESS;
}

/*==============================================================================
 * Direct memory GET/SET (ELF-based — preserved from V2)
 *
 * Used when data_desc_v3_t.mode == DESC_MODE_ADDR.
 * Middleware directly reads/writes the memory address provided by the host.
 *============================================================================*/
uint16_t monitor_get_value(uint8_t type, uint32_t addr, uint8_t *data)
{
    if (data == NULL)
        return RESULT_PAYLOAD_ERR;
    switch (type)
    {
    case TYPE_BOOL:   { *(bool *)data     = *(bool *)addr;     } break;
    case TYPE_UINT8:  { *(uint8_t *)data  = *(uint8_t *)addr;  } break;
    case TYPE_INT8:   { *(int8_t *)data   = *(int8_t *)addr;   } break;
    case TYPE_UINT16: { *(uint16_t *)data = *(uint16_t *)addr; } break;
    case TYPE_INT16:  { *(int16_t *)data  = *(int16_t *)addr;  } break;
    case TYPE_UINT32: { *(uint32_t *)data = *(uint32_t *)addr; } break;
    case TYPE_INT32:  { *(int32_t *)data  = *(int32_t *)addr;  } break;
    case TYPE_UINT64: { *(uint64_t *)data = *(uint64_t *)addr; } break;
    case TYPE_INT64:  { *(int64_t *)data  = *(int64_t *)addr;  } break;
    case TYPE_FLOAT:  { *(float *)data    = *(float *)addr;    } break;
    case TYPE_DOUBLE: { *(double *)data   = *(double *)addr;   } break;
    default: return RESULT_PAYLOAD_ERR;
    }
    return RESULT_SUCCESS;
}

uint16_t monitor_set_value(uint8_t type, uint32_t addr, uint8_t *data)
{
    if (data == NULL)
        return RESULT_PAYLOAD_ERR;
    switch (type)
    {
    case TYPE_BOOL:   { *(bool *)addr     = *(bool *)data;     } break;
    case TYPE_UINT8:  { *(uint8_t *)addr  = *(uint8_t *)data;  } break;
    case TYPE_INT8:   { *(int8_t *)addr   = *(int8_t *)data;   } break;
    case TYPE_UINT16: { *(uint16_t *)addr = *(uint16_t *)data; } break;
    case TYPE_INT16:  { *(int16_t *)addr  = *(int16_t *)data;  } break;
    case TYPE_UINT32: { *(uint32_t *)addr = *(uint32_t *)data; } break;
    case TYPE_INT32:  { *(int32_t *)addr  = *(int32_t *)data;  } break;
    case TYPE_UINT64: { *(uint64_t *)addr = *(uint64_t *)data; } break;
    case TYPE_INT64:  { *(int64_t *)addr  = *(int64_t *)data;  } break;
    case TYPE_FLOAT:  { *(float *)addr    = *(float *)data;    } break;
    case TYPE_DOUBLE: { *(double *)addr   = *(double *)data;   } break;
    default: return RESULT_PAYLOAD_ERR;
    }
    return RESULT_SUCCESS;
}

/*==============================================================================
 * Per-channel handlers (V3 — for special channels with side effects)
 *
 * Handlers take precedence over the automatic memory access below. Register
 * from a constructor in the owning component; the table is keyed by channel
 * ID, so registration order across translation units does not matter.
 *============================================================================*/
#define MONITOR_CHANNEL_HANDLER_MAXCOUNT (64)

typedef struct {
    uint16_t channel;
    monitor_channel_get_cb_t get_cb;
    monitor_channel_set_cb_t set_cb;
} monitor_channel_handler_t;

static monitor_channel_handler_t s_channel_handlers[MONITOR_CHANNEL_HANDLER_MAXCOUNT];
static uint16_t s_channel_handler_count;

void monitor_channel_register_handler(uint16_t channel,
                                      monitor_channel_get_cb_t get_cb,
                                      monitor_channel_set_cb_t set_cb)
{
    for (uint16_t i = 0; i < s_channel_handler_count; i++) {
        if (s_channel_handlers[i].channel == channel) {
            s_channel_handlers[i].get_cb = get_cb;
            s_channel_handlers[i].set_cb = set_cb;
            return;
        }
    }
    if (s_channel_handler_count < MONITOR_CHANNEL_HANDLER_MAXCOUNT) {
        s_channel_handlers[s_channel_handler_count].channel = channel;
        s_channel_handlers[s_channel_handler_count].get_cb = get_cb;
        s_channel_handlers[s_channel_handler_count].set_cb = set_cb;
        s_channel_handler_count++;
    }
}

static const monitor_channel_handler_t *monitor_channel_handler_find(uint16_t channel)
{
    for (uint16_t i = 0; i < s_channel_handler_count; i++) {
        if (s_channel_handlers[i].channel == channel)
            return &s_channel_handlers[i];
    }
    return NULL;
}

/*==============================================================================
 * Channel GET/SET (V3 — for DESC_MODE_CHANNEL)
 *
 * Dispatch order:
 *   1. per-channel handler (special channels: bode/pulse, ...)
 *   2. registry entry — direct memory access (host read-write)
 *   3. legacy global app callback (backward compatibility)
 *============================================================================*/
static uint16_t monitor_channel_get_value(uint16_t channel, uint8_t type,
                                           uint8_t *data, uint16_t data_len)
{
    const monitor_channel_handler_t *handler = monitor_channel_handler_find(channel);
    const monitor_var_info_t *entry;

    if (handler != NULL && handler->get_cb != NULL)
        return handler->get_cb(channel, type, data, data_len);

    entry = monitor_ch_info_find_by_channel(channel);
    if (entry != NULL) {
        if (entry->addr == NULL)
            return RESULT_GET_ERR;
        if (entry->type_index_t != type)
            return RESULT_DATA_TYPE_ERR;
        memcpy(data, entry->addr, data_len);
        return RESULT_SUCCESS;
    }

    if (s_channel_get_cb != NULL)
        return s_channel_get_cb(channel, type, data, data_len);
    return RESULT_GET_ERR;
}

static uint16_t monitor_channel_set_value(uint16_t channel, uint8_t type,
                                           const uint8_t *data, uint16_t data_len)
{
    const monitor_channel_handler_t *handler = monitor_channel_handler_find(channel);
    const monitor_var_info_t *entry;

    if (handler != NULL && handler->set_cb != NULL)
        return handler->set_cb(channel, type, data, data_len);

    entry = monitor_ch_info_find_by_channel(channel);
    if (entry != NULL) {
        if (entry->type_index_t != type)
            return RESULT_DATA_TYPE_ERR;
        memcpy((void *)entry->addr, data, data_len);
        return RESULT_SUCCESS;
    }

    if (s_channel_set_cb != NULL)
        return s_channel_set_cb(channel, type, data, data_len);
    return RESULT_SET_ERR;
}

/*==============================================================================
 * Unified GET/SET dispatcher — routes by data_desc_v3_t.mode
 *
 * mode == DESC_MODE_ADDR (0):    direct memory access (ELF-based)
 * mode == DESC_MODE_CHANNEL (1): handler / registry memory access (channel-based)
 *============================================================================*/
static uint16_t monitor_desc_get_value(const data_desc_v3_t *desc, uint8_t *data_buf)
{
    if (desc->mode == DESC_MODE_ADDR)
    {
        return monitor_get_value(desc->type, desc->addr_or_ch, data_buf);
    }
    else if (desc->mode == DESC_MODE_CHANNEL)
    {
        return monitor_channel_get_value((uint16_t)desc->addr_or_ch, desc->type,
                                          data_buf, desc->data_len);
    }
    return RESULT_PAYLOAD_ERR;
}

static uint16_t monitor_desc_set_value(const data_desc_v3_t *desc, const uint8_t *data_buf)
{
    if (desc->mode == DESC_MODE_ADDR)
    {
        return monitor_set_value(desc->type, desc->addr_or_ch, (uint8_t *)data_buf);
    }
    else if (desc->mode == DESC_MODE_CHANNEL)
    {
        return monitor_channel_set_value((uint16_t)desc->addr_or_ch, desc->type,
                                          data_buf, desc->data_len);
    }
    return RESULT_PAYLOAD_ERR;
}

static uint16_t monitor_profile_payload_validate(uint16_t cmd, uint8_t *data)
{
    uint32_t payload_len = monitor_profile_get_payload_len(data);
    monitor_payload_v3_t *payload;
    uint8_t *cursor;
    uint8_t *payload_end;

    if (payload_len < MONITOR_PAYLOAD_HDR_V3_SIZE)
        return RESULT_PAYLOAD_ERR;

    payload = monitor_profile_get_payload(data);
    if (payload->pkt_count == 0)
        return RESULT_PAYLOAD_ERR;

    cursor = (uint8_t *)(payload + 1);
    payload_end = data + MONITOR_V3_PAYLOAD_OFFSET + payload_len;

    if (cmd == CMD_GETVALUE || cmd == CMD_SETVALUE)
    {
        if (payload->flag != PAYLOAD_FLAG_PER_ITEM)
            return RESULT_PAYLOAD_ERR;
        if (payload->dat_count != 1)
            return RESULT_DATA_LEN_ERR;
        if (payload->freq != 0)
            return RESULT_PAYLOAD_ERR;
    }
    else if (cmd == CMD_NOTIFY || cmd == CMD_STREAM || cmd == CMD_BUFFER)
    {
        if (payload->flag != PAYLOAD_FLAG_BLOCK)
            return RESULT_PAYLOAD_ERR;
    }

    for (uint8_t i = 0; i < payload->pkt_count; i++)
    {
        data_desc_v3_t *desc;
        uint16_t result;

        if ((uint32_t)(payload_end - cursor) < DATA_DESC_V3_SIZE)
            return RESULT_DATA_LEN_ERR;

        desc = (data_desc_v3_t *)cursor;
        result = monitor_desc_validate(desc);
        if (result != RESULT_SUCCESS)
            return result;

        cursor += DATA_DESC_V3_SIZE;
        if (cmd == CMD_SETVALUE)
        {
            if ((uint32_t)(payload_end - cursor) < desc->data_len)
                return RESULT_DATA_LEN_ERR;
            cursor += desc->data_len;
        }
    }

    if (cursor != payload_end)
        return RESULT_DATA_LEN_ERR;

    return RESULT_SUCCESS;
}

/*==============================================================================
 * V3 Frame Accessors
 *============================================================================*/

uint16_t monitor_profile_get_frm_len(uint8_t *data)
{
    return *(uint16_t *)(data + 6);
}

void monitor_profile_set_frm_len(uint8_t *data, uint16_t frm_len)
{
    *(uint16_t *)(data + 6) = frm_len;
}

uint32_t monitor_profile_crc32(uint8_t *data)
{
    uint16_t frm_len = monitor_profile_get_frm_len(data);
    /* CRC over bytes from INDEX (offset 12) to END (offset frm_len-1) inclusive */
    uint32_t crc_len = frm_len - MONITOR_V3_CRC_OFFSET;
    return private_crc32(data + MONITOR_V3_CRC_OFFSET, crc_len);
}

void monitor_profile_set_header(uint8_t *data)
{
    *(uint16_t *)(data + 0)  = MONITOR_START_CMD;
    *(uint16_t *)(data + 2)  = MONITOR_MAGIC_CMD;
    *(uint16_t *)(data + 4)  = MONITOR_PROFILE_VERSION;
    /* FRM_LEN at offset 6 — set later by caller */
    *(uint32_t *)(data + 8)  = 0;   /* CRC32 placeholder */
    *(uint32_t *)(data + 18) = 0;   /* TIMING placeholder */
}

void monitor_profile_set_end(uint8_t *data)
{
    uint16_t frm_len = monitor_profile_get_frm_len(data);
    *(uint16_t *)(data + frm_len - 2) = MONITOR_END_CMD;
}

uint32_t monitor_profile_get_crc32(uint8_t *data)
{
    return *(uint32_t *)(data + 8);
}

void monitor_profile_set_crc32(uint8_t *data, uint32_t crc32)
{
    *(uint32_t *)(data + 8) = crc32;
}

uint16_t monitor_profile_get_index(uint8_t *data)
{
    return *(uint16_t *)(data + 12);
}

void monitor_profile_set_index(uint8_t *data, uint16_t index)
{
    *(uint16_t *)(data + 12) = index;
}

uint16_t monitor_profile_get_cmd(uint8_t *data)
{
    return *(uint16_t *)(data + 14);
}

void monitor_profile_set_cmd(uint8_t *data, uint16_t cmd)
{
    *(uint16_t *)(data + 14) = cmd;
}

uint16_t monitor_profile_get_result(uint8_t *data)
{
    return *(uint16_t *)(data + 16);
}

void monitor_profile_set_result(uint8_t *data, uint16_t result)
{
    *(uint16_t *)(data + 16) = result;
}

uint32_t monitor_profile_get_timing(uint8_t *data)
{
    return *(uint32_t *)(data + 18);
}

void monitor_profile_set_timing(uint8_t *data, uint32_t tick_us)
{
    *(uint32_t *)(data + 18) = tick_us;
}

uint32_t monitor_profile_get_payload_len(uint8_t *data)
{
    uint16_t frm_len = monitor_profile_get_frm_len(data);
    if (frm_len <= MONITOR_V3_MIN_FRAME_SIZE)
        return 0;
    return (uint32_t)(frm_len - MONITOR_V3_MIN_FRAME_SIZE);
}

monitor_payload_v3_t *monitor_profile_get_payload(uint8_t *data)
{
    return (monitor_payload_v3_t *)(data + MONITOR_V3_PAYLOAD_OFFSET);
}

/*==============================================================================
 * Payload processing (V3 — dual-mode: address + channel)
 *============================================================================*/
uint16_t monitor_profile_payload_process(uint16_t cmd, uint8_t *data, uint32_t length)
{
    uint16_t result = RESULT_SUCCESS;
    uint32_t payload_len = monitor_profile_get_payload_len(data);
    uint8_t i;
    uint16_t validate_result;

    if (data == NULL)
        return RESULT_PAYLOAD_ERR;

    if (payload_len == 0)
        return RESULT_SUCCESS;

    monitor_payload_v3_t *payload = monitor_profile_get_payload(data);

    validate_result = monitor_profile_payload_validate(cmd, data);
    if (validate_result != RESULT_SUCCESS)
        return validate_result;

    MONITOR_LOG_DBG("cmd:%04x\r\n", cmd);
    MONITOR_LOG_DBG("result:%04x\r\n", monitor_profile_get_result(data));
    MONITOR_LOG_DBG("pkt_count:%d\r\n", payload->pkt_count);
    MONITOR_LOG_DBG("flag:%d\r\n", payload->flag);
    MONITOR_LOG_DBG("dat_count:%d\r\n", payload->dat_count);
    MONITOR_LOG_DBG("freq:%d\r\n", payload->freq);

    switch (cmd)
    {
    case CMD_GETVALUE:
    {
        uint8_t *desc_base = (uint8_t *)(payload + 1);
        uint32_t new_payload_len = MONITOR_PAYLOAD_HDR_V3_SIZE;
        uint8_t *cursor;

        /* Host GET requests contain descriptors only. Build the response as
         * [payload_hdr][desc0][data0]...[descN][dataN] without overwriting
         * unread descriptors by expanding from the end of the buffer. */
        for (i = 0; i < payload->pkt_count; i++)
        {
            data_desc_v3_t *desc = (data_desc_v3_t *)(desc_base + (DATA_DESC_V3_SIZE * i));
            new_payload_len += DATA_DESC_V3_SIZE + desc->data_len;
        }

        if (MONITOR_V3_FRAME_LEN(new_payload_len) > MONITOR_PROFILE_MAXSIZE)
            return RESULT_PROFILE_OVERFLOW;

        cursor = data + MONITOR_V3_PAYLOAD_OFFSET + new_payload_len;
        for (int idx = (int)payload->pkt_count - 1; idx >= 0; idx--)
        {
            data_desc_v3_t desc;
            uint8_t *data_slot;
            uint8_t *desc_slot;

            memcpy(&desc, desc_base + (DATA_DESC_V3_SIZE * (uint32_t)idx), DATA_DESC_V3_SIZE);
            cursor -= desc.data_len;
            data_slot = cursor;
            result = monitor_desc_get_value(&desc, data_slot);
            if (result != RESULT_SUCCESS)
                return result;

            cursor -= DATA_DESC_V3_SIZE;
            desc_slot = cursor;
            memcpy(desc_slot, &desc, DATA_DESC_V3_SIZE);
        }

        monitor_profile_set_frm_len(data, MONITOR_V3_FRAME_LEN(new_payload_len));
    }
    break;

    case CMD_SETVALUE:
    {
        /* FLAG=0 (per-item): each desc has inline data after it.
         * Read the value from inline data, write (memory or channel),
         * then read back into the same slot to confirm. */
        uint8_t *cursor = (uint8_t *)(payload + 1);
        for (i = 0; i < payload->pkt_count; i++)
        {
            data_desc_v3_t *desc = (data_desc_v3_t *)cursor;
            uint8_t *data_slot = cursor + DATA_DESC_V3_SIZE;

            result = monitor_desc_set_value(desc, data_slot);
            if (result != RESULT_SUCCESS)
                return result;

            /* read back to confirm */
            result = monitor_desc_get_value(desc, data_slot);
            if (result != RESULT_SUCCESS)
                return result;

            cursor = data_slot + desc->data_len;
        }
        {
            uint32_t new_payload_len = (uint32_t)(cursor - (uint8_t *)payload);
            monitor_profile_set_frm_len(data, MONITOR_V3_FRAME_LEN(new_payload_len));
        }
    }
    break;

    case CMD_NOTIFY:
    {
        monitor_notify_stop();
        if (monitor_notify_set(data, length) != 0)
        {
            MONITOR_LOG_ERR("BAD, notify set fail!\r\n");
            return RESULT_PAYLOAD_ERR;
        }
        return RESULT_SUCCESS;
    }
    break;

    case CMD_STREAM:
    {
        int ret;
        monitor_stream_stop();
        ret = monitor_stream_set(data, length);
        if (ret != 0)
        {
            MONITOR_LOG_ERR("BAD, stream set fail:%d!\r\n", ret);
            /* -3: variables exceed the platform STREAM/BUFFER channel limit */
            return (ret == -3) ? RESULT_CONFIG_ERR : RESULT_PAYLOAD_ERR;
        }
        return RESULT_SUCCESS;
    }
    break;

    case CMD_BUFFER:
    {
        int ret;
        monitor_buffer_stop();
        ret = monitor_buffer_set(data, length);
        if (ret != 0)
        {
            MONITOR_LOG_ERR("BAD, buffer set fail:%d!\r\n", ret);
            /* -3: variables exceed the platform STREAM/BUFFER channel limit */
            return (ret == -3) ? RESULT_CONFIG_ERR : RESULT_PAYLOAD_ERR;
        }
        return RESULT_SUCCESS;
    }
    break;

    case CMD_TRIGGER:
    {
        /* reserved for future implementation */
    }
    break;

    default:
        return RESULT_PAYLOAD_ERR;
    }

    return result;
}

/*==============================================================================
 * GETINFO processing (V3)
 *============================================================================*/
uint16_t monitor_profile_info_process(uint8_t *data)
{
    monitor_info_v3_t *info;

    if (data == NULL)
        return RESULT_PAYLOAD_ERR;

    info = (monitor_info_v3_t *)(data + MONITOR_V3_PAYLOAD_OFFSET);
    info->vid = (uint16_t)(d7d75a2a6eebafc3d2ec0a0be089e05322057c4c308d648b374b362ea7eff5fa & 0xFFFF);
    info->pid = (uint16_t)(d7d75a2a6eebafc3d2ec0a0be089e05322057c4c308d648b374b362ea7eff5fa >> 16);
    info->monitor_version = be8443a5d67825271edb6f6bee202d6125a38e6aa8f2acbd54652d113af8793b;
    info->maxsize = MONITOR_PROFILE_MAXSIZE;
    info->memsize = MONITOR_MEM_SIZE;
    info->maxcount = 0xFFFF;  /* 16-bit wire field cap; actual bound is memsize */
    info->threshold = 0;
    info->ch_count = (uint16_t)MONITOR_PRIVATE_VAR_NAME(monitor_registry_count);
    /* Reuse the formerly reserved field as a capability report: the host needs
     * this to pre-check STREAM/BUFFER variable count before starting a capture
     * (it already does the same with memsize). */
    info->rsvd = (uint16_t)MONITOR_STREAM_BUFFER_MAXCOUNT;

    monitor_profile_set_frm_len(data, MONITOR_V3_FRAME_LEN(sizeof(monitor_info_v3_t)));
    return RESULT_SUCCESS;
}

/*==============================================================================
 * CHANNEL_LIST processing (V3 new)
 *
 * Payload layout:
 *   [count 16bit] [entry_0] ... [entry_N-1]
 *   entry_i = [name_len 8bit] [name bytes] [channel 16bit] [type 8bit] [count 16bit] [freq 32bit]
 *============================================================================*/
uint16_t monitor_profile_channel_list_process(uint8_t *data)
{
    uint32_t reg_count = MONITOR_PRIVATE_VAR_NAME(monitor_registry_count);
    uint8_t *cursor = data + MONITOR_V3_PAYLOAD_OFFSET;

    *(uint16_t *)cursor = (uint16_t)reg_count;
    cursor += 2;

    for (uint32_t i = 0; i < reg_count; i++)
    {
        const monitor_var_info_t *entry = &MONITOR_PRIVATE_VAR_NAME(monitor_registry)[i];
        uint8_t name_len = (uint8_t)strlen(entry->name_t);
        uint32_t entry_len;

        if (name_len > 63) name_len = 63;
        entry_len = 1U + name_len + 2U + 1U + 2U + 4U;
        if ((uint32_t)(cursor - (data + MONITOR_V3_PAYLOAD_OFFSET)) + entry_len > MONITOR_PAYLOAD_MAXSIZE)
        {
            MONITOR_LOG_ERR("BAD, channel list overflow!\r\n");
            return RESULT_PROFILE_OVERFLOW;
        }

        *cursor++ = name_len;
        memcpy(cursor, entry->name_t, name_len);
        cursor += name_len;
        *(uint16_t *)cursor = (uint16_t)entry->channel_t;
        cursor += 2;
        *cursor++ = entry->type_index_t;
        *(uint16_t *)cursor = entry->count_t;
        cursor += 2;
        *(uint32_t *)cursor = entry->freq_t;
        cursor += 4;
    }

    uint32_t payload_len = (uint32_t)(cursor - (data + MONITOR_V3_PAYLOAD_OFFSET));
    if (payload_len > MONITOR_PAYLOAD_MAXSIZE)
    {
        MONITOR_LOG_ERR("BAD, channel list overflow!\r\n");
        return RESULT_PROFILE_OVERFLOW;
    }

    monitor_profile_set_frm_len(data, MONITOR_V3_FRAME_LEN(payload_len));
    return RESULT_SUCCESS;
}

/*==============================================================================
 * Command dispatch
 *============================================================================*/
uint16_t monitor_profile_cmd_process(uint16_t cmd, uint16_t parse_result, uint8_t *data, uint32_t length)
{
    switch (cmd)
    {
    case CMD_CONNECT:
    {
        monitor_profile_set_header(data);
        monitor_profile_set_cmd(data, CMD_CONNECT);
        monitor_profile_set_frm_len(data, MONITOR_V3_MIN_FRAME_SIZE);
        return RESULT_SUCCESS;
    }
    break;

    case CMD_GETINFO:
    {
        monitor_profile_set_header(data);
        monitor_profile_set_cmd(data, CMD_GETINFO);
        if (parse_result == RESULT_SUCCESS)
            return monitor_profile_info_process(data);
        monitor_profile_set_frm_len(data, MONITOR_V3_MIN_FRAME_SIZE);
        return parse_result;
    }
    break;

    case CMD_CHANNEL_LIST:
    {
        monitor_profile_set_header(data);
        monitor_profile_set_cmd(data, CMD_CHANNEL_LIST);
        if (parse_result == RESULT_SUCCESS)
            return monitor_profile_channel_list_process(data);
        monitor_profile_set_frm_len(data, MONITOR_V3_MIN_FRAME_SIZE);
        return parse_result;
    }
    break;

    case CMD_AUTH_CHALLENGE:
    {
        monitor_profile_set_header(data);
        monitor_profile_set_cmd(data, CMD_AUTH_RESPONSE);
        if (parse_result == RESULT_SUCCESS)
            return monitor_auth_process(data, length);
        monitor_profile_set_frm_len(data, MONITOR_V3_MIN_FRAME_SIZE);
        return parse_result;
    }
    break;

    case CMD_GETVALUE:
    case CMD_SETVALUE:
    case CMD_NOTIFY:
    case CMD_STREAM:
    case CMD_BUFFER:
    case CMD_TRIGGER:
    {
        monitor_profile_set_header(data);
        monitor_profile_set_cmd(data, cmd);
        if (parse_result == RESULT_SUCCESS)
            return monitor_profile_payload_process(cmd, data, length);
        monitor_profile_set_frm_len(data, MONITOR_V3_MIN_FRAME_SIZE);
        return parse_result;
    }
    break;

    default:
    {
        return RESULT_CMD_ERR;
    }
    break;
    }
    return RESULT_BAD;
}

/*==============================================================================
 * V3 Frame Parser
 *
 * Optimized for V3 with FRM_LEN at offset 6:
 *   1. Sync-word hunt (START+MAGIC)
 *   2. Read FRM_LEN → immediately know total frame size
 *   3. Validate FRM_LEN bounds
 *   4. Verify END marker
 *   5. Check VER == 3 (reject V1/V2 with RESULT_VER_ERR)
 *   6. Verify CRC32
 *   7. Verify CMD direction
 *============================================================================*/
uint16_t monitor_profile_parse(uint8_t *data, uint32_t length, uint32_t *drop_offset, uint32_t *expect_length)
{
    uint32_t i;
    uint8_t flag = 0;
    uint16_t frm_len;

    if (data == NULL || drop_offset == NULL || expect_length == NULL)
    {
        return RESULT_BAD;
    }

#if (CONFIG_MONITOR_DBG_LEVEL >= MONITOR_DBG_LOG)
    MONITOR_LOG_DBG("len:%d,data:", length);
    for (i = 0; i + 3 < length; i++)
    {
        MONITOR_LOG_RAW(" %02x", data[i]);
    }
    MONITOR_LOG_RAW("\r\n");
#endif

    /* Step 1: minimum length check */
    if (length < MONITOR_V3_MIN_FRAME_SIZE)
    {
        *drop_offset = 0;
        *expect_length = MONITOR_V3_MIN_FRAME_SIZE - length;
        return RESULT_HEAD_ERR;
    }

    /* Step 2: sync word hunt */
    for (i = 0; i < length; i++)
    {
        if (*(uint16_t *)(data + i) == MONITOR_START_CMD &&
            *(uint16_t *)(data + i + 2) == MONITOR_MAGIC_CMD)
        {
            MONITOR_LOG_DBG("head:[%d]:%04x,[%d]:%04x\r\n", i,
                            *(uint16_t *)(data + i),
                            i + 2, *(uint16_t *)(data + i + 2));
            flag = 1;
            break;
        }
    }

    if (flag == 0)
    {
        *drop_offset = length;
        *expect_length = MONITOR_V3_MIN_FRAME_SIZE;
        MONITOR_LOG_DBG("bad!, no head\r\n");
        return RESULT_HEAD_ERR;
    }

    *drop_offset = i;

    /* Step 3: check VER before interpreting V3-only fields. */
    if ((length - i) < 6)
    {
        *expect_length = 6 - (length - i);
        MONITOR_LOG_DBG("no ver, expect:%d\r\n", *expect_length);
        return RESULT_HEAD_ERR;
    }

    {
        uint16_t ver = *(uint16_t *)(data + i + 4);
        if (ver != MONITOR_PROFILE_VERSION)
        {
            *drop_offset += 6;
            *expect_length = ((length - *drop_offset) > MONITOR_V3_MIN_FRAME_SIZE) ? 0
                             : (MONITOR_V3_MIN_FRAME_SIZE - (length - *drop_offset));
            MONITOR_LOG_ERR("The protocol version does not match, got:0x%04X, expect:0x%04X\r\n",
                            ver, MONITOR_PROFILE_VERSION);
            return RESULT_VER_ERR;
        }
    }

    /* Step 4: read FRM_LEN at offset 6 (V3 key optimization) */
    if ((length - i) < 8)
    {
        *expect_length = 8 - (length - i);
        MONITOR_LOG_DBG("no frm_len, expect:%d\r\n", *expect_length);
        return RESULT_HEAD_ERR;
    }

    frm_len = *(uint16_t *)(data + i + 6);
    MONITOR_LOG_DBG("frm_len:%d\r\n", frm_len);

    /* Step 4: validate frm_len */
    if (frm_len < MONITOR_V3_MIN_FRAME_SIZE)
    {
        *drop_offset += 2;
        *expect_length = MONITOR_V3_MIN_FRAME_SIZE;
        MONITOR_LOG_ERR("Bad frm_len too small:%d\r\n", frm_len);
        return RESULT_HEAD_ERR;
    }

    if (frm_len > MONITOR_PROFILE_MAXSIZE)
    {
        *drop_offset += 2;
        *expect_length = ((length - *drop_offset) > MONITOR_V3_MIN_FRAME_SIZE) ? 0
                         : (MONITOR_V3_MIN_FRAME_SIZE - (length - *drop_offset));
        MONITOR_LOG_ERR("Recv data overflow, frm_len:%d\r\n", frm_len);
        return RESULT_PROFILE_OVERFLOW;
    }

    /* Step 5: wait until full frame is available */
    if ((length - i) < frm_len)
    {
        *expect_length = frm_len - (length - i);
        return RESULT_HEAD_ERR;
    }

    /* Step 6: verify END marker */
    if (*(uint16_t *)(data + i + frm_len - 2) != MONITOR_END_CMD)
    {
        *drop_offset += 2;
        *expect_length = ((length - *drop_offset) > MONITOR_V3_MIN_FRAME_SIZE) ? 0
                         : (MONITOR_V3_MIN_FRAME_SIZE - (length - *drop_offset));
        MONITOR_LOG_ERR("The End no match\r\n");
        return RESULT_HEAD_ERR;
    }

    /* Step 7: CRC32 check */
    {
        uint8_t *frame = data + i;
        uint32_t rx_crc  = *(uint32_t *)(frame + 8);
        uint32_t calc_crc = monitor_profile_crc32(frame);
        if (rx_crc != calc_crc)
        {
            uint16_t _frm = *(uint16_t *)(frame + 6);
            uint32_t _crc_len = _frm - MONITOR_V3_CRC_OFFSET;
            MONITOR_LOG_ERR("[CRC32] frame_crc:0x%08lX calc:0x%08lX ver:%04X frm_len:%d crc_len:%d\r\n",
                            rx_crc, calc_crc,
                            *(uint16_t *)(frame + 4), _frm, _crc_len);
#if (CONFIG_MONITOR_DBG_LEVEL >= MONITOR_DBG_LOG)
            MONITOR_LOG_RAW("[CRC32] input (%d bytes): ", _crc_len);
            for (uint32_t _k = 0; _k < _crc_len; _k++)
                MONITOR_LOG_RAW("%02X ", frame[MONITOR_V3_CRC_OFFSET + _k]);
            MONITOR_LOG_RAW("\r\n");
            MONITOR_LOG_RAW("[CRC32] full frame (%d bytes): ", _frm);
            for (uint32_t _k = 0; _k < _frm; _k++)
                MONITOR_LOG_RAW("%02X ", frame[_k]);
            MONITOR_LOG_RAW("\r\n");
#endif

            *drop_offset += _frm;
            *expect_length = ((length - *drop_offset) > MONITOR_V3_MIN_FRAME_SIZE) ? 0
                             : (MONITOR_V3_MIN_FRAME_SIZE - (length - *drop_offset));
            return RESULT_CRC_ERR;
        }
    }

    /* Step 8: verify host command direction */
    {
        uint16_t cmd = *(uint16_t *)(data + i + 14);
        if ((cmd & MONITOR_CMD_HOST_MASK) == 0)
        {
            *drop_offset += frm_len;
            *expect_length = ((length - *drop_offset) > MONITOR_V3_MIN_FRAME_SIZE) ? 0
                             : (MONITOR_V3_MIN_FRAME_SIZE - (length - *drop_offset));
            MONITOR_LOG_ERR("Cmd is error!, cmd:0x%04X\r\n", cmd);
            return RESULT_CMD_ERR;
        }
    }

    *drop_offset += frm_len;
    *expect_length = ((length - *drop_offset) > MONITOR_V3_MIN_FRAME_SIZE) ? 0
                     : (MONITOR_V3_MIN_FRAME_SIZE - (length - *drop_offset));

    return RESULT_SUCCESS;
}

/*==============================================================================
 * Channel registry lookup
 *============================================================================*/
const monitor_var_info_t *monitor_ch_info_find_by_name(const char *name)
{
    for (uint32_t i = 0; i < MONITOR_PRIVATE_VAR_NAME(monitor_registry_count); i++)
    {
        if (strcmp(MONITOR_PRIVATE_VAR_NAME(monitor_registry)[i].name_t, name) == 0)
            return &MONITOR_PRIVATE_VAR_NAME(monitor_registry)[i];
    }
    return NULL;
}

const monitor_var_info_t *monitor_ch_info_find_by_channel(uint16_t channel)
{
    for (uint32_t i = 0; i < MONITOR_PRIVATE_VAR_NAME(monitor_registry_count); i++)
    {
        if (MONITOR_PRIVATE_VAR_NAME(monitor_registry)[i].channel_t == channel)
            return &MONITOR_PRIVATE_VAR_NAME(monitor_registry)[i];
    }
    return NULL;
}

uint32_t monitor_ch_info_get_registry_count(void)
{
    return MONITOR_PRIVATE_VAR_NAME(monitor_registry_count);
}

void monitor_ch_info_print_registry(void)
{
    printf("Monitor Registry (%zu/%d entries):\n",
           MONITOR_PRIVATE_VAR_NAME(monitor_registry_count), MONITOR_CHANNEL_MAXCOUNT);
    printf("%20s %8s %8s %8s %12s %18s\n",
           "Name", "Channel", "Type", "Count", "Frequency", "Encoded Value");
    printf("--------------------------------------------------------------------------------\n");

    for (size_t i = 0; i < MONITOR_PRIVATE_VAR_NAME(monitor_registry_count); i++)
    {
        const monitor_var_info_t *entry = &MONITOR_PRIVATE_VAR_NAME(monitor_registry)[i];
        printf("%20s %8d 0x%06X %8d %12d 0x%016lX\n",
               entry->name_t, entry->channel_t, entry->type_index_t,
               entry->count_t, entry->freq_t, entry->encoded_value);
    }
    if (MONITOR_PRIVATE_VAR_NAME(monitor_registry_count) == MONITOR_CHANNEL_MAXCOUNT)
    {
        printf("WARNING: Registry is full!\n");
    }
}
