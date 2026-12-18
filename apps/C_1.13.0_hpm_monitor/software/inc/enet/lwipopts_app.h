/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Application-level lwIP option overrides for HPM Monitor.
 * The defaults come from lwipopts.h in the port directory.
 */

#ifndef LWIPOPTS_APP_H
#define LWIPOPTS_APP_H

#define CHECKSUM_BY_HARDWARE 1
#define LWIP_SUPPORT_CUSTOM_PBUF 1

/* Keep the SDK default LWIP_MEM_SECTION (".fast_ram.non_init") - do not move
 * the lwIP heap/pools to cached memory. On SDK 1.12.x the ENET TX descriptor
 * points straight at the pbuf payload (ports/baremetal/single/ethernetif.c),
 * so that memory must stay non-cacheable or Ethernet bring-up fails. */

/* lwIP heap size. Has to be defined before the "#ifndef MEM_SIZE" in
 * lwipopts.h to take effect (port default is 5 KB). An Ethernet stream frame
 * at >=10 kHz is 4042 B, which costs 3 full-MSS pbufs (4800 B) with the
 * options below, so a 5 KB heap keeps returning ERR_MEM: the send pump stalls,
 * the sample buffer is never released and the sampling DMA is never re-armed,
 * which shows up as waveform breaks. Do not go below ~12 KB. */
#define MEM_SIZE                (20*1024)

#endif
