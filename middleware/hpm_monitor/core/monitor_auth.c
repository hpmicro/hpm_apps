/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <string.h>

#include "monitor_auth.h"
#include "monitor_profile.h"
#include "hpm_auth.h"

/* AUTH_CHALLENGE data: ver(1) | alg(1) | keyId(2 LE) | nonce(32) */
#define MONITOR_AUTH_CHALLENGE_DATA_LEN  (4 + HPM_AUTH_NONCE_LEN)
/* AUTH_RESPONSE data: ver(1) | keyId(2 LE) | rsvd(1) | uid(16) | tag(32) */
#define MONITOR_AUTH_RESPONSE_DATA_LEN   (4 + HPM_AUTH_UID_LEN + HPM_AUTH_TAG_LEN)

#define MONITOR_AUTH_PAYLOAD_LEN(data_len) \
    (MONITOR_PAYLOAD_HDR_V3_SIZE + DATA_DESC_V3_SIZE + (data_len))

#define MONITOR_AUTH_CHALLENGE_FRAME_LEN \
    MONITOR_V3_FRAME_LEN(MONITOR_AUTH_PAYLOAD_LEN(MONITOR_AUTH_CHALLENGE_DATA_LEN))
#define MONITOR_AUTH_RESPONSE_FRAME_LEN \
    MONITOR_V3_FRAME_LEN(MONITOR_AUTH_PAYLOAD_LEN(MONITOR_AUTH_RESPONSE_DATA_LEN))

/**
 * UID used in the HMAC transcript. Zeroes are fine: the host does not
 * validate it, it only binds the tag to the value the device reports.
 * Override this function if you want to bind it to the real chip UID.
 */
__attribute__((weak)) void monitor_auth_get_uid(uint8_t uid[HPM_AUTH_UID_LEN])
{
    memset(uid, 0, HPM_AUTH_UID_LEN);
}

uint16_t monitor_auth_process(uint8_t *data, uint32_t length)
{
    monitor_payload_v3_t *payload;
    data_desc_v3_t *desc;
    const uint8_t *challenge;
    uint8_t uid[HPM_AUTH_UID_LEN];
    uint8_t response_data[MONITOR_AUTH_RESPONSE_DATA_LEN];
    uint16_t key_id;
    uint16_t frm_len;

    (void)length;

    if (data == NULL)
        return RESULT_BAD;

    frm_len = monitor_profile_get_frm_len(data);
    if (frm_len < MONITOR_AUTH_CHALLENGE_FRAME_LEN)
        return RESULT_DATA_LEN_ERR;

    payload = (monitor_payload_v3_t *)(data + MONITOR_V3_PAYLOAD_OFFSET);
    if ((payload->pkt_count != 1) || (payload->flag != PAYLOAD_FLAG_PER_ITEM))
        return RESULT_PAYLOAD_ERR;

    desc = (data_desc_v3_t *)(payload + 1);
    if (desc->data_len < MONITOR_AUTH_CHALLENGE_DATA_LEN)
        return RESULT_DATA_LEN_ERR;

    challenge = (const uint8_t *)(desc + 1);
    if ((challenge[0] != HPM_AUTH_VERSION) || (challenge[1] != HPM_AUTH_ALG_HMAC_SHA256))
        return RESULT_VER_ERR;

    key_id = (uint16_t)(challenge[2] | ((uint16_t)challenge[3] << 8));
    if (key_id != (uint16_t)hpm_auth_key_id())
        return RESULT_CONFIG_ERR;

    monitor_auth_get_uid(uid);

    if (hpm_auth_build_response(&challenge[4], uid, response_data) != 0)
        return RESULT_BAD;

    /* Rewrite the payload in place as a per-item response. */
    payload->pkt_count = 1;
    payload->flag = PAYLOAD_FLAG_PER_ITEM;
    payload->dat_count = 0;
    payload->freq = 0;
    payload->rsvd = 0;

    desc->type = TYPE_UINT8;
    desc->mode = DESC_MODE_ADDR;
    desc->data_len = MONITOR_AUTH_RESPONSE_DATA_LEN;
    desc->addr_or_ch = 0;

    memcpy((uint8_t *)(desc + 1), response_data, sizeof(response_data));

    monitor_profile_set_frm_len(data, MONITOR_AUTH_RESPONSE_FRAME_LEN);
    return RESULT_SUCCESS;
}
