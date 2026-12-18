/*
 * Copyright (c) 2022-2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * monitor_lobs: observe GPIO pin states (DI/DO/OE) of a selected signal group.
 *
 * Form-A (real-time level): the host selects a GPIO group (PA..PZ, matching the
 * LOBS signal-group enumeration) and reads a 32-bit bitmap of DI / DO / OE
 * levels for that group. Level readout is performed synchronously in the GET
 * callback by reading the GPIO controller registers.
 *
 * Form-B (triggered trace): drives the LOBS peripheral itself to capture a
 * window of "pre-trigger + post-trigger" samples into an .ahb_sram buffer, then
 * serves the captured 128-bit samples (16 bytes each) back to the host through
 * chunked bulk reads. Trigger configuration is split into plain scalar SET
 * channels (port / pin / golden level / lengths / sample rate) followed by a
 * START control channel, mirroring the official LOBS driver sample
 * (samples/drivers/lobs: state0 signal trigger -> state1 counter finish).
 *
 * Form-A channel layout (base 252, after monitor_pulse 224..237 / monitor_bode 240..251):
 *   MONITOR_LOBS_CH_GROUP (uint8,  SET/GET): select signal group (0=PA .. 10=PZ)
 *                                            The accepted range is the set of
 *                                            groups that exist on the part:
 *                                            HPM6E00 0..10, HPM5E00 0..9,
 *                                            HPM6P00 0=PA..3=PD and 8=PX..9=PY
 *                                            (writes outside that set are
 *                                            rejected with RESULT_PAYLOAD_ERR).
 *   MONITOR_LOBS_CH_DI    (uint32, GET):     DI bitmap, bit n = pin n
 *   MONITOR_LOBS_CH_DO    (uint32, GET):     DO bitmap, bit n = pin n
 *   MONITOR_LOBS_CH_OE    (uint32, GET):     OE bitmap, bit n = pin n
 *
 * Form-B channel layout (base 256):
 *   MONITOR_LOBS_CH_TRIG_GROUP   (uint8,  SET): trigger/sample port
 *   MONITOR_LOBS_CH_TRIG_PIN     (uint8,  SET): trigger pin 0..31
 *   MONITOR_LOBS_CH_TRIG_SIGNAL  (uint8,  SET): trigger signal 0=DI/1=DO/2=OE
 *   MONITOR_LOBS_CH_TRIG_MODE    (uint8,  SET): trigger mode, see
 *                                               MONITOR_LOBS_TRIG_MODE_*
 *   MONITOR_LOBS_CH_TRACE_LEN    (uint32, SET): total sample count (<= TRACE_CNT_MAX)
 *   MONITOR_LOBS_CH_PRETRIG_LEN  (uint32, SET): pre-trigger sample count
 *   MONITOR_LOBS_CH_SAMPLE_RATE  (uint8,  SET): LOBS sample rate (1-per-N)
 *   MONITOR_LOBS_CH_TRACE_CTRL   (uint8,  SET): 1=start capture, 0=stop/reset
 *   MONITOR_LOBS_CH_TRACE_STAT   (uint8,  GET): 0=idle, 1=running, 2=done, 3=error
 *   MONITOR_LOBS_CH_TRACE_BLK    (uint16, SET): set read block index (bulk read)
 *   MONITOR_LOBS_CH_TRACE_DATA   (uint64, GET): bulk read: returns entry data
 *                                               sequentially (read cursor)
 *
 * Edge trigger is implemented with two detection states chained in front of a
 * counter-finish state:
 *   - level high : state0 golden=1 -> state1 counter
 *   - level low  : state0 golden=0 -> state1 counter
 *   - rising     : state0 golden=0 -> state1 golden=1 -> state2 counter
 *   - falling    : state0 golden=1 -> state1 golden=0 -> state2 counter
 */

#ifndef __MONITOR_LOBS_H
#define __MONITOR_LOBS_H

#include <stdbool.h>
#include <stdint.h>
#include "monitor_profile.h"

