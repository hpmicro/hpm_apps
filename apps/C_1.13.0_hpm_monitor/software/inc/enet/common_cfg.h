#ifndef COMMON_CFG
#define COMMON_CFG

/* lwIP periodic timer interval in ms, used by the enet port's own sampling GPTMR
 * (enet_timer_create(LWIP_APP_TIMER_INTERVAL, sys_timer_callback)).
 * SDK default is 2000 ms, which is far too slow for ARP/TCP timeouts. */
#define LWIP_APP_TIMER_INTERVAL (1)

#endif
