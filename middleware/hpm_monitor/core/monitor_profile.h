/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef __MONITOR_PROFILE_H
#define __MONITOR_PROFILE_H

#include <stdio.h>
#include <stdint.h>
#include "monitor_kconfig.h"

/*==============================================================================
 * V3 Protocol Version
 *============================================================================*/
#define MONITOR_PROFILE_VERSION (3)

/*==============================================================================
 * V3 Frame Magic Numbers
 *============================================================================*/
#define MONITOR_START_CMD (0x4850)
#define MONITOR_MAGIC_CMD (0x4D44)
#define MONITOR_END_CMD   (0xA55A)

/*==============================================================================
 * V3 Frame Offsets & Sizes
 *
 * V3 Frame Layout (optimized vs V2: FRM_LEN early, no EXTEND1/EXTEND2):
 *   offset 0:  START    (16bit) = 0x4850
 *   offset 2:  MAGIC    (16bit) = 0x4D44
 *   offset 4:  VER      (16bit) = 0x0003
 *   offset 6:  FRM_LEN  (16bit) = total frame length (START..END inclusive)
 *   offset 8:  CRC32    (32bit) = CRC from INDEX to END
 *   offset 12: INDEX    (16bit) = sequence number
 *   offset 14: CMD      (16bit) = command (MSB=1: host, MSB=0: device)
 *   offset 16: RESULT   (16bit) = result (MSB=1: ACK, MSB=0: notification)
 *   offset 18: TIMING   (32bit) = timestamp in us
 *   offset 22: PAYLOAD  (n bytes) = payload (len = FRM_LEN - 24)
 *   offset 22+n: END    (16bit) = 0xA55A
 *
 * Fixed header: 22 bytes. Minimum frame: 24 bytes (no payload).
 *============================================================================*/
#define MONITOR_V3_HEADER_SIZE      (22)
#define MONITOR_V3_CRC_OFFSET       (12)
#define MONITOR_V3_PAYLOAD_OFFSET   (22)
#define MONITOR_V3_MIN_FRAME_SIZE   (24)

#define MONITOR_PAYLOAD_MAXSIZE     (MONITOR_PROFILE_MAXSIZE - MONITOR_V3_HEADER_SIZE - 2)
#define MONITOR_PROFILE_MIN_SIZE    MONITOR_V3_HEADER_SIZE
#define MONITOR_PROFILE_CRC_OFFSET  MONITOR_V3_CRC_OFFSET

/* macro: frame total length = header(22) + payload_len + end(2) */
#define MONITOR_V3_FRAME_LEN(payload_len) ((payload_len) + MONITOR_V3_MIN_FRAME_SIZE)

/* Offset to data area in a report buffer (past V3 header + payload_hdr + 1 descriptor).
   = MONITOR_V3_PAYLOAD_OFFSET(22) + MONITOR_PAYLOAD_HDR_V3_SIZE(10) + DATA_DESC_V3_SIZE(8) = 40 */
#define MONITOR_PAYLOAD_DATA_OFFSET   40

#define MONITOR_CMD_HOST_MASK       (0x8000)
#define MONITOR_RESULT_ACK_MASK     (0x8000)

/* Channel marker: high 16 bits == 0xFFFF indicates channel mode */
#define MONITOR_PAYLOAD_CH_MASK              (0xFFFF0000)
#define MONITOR_PAYLOAD_CH_DATA(ch)          ((ch) & 0xFFFF)

/*==============================================================================
 * V3 Payload Structures
 *
 * Payload Header:   pkt_count(8) | flag(8) | dat_count(16) | freq(32) | rsvd(16)
 * Data Descriptor:  type(8) | mode(8) | data_len(16) | addr_or_ch(32)
 *
 * mode = 0x00 (DESC_MODE_ADDR):    addr_or_ch = 32-bit memory address
 *        Middleware reads/writes memory directly (ELF-based access).
 * mode = 0x01 (DESC_MODE_CHANNEL): addr_or_ch = channel ID (16-bit, right-aligned)
 *        Middleware dispatches to app-registered get/set callbacks.
 *============================================================================*/

#define DESC_MODE_ADDR    (0x00)
#define DESC_MODE_CHANNEL (0x01)

/* Payload flag values */
#define PAYLOAD_FLAG_PER_ITEM  (0x00)   /* GET/SET: data follows each descriptor inline  */
#define PAYLOAD_FLAG_BLOCK     (0x01)   /* NOTIFY/STREAM/BUFFER: data block after descs  */

/*==============================================================================
 * V3 payload header
 *============================================================================*/
typedef struct
{
    uint8_t  pkt_count;   /* number of data descriptors (1-255)              */
    uint8_t  flag;        /* 0=per-item (GET/SET), 1=block (sampling)        */
    uint16_t dat_count;   /* data point count per descriptor                 */
    uint32_t freq;        /* sampling frequency in Hz (0 for GET/SET)        */
    uint16_t rsvd;        /* reserved                                        */
} __attribute__((packed, aligned(1))) monitor_payload_v3_t;

#define MONITOR_PAYLOAD_HDR_V3_SIZE  (10)