#ifdef __cplusplus
extern "C" {
#endif

/*==============================================================================
 * Channel allocation
 *============================================================================*/
#ifndef MONITOR_LOBS_BASE_CHANNEL
#define MONITOR_LOBS_BASE_CHANNEL              (252U)
#endif

#define MONITOR_LOBS_CH_GROUP                  (MONITOR_LOBS_BASE_CHANNEL + 0U)  /* uint8,  set/get */
#define MONITOR_LOBS_CH_DI                     (MONITOR_LOBS_BASE_CHANNEL + 1U)  /* uint32, get */
#define MONITOR_LOBS_CH_DO                     (MONITOR_LOBS_BASE_CHANNEL + 2U)  /* uint32, get */
#define MONITOR_LOBS_CH_OE                     (MONITOR_LOBS_BASE_CHANNEL + 3U)  /* uint32, get */

/*==============================================================================
 * Form-B channel allocation (triggered trace capture)
 *============================================================================*/
#ifndef MONITOR_LOBS_TRACE_BASE_CHANNEL
#define MONITOR_LOBS_TRACE_BASE_CHANNEL        (256U)
#endif

#define MONITOR_LOBS_CH_TRIG_GROUP             (MONITOR_LOBS_TRACE_BASE_CHANNEL + 0U)  /* uint8,  set */
#define MONITOR_LOBS_CH_TRIG_PIN               (MONITOR_LOBS_TRACE_BASE_CHANNEL + 1U)  /* uint8,  set */
#define MONITOR_LOBS_CH_TRIG_SIGNAL            (MONITOR_LOBS_TRACE_BASE_CHANNEL + 21U) /* uint8,  set/get: 0=DI,1=DO,2=OE */
#define MONITOR_LOBS_CH_TRIG_MODE              (MONITOR_LOBS_TRACE_BASE_CHANNEL + 2U)  /* uint8,  set */
#define MONITOR_LOBS_CH_TRACE_LEN              (MONITOR_LOBS_TRACE_BASE_CHANNEL + 3U)  /* uint32, set */
#define MONITOR_LOBS_CH_PRETRIG_LEN            (MONITOR_LOBS_TRACE_BASE_CHANNEL + 4U)  /* uint32, set */
#define MONITOR_LOBS_CH_SAMPLE_RATE            (MONITOR_LOBS_TRACE_BASE_CHANNEL + 5U)  /* uint8,  set */
#define MONITOR_LOBS_CH_TRACE_CTRL             (MONITOR_LOBS_TRACE_BASE_CHANNEL + 6U)  /* uint8,  set */
#define MONITOR_LOBS_CH_TRACE_STAT             (MONITOR_LOBS_TRACE_BASE_CHANNEL + 7U)  /* uint8,  get */
#define MONITOR_LOBS_CH_TRACE_BLK              (MONITOR_LOBS_TRACE_BASE_CHANNEL + 8U)  /* uint16, set */
#define MONITOR_LOBS_CH_TRACE_DATA             (MONITOR_LOBS_TRACE_BASE_CHANNEL + 9U)  /* uint64, get */
#define MONITOR_LOBS_CH_TRACE_FINAL_ADDR       (MONITOR_LOBS_TRACE_BASE_CHANNEL + 10U) /* uint32, get */
#define MONITOR_LOBS_CH_TRACE_TRIG_ADDR1       (MONITOR_LOBS_TRACE_BASE_CHANNEL + 11U) /* uint32, get */
#define MONITOR_LOBS_CH_TRACE_TRIG_ADDR2       (MONITOR_LOBS_TRACE_BASE_CHANNEL + 12U) /* uint32, get */
#define MONITOR_LOBS_CH_TRACE_TRIG_ADDR3       (MONITOR_LOBS_TRACE_BASE_CHANNEL + 13U) /* uint32, get */
#define MONITOR_LOBS_CH_TRACE_TRIG_ADDR4       (MONITOR_LOBS_TRACE_BASE_CHANNEL + 14U) /* uint32, get */

/*==============================================================================
 * Form-C channel allocation (free-run / scrolling capture)
 *
 * The LOBS peripheral is configured to sample continuously (no trigger state
 * machine), writing into the same .ahb_sram trace buffer in a circular fashion.
 * Each host frame locks the "current write pointer" (FINALADDR) as the window
 * end, then streams back the last WINDOW samples before it.
 *============================================================================*/
#define MONITOR_LOBS_CH_SCROLL_CTRL            (MONITOR_LOBS_TRACE_BASE_CHANNEL + 15U) /* uint8,  set */
#define MONITOR_LOBS_CH_SCROLL_STAT            (MONITOR_LOBS_TRACE_BASE_CHANNEL + 16U) /* uint8,  get */
#define MONITOR_LOBS_CH_SCROLL_WINDOW          (MONITOR_LOBS_TRACE_BASE_CHANNEL + 17U) /* uint16, set/get */
#define MONITOR_LOBS_CH_SCROLL_BLK             (MONITOR_LOBS_TRACE_BASE_CHANNEL + 18U) /* uint16, set */
#define MONITOR_LOBS_CH_SCROLL_DATA            (MONITOR_LOBS_TRACE_BASE_CHANNEL + 19U) /* uint64, get */
#define MONITOR_LOBS_CH_SCROLL_FINAL_ADDR      (MONITOR_LOBS_TRACE_BASE_CHANNEL + 20U) /* uint32, get */

/*==============================================================================
 * Form-D channel allocation (two-group sampling, STREAMCTRL.SEL=1)
 *
 * In two-group mode the sampled signals come from TWO signal groups, each
 * contributing up to 4 bits (8 bits total). Every sampled bit is selected by a
 * "bit number" inside the 96-bit group sample: bit = pin*3 + {0:DO,1:OE,2:DI}
 * (see LOBS_PIN_DO/OE/DI in hpm_lobs_drv.h). The host converts (group,pin,
 * signal) into these bit numbers. The trigger signal stays independent and is
 * configured via the existing Form-B trigger channels.
 *============================================================================*/
#ifndef MONITOR_LOBS_TWOGROUP_BASE_CHANNEL
#define MONITOR_LOBS_TWOGROUP_BASE_CHANNEL     (278U)
#endif

#define MONITOR_LOBS_CH_SMP_MODE               (MONITOR_LOBS_TWOGROUP_BASE_CHANNEL + 0U)  /* uint8, set: 0=single group, 1=two group */
#define MONITOR_LOBS_CH_SMP_GRP1               (MONITOR_LOBS_TWOGROUP_BASE_CHANNEL + 1U)  /* uint8, set: sample group 1 */
#define MONITOR_LOBS_CH_SMP_GRP2               (MONITOR_LOBS_TWOGROUP_BASE_CHANNEL + 2U)  /* uint8, set: sample group 2 */
#define MONITOR_LOBS_CH_SMP_BIT1_0             (MONITOR_LOBS_TWOGROUP_BASE_CHANNEL + 3U)  /* uint8, set: group1 bit0 (0..95) */
#define MONITOR_LOBS_CH_SMP_BIT1_1             (MONITOR_LOBS_TWOGROUP_BASE_CHANNEL + 4U)  /* uint8, set: group1 bit1 */
#define MONITOR_LOBS_CH_SMP_BIT1_2             (MONITOR_LOBS_TWOGROUP_BASE_CHANNEL + 5U)  /* uint8, set: group1 bit2 */
#define MONITOR_LOBS_CH_SMP_BIT1_3             (MONITOR_LOBS_TWOGROUP_BASE_CHANNEL + 6U)  /* uint8, set: group1 bit3 */
#define MONITOR_LOBS_CH_SMP_BIT2_0             (MONITOR_LOBS_TWOGROUP_BASE_CHANNEL + 7U)  /* uint8, set: group2 bit0 */
#define MONITOR_LOBS_CH_SMP_BIT2_1             (MONITOR_LOBS_TWOGROUP_BASE_CHANNEL + 8U)  /* uint8, set: group2 bit1 */
#define MONITOR_LOBS_CH_SMP_BIT2_2             (MONITOR_LOBS_TWOGROUP_BASE_CHANNEL + 9U)  /* uint8, set: group2 bit2 */
#define MONITOR_LOBS_CH_SMP_BIT2_3             (MONITOR_LOBS_TWOGROUP_BASE_CHANNEL + 10U) /* uint8, set: group2 bit3 */

#define MONITOR_LOBS_CHANNEL_MAX               MONITOR_LOBS_CH_SMP_BIT2_3

/* Trigger modes */
typedef enum {
    MONITOR_LOBS_TRIG_MODE_LOW = 0,   /* level trigger: match DI == 0 */
    MONITOR_LOBS_TRIG_MODE_HIGH,      /* level trigger: match DI == 1 */
    MONITOR_LOBS_TRIG_MODE_RISING,    /* edge trigger: detect 0 -> 1 */
    MONITOR_LOBS_TRIG_MODE_FALLING,   /* edge trigger: detect 1 -> 0 */
} monitor_lobs_trig_mode_t;

/* Trigger signal selection (which bitmap of the 96-bit group sample is
 * compared against the golden value: pin*3 + {0:DO, 1:OE, 2:DI}) */
typedef enum {
    MONITOR_LOBS_TRIG_SIGNAL_DI = 0,  /* trigger on DI */
    MONITOR_LOBS_TRIG_SIGNAL_DO,      /* trigger on DO */
    MONITOR_LOBS_TRIG_SIGNAL_OE,      /* trigger on OE */
} monitor_lobs_trig_signal_t;

/*==============================================================================
 * Form-B capture parameters
 *============================================================================*/
#ifndef MONITOR_LOBS_TRACE_CNT_MAX
#define MONITOR_LOBS_TRACE_CNT_MAX             (1024U)   /* max captured samples (16 bytes each) */
#endif

#ifndef MONITOR_LOBS_TRACE_BLOCK_ENTRIES
#define MONITOR_LOBS_TRACE_BLOCK_ENTRIES       (64U)     /* samples per bulk-read block */
#endif

typedef enum {
    MONITOR_LOBS_TRACE_STATUS_IDLE = 0,
    MONITOR_LOBS_TRACE_STATUS_RUNNING,
    MONITOR_LOBS_TRACE_STATUS_DONE,
    MONITOR_LOBS_TRACE_STATUS_ERROR,
} monitor_lobs_trace_status_t;

/*==============================================================================
 * Form-C (scroll) parameters
 *============================================================================*/
#ifndef MONITOR_LOBS_SCROLL_WINDOW_DEFAULT
#define MONITOR_LOBS_SCROLL_WINDOW_DEFAULT    (512U)    /* samples per host frame */
#endif

typedef enum {
    MONITOR_LOBS_SCROLL_STATUS_IDLE = 0,
    MONITOR_LOBS_SCROLL_STATUS_RUNNING,
} monitor_lobs_scroll_status_t;

/*==============================================================================
 * Signal groups (mirrors LOBS signal group enumeration: PA..PZ)
 *============================================================================*/
typedef enum {
    MONITOR_LOBS_GROUP_PA = 0,
    MONITOR_LOBS_GROUP_PB,
    MONITOR_LOBS_GROUP_PC,
    MONITOR_LOBS_GROUP_PD,
    MONITOR_LOBS_GROUP_PE,
    MONITOR_LOBS_GROUP_PF,
    MONITOR_LOBS_GROUP_PV,
    MONITOR_LOBS_GROUP_PW,
    MONITOR_LOBS_GROUP_PX,
    MONITOR_LOBS_GROUP_PY,
    MONITOR_LOBS_GROUP_PZ,
    MONITOR_LOBS_GROUP_MAX,
} monitor_lobs_group_t;

/*==============================================================================
 * Public API
 *============================================================================*/
void monitor_lobs_init(void);
bool monitor_lobs_is_channel(uint16_t channel);
uint16_t monitor_lobs_channel_get(uint16_t channel, uint8_t type,
                                  uint8_t *data, uint16_t data_len);
uint16_t monitor_lobs_channel_set(uint16_t channel, uint8_t type,
                                  const uint8_t *data, uint16_t data_len);

#ifdef __cplusplus
}
#endif

#endif /* __MONITOR_LOBS_H */
