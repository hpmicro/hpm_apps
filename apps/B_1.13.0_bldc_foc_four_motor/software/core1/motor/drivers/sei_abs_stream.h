#ifndef SEI_ABS_STREAM_H
#define SEI_ABS_STREAM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SEI_ABS_FRAME_BYTES (6U)

/**
 * @brief SH60 ID0: CF, SF, ABS[3], CRC (X^8+1). DMA blocks are NOT frames.
 * Keep at most five pending bytes; examine every new six-byte window.
 * No state is shared between axes. A bad byte cannot permanently lock alignment.
 *        ;SH60 ID0 帧依次为 CF、SF、三字节绝对位置和 CRC；DMA 块不等于协议帧，各轴独立滑窗重新同步。
 */
typedef struct {
    uint8_t bytes[6];
    uint8_t count;
} sei_abs_stream_t;

static inline bool sei_abs_stream_feed_capture(sei_abs_stream_t *s, uint8_t byte,
                                       uint32_t *position, uint8_t *frame)
{
    s->bytes[s->count++] = byte;
    if (s->count < 6U) return false;
    uint8_t crc = 0U;
    for (uint32_t i = 0U; i < 5U; i++) crc ^= s->bytes[i];
    uint32_t p = (uint32_t)s->bytes[2] | ((uint32_t)s->bytes[3] << 8U) |
                 ((uint32_t)s->bytes[4] << 16U);
    if ((s->bytes[0] == 0x02U) && ((s->bytes[1] & 0xCFU) == 0U) &&
        (crc == s->bytes[5]) && (p < 131072UL)) {
        *position = p;
        if (frame != NULL) {
            for (uint32_t i = 0U; i < 6U; i++) frame[i] = s->bytes[i];
        }
        s->count = 0U; /* Never publish the same frame twice. ;同一有效帧只发布一次。 */
        return true;
    }
    for (uint32_t i = 0U; i < 5U; i++) s->bytes[i] = s->bytes[i + 1U];
    s->count = 5U;
    return false;
}

static inline bool sei_abs_stream_feed(sei_abs_stream_t *s, uint8_t byte,
                                       uint32_t *position)
{
    return sei_abs_stream_feed_capture(s, byte, position, NULL);
}

/**
 * @brief Run the actual parser on target before any commissioning PWM output.
 * Exercise every DMA boundary offset, bad CRC, lost byte and recovery.
 *        ;输出调试 PWM 前运行真实帧解析自检，覆盖 DMA 边界、CRC 损坏、丢字节和恢复。
 */
static inline bool sei_abs_stream_selftest(void)
{
    const uint8_t frame[7] = {2U, 0U, 0xC8U, 0xC0U, 0U, 0x0AU, 0U};
    /**
 * @brief The actual wire stream is six bytes, with no turnaround padding.
 * Verify continuous replies at every possible initial boundary offset;
 * retain the padded/corrupt/lost-byte recovery checks below as well.
 *        ;协议帧为六字节且无补齐字节；验证连续回复在任意边界偏移下均可恢复。
 */
    for (uint32_t offset = 0U; offset < SEI_ABS_FRAME_BYTES; offset++) {
        sei_abs_stream_t s = {0};
        uint32_t p = 0U, accepted = 0U;
        for (uint32_t i = 0U; i < offset; i++)
            if (sei_abs_stream_feed(&s, 0xFFU, &p)) return false;
        for (uint32_t reply = 0U; reply < 16U; reply++) {
            for (uint32_t i = 0U; i < SEI_ABS_FRAME_BYTES; i++) {
                uint8_t captured[6];
                if (sei_abs_stream_feed_capture(&s, frame[i], &p, captured)) {
                    if (p != 0xC0C8U) return false;
                    for (uint32_t j = 0U; j < 6U; j++)
                        if (captured[j] != frame[j]) return false;
                    accepted++;
                }
            }
        }
        if (accepted != 16U) return false;
    }
    for (uint32_t offset = 0U; offset < 7U; offset++) {
        sei_abs_stream_t s = {0};
        uint32_t p = 0U, accepted = 0U;
        for (uint32_t i = 0U; i < offset; i++)
            if (sei_abs_stream_feed(&s, 0xFFU, &p)) return false;
        for (uint32_t block = 0U; block < 3U; block++) {
            for (uint32_t i = 0U; i < 7U; i++) {
                if (sei_abs_stream_feed(&s, frame[i], &p)) {
                    if (p != 0xC0C8U) return false;
                    accepted++;
                }
            }
        }
        if (accepted != 3U) return false;
        for (uint32_t i = 0U; i < 7U; i++) {
            uint8_t x = (i == 5U) ? (uint8_t)(frame[i] ^ 1U) : frame[i];
            if (sei_abs_stream_feed(&s, x, &p)) return false;
        }
        for (uint32_t i = 0U; i < 7U; i++) {
            if (i == 3U) continue; /* One dropped data byte. ;丢失一个数据字节的恢复用例。 */
            if (sei_abs_stream_feed(&s, frame[i], &p)) return false;
        }
        accepted = 0U;
        for (uint32_t i = 0U; i < 7U; i++)
            if (sei_abs_stream_feed(&s, frame[i], &p)) accepted++;
        if ((accepted != 1U) || (p != 0xC0C8U)) return false;
    }
    return true;
}
#endif