/*==============================================================================
 * V3 data descriptor — supports both address mode and channel mode
 *============================================================================*/
typedef struct
{
    uint8_t  type;        /* data type (DATA_TYPE enum)                              */
    uint8_t  mode;        /* DESC_MODE_ADDR(0) or DESC_MODE_CHANNEL(1)               */
    uint16_t data_len;    /* single element size in bytes (derived from TYPE)        */
    uint32_t addr_or_ch;  /* memory address (mode=0) or channel ID (mode=1)          */
} __attribute__((packed, aligned(1))) data_desc_v3_t;

#define DATA_DESC_V3_SIZE  (8)

/*==============================================================================
 * Channel List Response (CMD_CHANNEL_LIST)
 *============================================================================*/
typedef struct
{
    uint8_t  name_len;    /* name length in bytes (no null terminator) */
    /* followed by inline:                                              */
    /*   char name[name_len];                                          */
    /*   uint16_t channel;                                             */
    /*   uint8_t  type;                                                */
    /*   uint16_t count;                                               */
    /*   uint32_t freq;                                                */
} __attribute__((packed, aligned(1))) ch_info_entry_v3_t;

#define CH_INFO_ENTRY_HDR_SIZE  (1)

/*==============================================================================
 * Device Info (CMD_GETINFO response)
 *============================================================================*/
typedef struct
{
    uint16_t vid;
    uint16_t pid;
    uint64_t monitor_version;
    uint32_t maxsize;        /* max protocol frame size */
    uint32_t memsize;        /* monitor internal memory pool size (bytes) */
    uint16_t maxcount;       /* max expressible sample points per frame (16-bit wire field) */
    uint16_t threshold;
    uint16_t ch_count;       /* number of registered channels */
    uint16_t rsvd;
} __attribute__((packed, aligned(1))) monitor_info_v3_t;

/*==============================================================================
 * Channel GET/SET Callback Types (V3 new — for DESC_MODE_CHANNEL entries)
 *
 * These callbacks are invoked by the middleware when the host sends GET/SET
 * commands targeting a CHANNEL-mode descriptor. The upper-layer application
 * registers callbacks that know how to read/write the actual data associated
 * with each channel ID.
 *============================================================================*/

/**
 * @brief GET callback: host requests current value of a channel.
 * @param channel   channel ID (0-65535)
 * @param type      data type (DATA_TYPE enum)
 * @param data      output buffer — app writes current value here
 * @param data_len  max bytes available in data (derived from TYPE)
 * @return RESULT_SUCCESS on success, error code otherwise
 */
typedef uint16_t (*monitor_channel_get_cb_t)(uint16_t channel, uint8_t type,
                                              uint8_t *data, uint16_t data_len);

/**
 * @brief SET callback: host requests to write a value to a channel.
 * @param channel   channel ID (0-65535)
 * @param type      data type (DATA_TYPE enum)
 * @param data      input data — the value to write
 * @param data_len  size of input data in bytes
 * @return RESULT_SUCCESS on success, error code otherwise
 */
typedef uint16_t (*monitor_channel_set_cb_t)(uint16_t channel, uint8_t type,
                                              const uint8_t *data, uint16_t data_len);

/*==============================================================================
 * Enums
 *============================================================================*/

typedef enum
{
    CMD_INVALID      = 0x0000,
    CMD_CONNECT      = 0x0001,
    CMD_GETINFO      = 0x0002,
    CMD_CHANNEL_LIST = 0x0003,   /* V3 new: query registered channels */
    CMD_AUTH_CHALLENGE = 0x0004, /* device authentication: host -> device */
    CMD_AUTH_RESPONSE  = 0x0005, /* device authentication: device -> host */

    CMD_GETVALUE     = 0x00A0,
    CMD_SETVALUE     = 0x00A1,

    CMD_NOTIFY       = 0x0A00,
    CMD_STREAM       = 0x0B00,
    CMD_BUFFER       = 0x0C00,
    CMD_TRIGGER      = 0x0D00,
} DEVICE_CMD;

typedef enum
{
    TYPE_BOOL   = 0x00,
    TYPE_UINT8  = 0x01,
    TYPE_INT8   = 0x02,
    TYPE_UINT16 = 0x03,
    TYPE_INT16  = 0x04,
    TYPE_UINT32 = 0x05,
    TYPE_INT32  = 0x06,
    TYPE_UINT64 = 0x07,
    TYPE_INT64  = 0x08,
    TYPE_FLOAT  = 0x09,
    TYPE_DOUBLE = 0x0A,
    TYPE_UNKNOWN = 0xA0,
} DATA_TYPE;

