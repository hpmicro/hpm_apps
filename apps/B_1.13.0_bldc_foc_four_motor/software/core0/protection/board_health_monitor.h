#ifndef BOARD_HEALTH_MONITOR_H
#define BOARD_HEALTH_MONITOR_H

/**
 * @brief Initialize DC-bus voltage and board-temperature monitoring.
 *        ;初始化母线电压与板级温度监测。
 */
void board_health_monitor_init(void);

/**
 * @brief Convert and qualify sampled board health values.
 *        ;换算并确认已采集的板级健康数据。
 */
void board_health_monitor_service(void);

#endif /* BOARD_HEALTH_MONITOR_H */