typedef enum
{
    RESULT_BAD              = 0x0001,
    RESULT_HEAD_ERR         = 0x0002,
    RESULT_VER_ERR          = 0x0003,
    RESULT_CRC_ERR          = 0x0004,
    RESULT_PAYLOAD_ERR      = 0x0005,
    RESULT_GET_ERR          = 0x0006,
    RESULT_SET_ERR          = 0x0007,
    RESULT_DATA_LEN_ERR     = 0x0008,
    RESULT_DATA_TYPE_ERR    = 0x0009,
    RESULT_PROFILE_OVERFLOW = 0x000A,
    RESULT_PRFILE_OVERFLOW  = RESULT_PROFILE_OVERFLOW, /* compatibility alias */
    RESULT_CMD_ERR          = 0x000B,
    RESULT_CONFIG_ERR       = 0x000C,
    RESULT_RUNNING_ERR      = 0x000D,
    RESULT_AUTH_ERR         = 0x000E,

    RESULT_SUCCESS          = 0x00FF,
    RESULT_ON               = 0x02FF,
    RESULT_OFF              = 0x01FF,
    RESULT_LOSS             = 0x0FFF,
} MONITOR_RESULT;

typedef enum
{
    TRIGGER_MODE_EDGE_BOTH    = 0,
    TRIGGER_MODE_EDGE_RISING  = 1,
    TRIGGER_MODE_EDGE_FALLING = 2,
    TRIGGER_MODE_LEVEL_LOW    = 3,
    TRIGGER_MODE_LEVEL_HIGH   = 4,
} TRIGGER_MODE;

typedef enum
{
    TRIGGER_EXPR_AND = 0,
    TRIGGER_EXPR_OR  = 1,
} TRIGGER_EXPR;

/*==============================================================================
 * Special constants (preserved for ELF tooling compatibility)
 *============================================================================*/
extern const uint32_t d7d75a2a6eebafc3d2ec0a0be089e05322057c4c308d648b374b362ea7eff5fa;
extern const uint64_t be8443a5d67825271edb6f6bee202d6125a38e6aa8f2acbd54652d113af8793b;

/*==============================================================================
 * Function Declarations
 *============================================================================*/

/* --- Channel GET/SET callback registration (V3 new) --- */
void monitor_channel_register_get_cb(monitor_channel_get_cb_t callback);
void monitor_channel_register_set_cb(monitor_channel_set_cb_t callback);

/* --- Per-channel handler registration (V3) ---
 * Registers custom get/set handlers for a single channel ID. Takes
 * precedence over the automatic memory access of registry entries, so
 * channels with side effects (e.g. monitor_bode / monitor_pulse) keep
 * their behavior while plain variables need no app callbacks at all. */
void monitor_channel_register_handler(uint16_t channel,
                                      monitor_channel_get_cb_t get_cb,
                                      monitor_channel_set_cb_t set_cb);

/* --- Direct memory GET/SET (ELF-based, preserved from V2) --- */
uint16_t monitor_get_value(uint8_t type, uint32_t addr, uint8_t *data);
uint16_t monitor_set_value(uint8_t type, uint32_t addr, uint8_t *data);

/* --- V3 frame accessors --- */
uint16_t monitor_profile_get_frm_len(uint8_t *data);
void     monitor_profile_set_frm_len(uint8_t *data, uint16_t frm_len);

uint32_t monitor_profile_crc32(uint8_t *data);
void     monitor_profile_set_crc32(uint8_t *data, uint32_t crc32);

uint16_t monitor_profile_get_index(uint8_t *data);
void     monitor_profile_set_index(uint8_t *data, uint16_t index);

uint16_t monitor_profile_get_cmd(uint8_t *data);
void     monitor_profile_set_cmd(uint8_t *data, uint16_t cmd);

uint16_t monitor_profile_get_result(uint8_t *data);
void     monitor_profile_set_result(uint8_t *data, uint16_t result);

uint32_t monitor_profile_get_timing(uint8_t *data);
void     monitor_profile_set_timing(uint8_t *data, uint32_t tick_us);

uint32_t monitor_profile_get_payload_len(uint8_t *data);
monitor_payload_v3_t *monitor_profile_get_payload(uint8_t *data);

/* --- V3 header / footer helpers --- */
void     monitor_profile_set_header(uint8_t *data);
void     monitor_profile_set_end(uint8_t *data);

/* --- Command processing --- */
uint16_t monitor_profile_payload_process(uint16_t cmd, uint8_t *data, uint32_t length);
uint16_t monitor_profile_info_process(uint8_t *data);
uint16_t monitor_profile_channel_list_process(uint8_t *data);
uint16_t monitor_profile_cmd_process(uint16_t cmd, uint16_t parse_result, uint8_t *data, uint32_t length);

/* --- Frame parsing --- */
uint16_t monitor_profile_parse(uint8_t *data, uint32_t length, uint32_t *drop_offset, uint32_t *expect_length);

/* --- Type helpers --- */
int      monitor_type_convert_byte(DATA_TYPE type);
uint16_t monitor_desc_validate(const data_desc_v3_t *desc);
bool     payload_is_channel_type(uint32_t value);

/* --- Channel registry --- */
const monitor_var_info_t *monitor_ch_info_find_by_name(const char *name);
const monitor_var_info_t *monitor_ch_info_find_by_channel(uint16_t channel);
uint32_t monitor_ch_info_get_registry_count(void);
void     monitor_ch_info_print_registry(void);

#endif /* __MONITOR_PROFILE_H */
