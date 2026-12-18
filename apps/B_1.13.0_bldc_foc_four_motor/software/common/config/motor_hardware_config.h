#ifndef MOTOR_HARDWARE_CONFIG_H
#define MOTOR_HARDWARE_CONFIG_H

#include "motor_control_config.h"

/**
 * @brief Board wiring/resource allocation. Keep pads, alternate functions, peripheral
 * instance/clock/IRQ and DMA requests consistent when adapting hardware.
 * Motor COUNT is a separate logical configuration in motor_control_config.h.
 *        ;板级引脚和资源分配；移植时成组修改引脚、复用、外设、时钟、中断及 DMA 请求，有效轴数由独立配置管理。
 */

#ifndef BLDC_FOC_RS485_M0_SEI_CHANNEL
#define BLDC_FOC_RS485_M0_SEI_CHANNEL (0U)
#endif
#ifndef BLDC_FOC_RS485_M1_SEI_CHANNEL
#define BLDC_FOC_RS485_M1_SEI_CHANNEL (1U)
#endif
#ifndef BLDC_FOC_RS485_M2_SEI_CHANNEL
#define BLDC_FOC_RS485_M2_SEI_CHANNEL (2U)
#endif
#ifndef BLDC_FOC_RS485_M3_SEI_CHANNEL
#define BLDC_FOC_RS485_M3_SEI_CHANNEL (3U)
#endif

/**
 * @brief Reject duplicate physical encoder channels among enabled logical axes.
 *        ;拒绝启用逻辑轴共用同一编码器物理通道，未启用轴不参与重复检查。
 */
#if (MOTOR_AXIS_COUNT > 1U) && (BLDC_FOC_RS485_M0_SEI_CHANNEL == BLDC_FOC_RS485_M1_SEI_CHANNEL)
#error "Enabled RS485 axes M0/M1 must use distinct channels"
#endif
#if (MOTOR_AXIS_COUNT > 2U) && ((BLDC_FOC_RS485_M2_SEI_CHANNEL == BLDC_FOC_RS485_M0_SEI_CHANNEL) || (BLDC_FOC_RS485_M2_SEI_CHANNEL == BLDC_FOC_RS485_M1_SEI_CHANNEL))
#error "Enabled RS485 axis M2 must use a distinct channel"
#endif
#if (MOTOR_AXIS_COUNT > 3U) && ((BLDC_FOC_RS485_M3_SEI_CHANNEL == BLDC_FOC_RS485_M0_SEI_CHANNEL) || (BLDC_FOC_RS485_M3_SEI_CHANNEL == BLDC_FOC_RS485_M1_SEI_CHANNEL) || (BLDC_FOC_RS485_M3_SEI_CHANNEL == BLDC_FOC_RS485_M2_SEI_CHANNEL))
#error "Enabled RS485 axis M3 must use a distinct channel"
#endif

#define UART_MOTOR0_BASE                             HPM_UART1
#define UART_MOTOR1_BASE                             HPM_UART3
#define UART_MOTOR2_BASE                             HPM_UART15
#define UART_MOTOR3_BASE                             HPM_UART13
#define UART_MOTOR0_CLK                              clock_uart1
#define UART_MOTOR1_CLK                              clock_uart3
#define UART_MOTOR2_CLK                              clock_uart15
#define UART_MOTOR3_CLK                              clock_uart13
#define UART_MOTOR0_IRQ                              IRQn_UART1
#define UART_MOTOR1_IRQ                              IRQn_UART3
#define UART_MOTOR2_IRQ                              IRQn_UART15
#define UART_MOTOR3_IRQ                              IRQn_UART13
#define SEI_DMA_CONTROLLER                           HPM_XDMA
#define SEI_DMA_DMAMUX                               HPM_DMAMUX
#define SEI_TIMER_DMA_CONTROLLER                     HPM_HDMA
#define SEI_DMA_CH_MOTOR0                            (24U)
#define SEI_DMA_CH_MOTOR1                            (25U)
#define SEI_DMA_CH_MOTOR2                            (26U)
#define SEI_DMA_CH_MOTOR3                            (27U)
#define SEI_DMA_TX_CH_MOTOR0                         (20U)
#define SEI_DMA_TX_CH_MOTOR1                         (21U)
#define SEI_DMA_TX_CH_MOTOR2                         (22U)
#define SEI_DMA_TX_CH_MOTOR3                         (23U)
#define SEI_DMA_DE_HIGH_CH_C                         (16U)
#define SEI_DMA_DE_HIGH_CH_D                         (17U)
#define SEI_DMA_DE_LOW_CH_C                          (18U)
#define SEI_DMA_DE_LOW_CH_D                          (19U)
#define SEI_CHAIN_TIMER                              HPM_GPTMR2
#define SEI_CHAIN_TIMER_CLK                          clock_gptmr2
#define SEI_CHAIN_TIMER_DE_HIGH_CH                   (1U)
#define SEI_CHAIN_TIMER_TX_CH                        (2U)
#define SEI_CHAIN_TIMER_DE_LOW_CH                    (3U)
#define MOTOR0_RS485_RX_DMA_REQUEST                  HPM_DMA_SRC_UART1_RX
#define MOTOR0_RS485_DE_PAD                          IOC_PAD_PC05
#define MOTOR0_RS485_RX_PAD                          IOC_PAD_PC06
#define MOTOR0_RS485_TX_PAD                          IOC_PAD_PC07
#define MOTOR0_RS485_DE_GPIO_MUX                     IOC_PC05_FUNC_CTL_GPIO_C_05
#define MOTOR0_RS485_DE_UART_MUX                     IOC_PC05_FUNC_CTL_UART1_DE
#define MOTOR0_RS485_RX_MUX                          IOC_PC06_FUNC_CTL_UART1_RXD
#define MOTOR0_RS485_TX_MUX                          IOC_PC07_FUNC_CTL_UART1_TXD
#define MOTOR0_RS485_DE_GPIO_PORT                    GPIO_DO_GPIOC
#define MOTOR0_RS485_DE_GPIO_PIN                     (5U)
#define MOTOR1_RS485_RX_DMA_REQUEST                  HPM_DMA_SRC_UART3_RX
#define MOTOR1_RS485_DE_PAD                          IOC_PAD_PC13
#define MOTOR1_RS485_RX_PAD                          IOC_PAD_PC14
#define MOTOR1_RS485_TX_PAD                          IOC_PAD_PC15
#define MOTOR1_RS485_DE_GPIO_MUX                     IOC_PC13_FUNC_CTL_GPIO_C_13
#define MOTOR1_RS485_DE_UART_MUX                     IOC_PC13_FUNC_CTL_UART3_DE
#define MOTOR1_RS485_RX_MUX                          IOC_PC14_FUNC_CTL_UART3_RXD
#define MOTOR1_RS485_TX_MUX                          IOC_PC15_FUNC_CTL_UART3_TXD
#define MOTOR1_RS485_DE_GPIO_PORT                    GPIO_DO_GPIOC
#define MOTOR1_RS485_DE_GPIO_PIN                     (13U)
#define MOTOR2_RS485_RX_DMA_REQUEST                  HPM_DMA_SRC_UART15_RX
#define MOTOR2_RS485_DE_PAD                          IOC_PAD_PD29
#define MOTOR2_RS485_RX_PAD                          IOC_PAD_PD30
#define MOTOR2_RS485_TX_PAD                          IOC_PAD_PD31
#define MOTOR2_RS485_DE_GPIO_MUX                     IOC_PD29_FUNC_CTL_GPIO_D_29
#define MOTOR2_RS485_DE_UART_MUX                     IOC_PD29_FUNC_CTL_UART15_DE
#define MOTOR2_RS485_RX_MUX                          IOC_PD30_FUNC_CTL_UART15_RXD
#define MOTOR2_RS485_TX_MUX                          IOC_PD31_FUNC_CTL_UART15_TXD
#define MOTOR2_RS485_DE_GPIO_PORT                    GPIO_DO_GPIOD
#define MOTOR2_RS485_DE_GPIO_PIN                     (29U)
#define MOTOR3_RS485_RX_DMA_REQUEST                  HPM_DMA_SRC_UART13_RX
#define MOTOR3_RS485_DE_PAD                          IOC_PAD_PD21
#define MOTOR3_RS485_RX_PAD                          IOC_PAD_PD22
#define MOTOR3_RS485_TX_PAD                          IOC_PAD_PD23
#define MOTOR3_RS485_DE_GPIO_MUX                     IOC_PD21_FUNC_CTL_GPIO_D_21
#define MOTOR3_RS485_DE_UART_MUX                     IOC_PD21_FUNC_CTL_UART13_DE
#define MOTOR3_RS485_RX_MUX                          IOC_PD22_FUNC_CTL_UART13_RXD
#define MOTOR3_RS485_TX_MUX                          IOC_PD23_FUNC_CTL_UART13_TXD
#define MOTOR3_RS485_DE_GPIO_PORT                    GPIO_DO_GPIOD
#define MOTOR3_RS485_DE_GPIO_PIN                     (21U)
#define SEI_DE_GPIO                                  HPM_GPIO0
#define SEI_DE_GPIO_BANK_COUNT                       (2U)
#define SEI_DE_BANK0_GPIO_PORT                       GPIO_DO_GPIOC
#define SEI_DE_BANK1_GPIO_PORT                       GPIO_DO_GPIOD
#define SEI_DMA_DE_PULSE_COUNT                       (SEI_DE_GPIO_BANK_COUNT * 2U)
#define SEI_DMA_PULSE_COUNT                          (SEI_DMA_DE_PULSE_COUNT + MOTOR_AXIS_CAPACITY)
#define SEI_CHAIN_DE_HIGH_DMA_REQUEST                HPM_DMA_SRC_GPTMR2_1
#define SEI_CHAIN_TX_DMA_REQUEST                     HPM_DMA_SRC_GPTMR2_2
#define SEI_CHAIN_DE_LOW_DMA_REQUEST                 HPM_DMA_SRC_GPTMR2_3
#define MOTOR0_PWM_UH_PAD                            IOC_PAD_PD00
#define MOTOR0_PWM_UH_MUX                            IOC_PD00_FUNC_CTL_PWM0_P_0
#define MOTOR0_PWM_UL_PAD                            IOC_PAD_PD01
#define MOTOR0_PWM_UL_MUX                            IOC_PD01_FUNC_CTL_PWM0_P_1
#define MOTOR0_PWM_VH_PAD                            IOC_PAD_PD02
#define MOTOR0_PWM_VH_MUX                            IOC_PD02_FUNC_CTL_PWM0_P_2
#define MOTOR0_PWM_VL_PAD                            IOC_PAD_PD03
#define MOTOR0_PWM_VL_MUX                            IOC_PD03_FUNC_CTL_PWM0_P_3
#define MOTOR0_PWM_WH_PAD                            IOC_PAD_PD04
#define MOTOR0_PWM_WH_MUX                            IOC_PD04_FUNC_CTL_PWM0_P_4
#define MOTOR0_PWM_WL_PAD                            IOC_PAD_PD05
#define MOTOR0_PWM_WL_MUX                            IOC_PD05_FUNC_CTL_PWM0_P_5
#define MOTOR1_PWM_UH_PAD                            IOC_PAD_PD08
#define MOTOR1_PWM_UH_MUX                            IOC_PD08_FUNC_CTL_PWM1_P_0
#define MOTOR1_PWM_UL_PAD                            IOC_PAD_PD09
#define MOTOR1_PWM_UL_MUX                            IOC_PD09_FUNC_CTL_PWM1_P_1
#define MOTOR1_PWM_VH_PAD                            IOC_PAD_PD10
#define MOTOR1_PWM_VH_MUX                            IOC_PD10_FUNC_CTL_PWM1_P_2
#define MOTOR1_PWM_VL_PAD                            IOC_PAD_PD11
#define MOTOR1_PWM_VL_MUX                            IOC_PD11_FUNC_CTL_PWM1_P_3
#define MOTOR1_PWM_WH_PAD                            IOC_PAD_PD12
#define MOTOR1_PWM_WH_MUX                            IOC_PD12_FUNC_CTL_PWM1_P_4
#define MOTOR1_PWM_WL_PAD                            IOC_PAD_PD13
#define MOTOR1_PWM_WL_MUX                            IOC_PD13_FUNC_CTL_PWM1_P_5
#define MOTOR2_PWM_UH_PAD                            IOC_PAD_PC16
#define MOTOR2_PWM_UH_MUX                            IOC_PC16_FUNC_CTL_PWM2_P_0
#define MOTOR2_PWM_UL_PAD                            IOC_PAD_PC17
#define MOTOR2_PWM_UL_MUX                            IOC_PC17_FUNC_CTL_PWM2_P_1
#define MOTOR2_PWM_VH_PAD                            IOC_PAD_PC18
#define MOTOR2_PWM_VH_MUX                            IOC_PC18_FUNC_CTL_PWM2_P_2
#define MOTOR2_PWM_VL_PAD                            IOC_PAD_PC19
#define MOTOR2_PWM_VL_MUX                            IOC_PC19_FUNC_CTL_PWM2_P_3
#define MOTOR2_PWM_WH_PAD                            IOC_PAD_PC20
#define MOTOR2_PWM_WH_MUX                            IOC_PC20_FUNC_CTL_PWM2_P_4
#define MOTOR2_PWM_WL_PAD                            IOC_PAD_PC21
#define MOTOR2_PWM_WL_MUX                            IOC_PC21_FUNC_CTL_PWM2_P_5
#define MOTOR3_PWM_UH_PAD                            IOC_PAD_PC24
#define MOTOR3_PWM_UH_MUX                            IOC_PC24_FUNC_CTL_PWM3_P_0
#define MOTOR3_PWM_UL_PAD                            IOC_PAD_PC25
#define MOTOR3_PWM_UL_MUX                            IOC_PC25_FUNC_CTL_PWM3_P_1
#define MOTOR3_PWM_VH_PAD                            IOC_PAD_PC26
#define MOTOR3_PWM_VH_MUX                            IOC_PC26_FUNC_CTL_PWM3_P_2
#define MOTOR3_PWM_VL_PAD                            IOC_PAD_PC27
#define MOTOR3_PWM_VL_MUX                            IOC_PC27_FUNC_CTL_PWM3_P_3
#define MOTOR3_PWM_WH_PAD                            IOC_PAD_PC28
#define MOTOR3_PWM_WH_MUX                            IOC_PC28_FUNC_CTL_PWM3_P_4
#define MOTOR3_PWM_WL_PAD                            IOC_PAD_PC29
#define MOTOR3_PWM_WL_MUX                            IOC_PC29_FUNC_CTL_PWM3_P_5
#define MOTOR0_ADC_U_PAD                             IOC_PAD_PF17
#define MOTOR0_ADC_V_PAD                             IOC_PAD_PF18
#define MOTOR1_ADC_U_PAD                             IOC_PAD_PF13
#define MOTOR1_ADC_V_PAD                             IOC_PAD_PF14
#define MOTOR2_ADC_U_PAD                             IOC_PAD_PF26
#define MOTOR2_ADC_V_PAD                             IOC_PAD_PF20
#define MOTOR3_ADC_U_PAD                             IOC_PAD_PF10
#define MOTOR3_ADC_V_PAD                             IOC_PAD_PF02
#define MOTOR0_QEI_A_PAD                             IOC_PAD_PC15
#define MOTOR0_QEI_A_MUX                             IOC_PC15_FUNC_CTL_QEI3_A
#define MOTOR0_QEI_B_PAD                             IOC_PAD_PC14
#define MOTOR0_QEI_B_MUX                             IOC_PC14_FUNC_CTL_QEI3_B
#define MOTOR0_QEI_Z_PAD                             IOC_PAD_PC13
#define MOTOR0_QEI_Z_MUX                             IOC_PC13_FUNC_CTL_QEI3_Z
#define MOTOR1_QEI_A_PAD                             IOC_PAD_PC07
#define MOTOR1_QEI_A_MUX                             IOC_PC07_FUNC_CTL_QEI0_A
#define MOTOR1_QEI_B_PAD                             IOC_PAD_PC06
#define MOTOR1_QEI_B_MUX                             IOC_PC06_FUNC_CTL_QEI0_B
#define MOTOR1_QEI_Z_PAD                             IOC_PAD_PC05
#define MOTOR1_QEI_Z_MUX                             IOC_PC05_FUNC_CTL_QEI0_Z
#define MOTOR2_QEI_A_PAD                             IOC_PAD_PD23
#define MOTOR2_QEI_A_MUX                             IOC_PD23_FUNC_CTL_QEI2_A
#define MOTOR2_QEI_B_PAD                             IOC_PAD_PD22
#define MOTOR2_QEI_B_MUX                             IOC_PD22_FUNC_CTL_QEI2_B
#define MOTOR2_QEI_Z_PAD                             IOC_PAD_PD21
#define MOTOR2_QEI_Z_MUX                             IOC_PD21_FUNC_CTL_QEI2_Z
#define MOTOR3_QEI_A_PAD                             IOC_PAD_PD30
#define MOTOR3_QEI_A_MUX                             IOC_PD30_FUNC_CTL_QEI1_A
#define MOTOR3_QEI_B_PAD                             IOC_PAD_PD31
#define MOTOR3_QEI_B_MUX                             IOC_PD31_FUNC_CTL_QEI1_B
#define MOTOR3_QEI_Z_PAD                             IOC_PAD_PD29
#define MOTOR3_QEI_Z_MUX                             IOC_PD29_FUNC_CTL_QEI1_Z
#define MOTOR0_SDM_CLOCK_OUT_PAD                     IOC_PAD_PE00
#define MOTOR0_SDM_CLOCK_OUT_MUX                     IOC_PE00_FUNC_CTL_GPTMR1_COMP_0
#define MOTOR0_SDM_U_DATA_PAD                        IOC_PAD_PB01
#define MOTOR0_SDM_U_DATA_MUX                        IOC_PB01_FUNC_CTL_SDM1_DAT_3
#define MOTOR0_SDM_U_CLOCK_PAD                       IOC_PAD_PB02
#define MOTOR0_SDM_U_CLOCK_MUX                       IOC_PB02_FUNC_CTL_SDM1_CLK_3
#define MOTOR0_SDM_V_DATA_PAD                        IOC_PAD_PB04
#define MOTOR0_SDM_V_DATA_MUX                        IOC_PB04_FUNC_CTL_SDM1_DAT_2
#define MOTOR0_SDM_V_CLOCK_PAD                       IOC_PAD_PB05
#define MOTOR0_SDM_V_CLOCK_MUX                       IOC_PB05_FUNC_CTL_SDM1_CLK_2
#define MOTOR0_SDM_CLOCK_TIMER                       HPM_GPTMR1
#define MOTOR0_SDM_CLOCK_CHANNEL                     (0U)
#define MOTOR1_SDM_CLOCK_OUT_PAD                     IOC_PAD_PE02
#define MOTOR1_SDM_CLOCK_OUT_MUX                     IOC_PE02_FUNC_CTL_GPTMR1_COMP_1
#define MOTOR1_SDM_U_DATA_PAD                        IOC_PAD_PB06
#define MOTOR1_SDM_U_DATA_MUX                        IOC_PB06_FUNC_CTL_SDM1_DAT_1
#define MOTOR1_SDM_U_CLOCK_PAD                       IOC_PAD_PB07
#define MOTOR1_SDM_U_CLOCK_MUX                       IOC_PB07_FUNC_CTL_SDM1_CLK_1
#define MOTOR1_SDM_V_DATA_PAD                        IOC_PAD_PB08
#define MOTOR1_SDM_V_DATA_MUX                        IOC_PB08_FUNC_CTL_SDM1_DAT_0
#define MOTOR1_SDM_V_CLOCK_PAD                       IOC_PAD_PB09
#define MOTOR1_SDM_V_CLOCK_MUX                       IOC_PB09_FUNC_CTL_SDM1_CLK_0
#define MOTOR1_SDM_CLOCK_TIMER                       HPM_GPTMR1
#define MOTOR1_SDM_CLOCK_CHANNEL                     (1U)
#define MOTOR2_SDM_CLOCK_OUT_PAD                     IOC_PAD_PE05
#define MOTOR2_SDM_CLOCK_OUT_MUX                     IOC_PE05_FUNC_CTL_GPTMR1_COMP_2
#define MOTOR2_SDM_U_DATA_PAD                        IOC_PAD_PB25
#define MOTOR2_SDM_U_DATA_MUX                        IOC_PB25_FUNC_CTL_SDM0_DAT_3
#define MOTOR2_SDM_U_CLOCK_PAD                       IOC_PAD_PB24
#define MOTOR2_SDM_U_CLOCK_MUX                       IOC_PB24_FUNC_CTL_SDM0_CLK_3
#define MOTOR2_SDM_V_DATA_PAD                        IOC_PAD_PB27
#define MOTOR2_SDM_V_DATA_MUX                        IOC_PB27_FUNC_CTL_SDM0_DAT_2
#define MOTOR2_SDM_V_CLOCK_PAD                       IOC_PAD_PB26
#define MOTOR2_SDM_V_CLOCK_MUX                       IOC_PB26_FUNC_CTL_SDM0_CLK_2
#define MOTOR2_SDM_CLOCK_TIMER                       HPM_GPTMR1
#define MOTOR2_SDM_CLOCK_CHANNEL                     (2U)
#define MOTOR3_SDM_CLOCK_OUT_PAD                     IOC_PAD_PE13
#define MOTOR3_SDM_CLOCK_OUT_MUX                     IOC_PE13_FUNC_CTL_GPTMR1_COMP_3
#define MOTOR3_SDM_U_DATA_PAD                        IOC_PAD_PB29
#define MOTOR3_SDM_U_DATA_MUX                        IOC_PB29_FUNC_CTL_SDM0_DAT_1
#define MOTOR3_SDM_U_CLOCK_PAD                       IOC_PAD_PB28
#define MOTOR3_SDM_U_CLOCK_MUX                       IOC_PB28_FUNC_CTL_SDM0_CLK_1
#define MOTOR3_SDM_V_DATA_PAD                        IOC_PAD_PB31
#define MOTOR3_SDM_V_DATA_MUX                        IOC_PB31_FUNC_CTL_SDM0_DAT_0
#define MOTOR3_SDM_V_CLOCK_PAD                       IOC_PAD_PB30
#define MOTOR3_SDM_V_CLOCK_MUX                       IOC_PB30_FUNC_CTL_SDM0_CLK_0
#define MOTOR3_SDM_CLOCK_TIMER                       HPM_GPTMR1
#define MOTOR3_SDM_CLOCK_CHANNEL                     (3U)
#define PMSM_BLDC_ADC_IRQn                           IRQn_ADC3
#define PMSM_BLDC_ADC_IRQn_MOTOR0                    IRQn_ADC3
#define PMSM_BLDC_ADC_IRQn_MOTOR1                    IRQn_ADC1
#define PMSM_BLDC_ADC_IRQn_MOTOR2                    IRQn_ADC2
#define PMSM_BLDC_ADC_IRQn_MOTOR3                    IRQn_ADC0
#define PMSM_BLDC_ADC_TRG_MOTOR0                     ADC16_CONFIG_TRG0A
#define PMSM_BLDC_TRG_ADC_MOTOR0                     HPM_TRGM0_OUTPUT_SRC_ADCX_PTRGI0A
#define PMSM_BLDCPWM_TRGM_MOTOR0                     HPM_TRGM0
#define PMSM_BLDC_ADC_BASE_MOTOR0                    HPM_ADC3
#define PMSM_BLDC_ADC_TRG_MOTOR1                     ADC16_CONFIG_TRG1A
#define PMSM_BLDC_TRG_ADC_MOTOR1                     HPM_TRGM0_OUTPUT_SRC_ADCX_PTRGI1A
#define PMSM_BLDCPWM_TRGM_MOTOR1                     HPM_TRGM0
#define PMSM_BLDC_ADC_BASE_MOTOR1                    HPM_ADC1
#define PMSM_BLDC_ADC_TRG_MOTOR2                     ADC16_CONFIG_TRG2A
#define PMSM_BLDC_TRG_ADC_MOTOR2                     HPM_TRGM0_OUTPUT_SRC_ADCX_PTRGI2A
#define PMSM_BLDCPWM_TRGM_MOTOR2                     HPM_TRGM0
#define PMSM_BLDC_ADC_BASE_MOTOR2                    HPM_ADC2
#define PMSM_BLDC_ADC_TRG_MOTOR3                     ADC16_CONFIG_TRG3A
#define PMSM_BLDC_TRG_ADC_MOTOR3                     HPM_TRGM0_OUTPUT_SRC_ADCX_PTRGI3A
#define PMSM_BLDCPWM_TRGM_MOTOR3                     HPM_TRGM0
#define PMSM_BLDC_ADC_BASE_MOTOR3                    HPM_ADC0
#define PMSM_BLDC_ADC_CHAN_MOTOR0_U                  (12U)
#define PMSM_BLDC_ADC_CHAN_MOTOR0_V                  (13U)
#define PMSM_MOTOR0_PWM_TRG_ADC                      HPM_TRGM0_INPUT_SRC_PWM0_TRGO_0
#define PMSM_BLDC_ADC_CHAN_MOTOR1_U                  (4U)
#define PMSM_BLDC_ADC_CHAN_MOTOR1_V                  (6U)
#define PMSM_MOTOR1_PWM_TRG_ADC                      HPM_TRGM0_INPUT_SRC_PWM1_TRGO_0
#define PMSM_BLDC_ADC_CHAN_MOTOR2_U                  (1U)
#define PMSM_BLDC_ADC_CHAN_MOTOR2_V                  (3U)
#define PMSM_MOTOR2_PWM_TRG_ADC                      HPM_TRGM0_INPUT_SRC_PWM2_TRGO_0
#define PMSM_BLDC_ADC_CHAN_MOTOR3_U                  (1U)
#define PMSM_BLDC_ADC_CHAN_MOTOR3_V                  (11U)
#define PMSM_MOTOR3_PWM_TRG_ADC                      HPM_TRGM0_INPUT_SRC_PWM3_TRGO_0
#define MOTOR0_BLDC_QEI_BASE                         HPM_QEI3
#define MOTOR1_BLDC_QEI_BASE                         HPM_QEI0
#define MOTOR2_BLDC_QEI_BASE                         HPM_QEI2
#define MOTOR3_BLDC_QEI_BASE                         HPM_QEI1


/* Additional sampling/PWM resources. ;附加采样和 PWM 资源。 */
#define MOTOR0_SDM_BASE                              HPM_SDM1
#define MOTOR0_SDM_U_CHANNEL                         (3U)
#define MOTOR0_SDM_V_CHANNEL                         (2U)
#define MOTOR1_SDM_BASE                              HPM_SDM1
#define MOTOR1_SDM_U_CHANNEL                         (1U)
#define MOTOR1_SDM_V_CHANNEL                         (0U)
#define MOTOR2_SDM_BASE                              HPM_SDM0
#define MOTOR2_SDM_U_CHANNEL                         (3U)
#define MOTOR2_SDM_V_CHANNEL                         (2U)
#define MOTOR3_SDM_BASE                              HPM_SDM0
#define MOTOR3_SDM_U_CHANNEL                         (1U)
#define MOTOR3_SDM_V_CHANNEL                         (0U)
#define MOTOR_SDM_CLOCK_ROOT                         clock_gptmr1
#define MOTOR0_BLDC_PWM                              HPM_PWM0
#define PMSM_MOTOR0_UH_PWM_OUTPIN                    (0)
#define PMSM_MOTOR0_UL_PWM_OUTPIN                    (1)
#define PMSM_MOTOR0_VH_PWM_OUTPIN                    (2)
#define PMSM_MOTOR0_VL_PWM_OUTPIN                    (3)
#define PMSM_MOTOR0_WH_PWM_OUTPIN                    (4)
#define PMSM_MOTOR0_WL_PWM_OUTPIN                    (5)
#define MOTOR1_BLDC_PWM                              HPM_PWM1
#define PMSM_MOTOR1_UH_PWM_OUTPIN                    (0)
#define PMSM_MOTOR1_UL_PWM_OUTPIN                    (1)
#define PMSM_MOTOR1_VH_PWM_OUTPIN                    (2)
#define PMSM_MOTOR1_VL_PWM_OUTPIN                    (3)
#define PMSM_MOTOR1_WH_PWM_OUTPIN                    (4)
#define PMSM_MOTOR1_WL_PWM_OUTPIN                    (5)
#define MOTOR2_BLDC_PWM                              HPM_PWM2
#define PMSM_MOTOR2_UH_PWM_OUTPIN                    (0)
#define PMSM_MOTOR2_UL_PWM_OUTPIN                    (1)
#define PMSM_MOTOR2_VH_PWM_OUTPIN                    (2)
#define PMSM_MOTOR2_VL_PWM_OUTPIN                    (3)
#define PMSM_MOTOR2_WH_PWM_OUTPIN                    (4)
#define PMSM_MOTOR2_WL_PWM_OUTPIN                    (5)
#define MOTOR3_BLDC_PWM                              HPM_PWM3
#define PMSM_MOTOR3_UH_PWM_OUTPIN                    (0)
#define PMSM_MOTOR3_UL_PWM_OUTPIN                    (1)
#define PMSM_MOTOR3_VH_PWM_OUTPIN                    (2)
#define PMSM_MOTOR3_VL_PWM_OUTPIN                    (3)
#define PMSM_MOTOR3_WH_PWM_OUTPIN                    (4)
#define PMSM_MOTOR3_WL_PWM_OUTPIN                    (5)
#define PWM_SYNC_GPTMR                               HPM_GPTMR1
#define PWM_SYNC_GPTMR_CLOCK                         clock_gptmr1
#define PWM_SYNC_GPTMR_CH                            (3U)
#define PWM_SYNC_TRGM_INPUT                          HPM_TRGM0_INPUT_SRC_GPTMR1_OUT3
#define PWM_SYNC_TRIG_INDEX                          (3U)
#define BOARD_VBUS_ADC_BASE                          HPM_ADC2
#define BOARD_VBUS_ADC_CHANNEL                       11U
#define BOARD_VBUS_ADC_TRIGGER                       ADC16_CONFIG_TRG2B
#define BOARD_TEMP_ADC_BASE                          HPM_ADC0
#define BOARD_TEMP_ADC_CHANNEL                       6U
#define BOARD_TEMP_ADC_TRIGGER                       ADC16_CONFIG_TRG3B
#define BOARD_VBUS_ADC_PAD                           IOC_PAD_PF19
#define BOARD_TEMP_ADC_PAD                           IOC_PAD_PF05

/**
 * @brief Protection input table: pad, TRGM alternate function, GPIO pin and TRGM
 * input source. Entries may be reordered; axis indices below name their owner.
 * All diagnostic GPIO inputs must belong to the configured GPIO bank/IRQ.
 *        ;保护输入表包含引脚、TRGM 复用、GPIO 位和输入源；允许重排，但需同步轴索引，诊断 GPIO 必须属于配置的端口和中断。
 */
#define BOARD_OCP_GPIO HPM_GPIO0
#define BOARD_OCP_GPIO_PORT GPIO_DI_GPIOE
#define BOARD_OCP_GPIO_IRQ IRQn_GPIO0_E
#define BOARD_OCP_INPUTS(X) \
    X(IOC_PAD_PE20, IOC_PE20_FUNC_CTL_TRGM_P_20, 20U, HPM_TRGM0_INPUT_SRC_TRGM0_P20) \
    X(IOC_PAD_PE21, IOC_PE21_FUNC_CTL_TRGM_P_21, 21U, HPM_TRGM0_INPUT_SRC_TRGM0_P21) \
    X(IOC_PAD_PE22, IOC_PE22_FUNC_CTL_TRGM_P_22, 22U, HPM_TRGM0_INPUT_SRC_TRGM0_P22) \
    X(IOC_PAD_PE23, IOC_PE23_FUNC_CTL_TRGM_P_23, 23U, HPM_TRGM0_INPUT_SRC_TRGM0_P23) \
    X(IOC_PAD_PE24, IOC_PE24_FUNC_CTL_TRGM_P_24, 24U, HPM_TRGM0_INPUT_SRC_TRGM0_P24) \
    X(IOC_PAD_PE25, IOC_PE25_FUNC_CTL_TRGM_P_25, 25U, HPM_TRGM0_INPUT_SRC_TRGM0_P25) \
    X(IOC_PAD_PE26, IOC_PE26_FUNC_CTL_TRGM_P_26, 26U, HPM_TRGM0_INPUT_SRC_TRGM0_P26) \
    X(IOC_PAD_PE27, IOC_PE27_FUNC_CTL_TRGM_P_27, 27U, HPM_TRGM0_INPUT_SRC_TRGM0_P27) \
    X(IOC_PAD_PE28, IOC_PE28_FUNC_CTL_TRGM_P_28, 28U, HPM_TRGM0_INPUT_SRC_TRGM0_P28) \
    X(IOC_PAD_PE29, IOC_PE29_FUNC_CTL_TRGM_P_29, 29U, HPM_TRGM0_INPUT_SRC_TRGM0_P29) \
    X(IOC_PAD_PE30, IOC_PE30_FUNC_CTL_TRGM_P_30, 30U, HPM_TRGM0_INPUT_SRC_TRGM0_P30) \
    X(IOC_PAD_PE31, IOC_PE31_FUNC_CTL_TRGM_P_31, 31U, HPM_TRGM0_INPUT_SRC_TRGM0_P31)
#define MOTOR0_OCP_U_INPUT (3U)
#define MOTOR0_OCP_V_INPUT (4U)
#define MOTOR0_OCP_VBUS_INPUT (5U)
#define MOTOR1_OCP_U_INPUT (0U)
#define MOTOR1_OCP_V_INPUT (1U)
#define MOTOR1_OCP_VBUS_INPUT (2U)
#define MOTOR2_OCP_U_INPUT (6U)
#define MOTOR2_OCP_V_INPUT (7U)
#define MOTOR2_OCP_VBUS_INPUT (8U)
#define MOTOR3_OCP_U_INPUT (9U)
#define MOTOR3_OCP_V_INPUT (10U)
#define MOTOR3_OCP_VBUS_INPUT (11U)

#define BOARD_OCP_REFERENCE_PAD IOC_PAD_PE18
#define BOARD_OCP_REFERENCE_MUX IOC_PE18_FUNC_CTL_GPTMR3_COMP_1

/**
 * @brief Reserved PWM compare/shadow/trigger resources: distinct from phase duty
 * cells and ADC current trigger. Change each resource and its route together.
 *        ;保留的 PWM 比较、影子和触发资源，与三相占空比及 ADC 触发单元区分；修改资源时同步修改路由。
 */
/**
 * @brief PWM master interrupt and trigger route; change together with motor0 PWM.
 *        ;PWM 主中断与触发路由，更换 M0 PWM 实例时必须成组修改。
 */
#define MOTOR_CONTROL_PWM_IRQ             IRQn_PWM0
#define MOTOR_SDM_TRIGGER_TRGM_INPUT      HPM_TRGM0_INPUT_SRC_PWM0_TRGO_6
#define MOTOR_SYNC_PWM_TRGM_INPUT         HPM_TRGM0_INPUT_SRC_PWM0_TRGO_7
#define MOTOR_CONTROL_PWM_CMP              21U
#define MOTOR_CONTROL_PWM_SHADOW           PWMV2_SHADOW_INDEX(25)
#define MOTOR_SDM_TRIGGER_PWM_CMP          22U
#define MOTOR_SDM_TRIGGER_PWM_SHADOW       PWMV2_SHADOW_INDEX(26)
#define MOTOR_SDM_TRIGGER_PWM_TRGO         6U
#define MOTOR_SYNC_PWM_CMP                 23U
#define MOTOR_SYNC_PWM_SHADOW              PWMV2_SHADOW_INDEX(27)
#define MOTOR_SYNC_PWM_TRGO                7U
#define MOTOR_SYNC_PWM_TRIGGER_INPUT       7U
/**
 * @brief Per-axis protection routes into the configured PWM fault inputs.
 *        ;各轴保护到 PWM 故障输入的路由，必须与 PWM 实例映射同步修改。
 */
#define MOTOR0_OCP_U_PWM_TRGM_OUTPUT HPM_TRGM0_OUTPUT_SRC_PWM0_TRIG_IN0
#define MOTOR0_OCP_V_PWM_TRGM_OUTPUT HPM_TRGM0_OUTPUT_SRC_PWM0_TRIG_IN1
#define MOTOR0_OCP_VBUS_PWM_TRGM_OUTPUT HPM_TRGM0_OUTPUT_SRC_PWM0_TRIG_IN2
#define MOTOR1_OCP_U_PWM_TRGM_OUTPUT HPM_TRGM0_OUTPUT_SRC_PWM1_TRIG_IN0
#define MOTOR1_OCP_V_PWM_TRGM_OUTPUT HPM_TRGM0_OUTPUT_SRC_PWM1_TRIG_IN1
#define MOTOR1_OCP_VBUS_PWM_TRGM_OUTPUT HPM_TRGM0_OUTPUT_SRC_PWM1_TRIG_IN2
#define MOTOR2_OCP_U_PWM_TRGM_OUTPUT HPM_TRGM0_OUTPUT_SRC_PWM2_TRIG_IN0
#define MOTOR2_OCP_V_PWM_TRGM_OUTPUT HPM_TRGM0_OUTPUT_SRC_PWM2_TRIG_IN1
#define MOTOR2_OCP_VBUS_PWM_TRGM_OUTPUT HPM_TRGM0_OUTPUT_SRC_PWM2_TRIG_IN2
#define MOTOR3_OCP_U_PWM_TRGM_OUTPUT HPM_TRGM0_OUTPUT_SRC_PWM3_TRIG_IN0
#define MOTOR3_OCP_V_PWM_TRGM_OUTPUT HPM_TRGM0_OUTPUT_SRC_PWM3_TRIG_IN1
#define MOTOR3_OCP_VBUS_PWM_TRGM_OUTPUT HPM_TRGM0_OUTPUT_SRC_PWM3_TRIG_IN2
#define BOARD_OCP_REFERENCE_TIMER          HPM_GPTMR3
#define BOARD_OCP_REFERENCE_CLOCK          clock_gptmr3
#define BOARD_OCP_REFERENCE_CHANNEL        1U

#endif /* MOTOR_HARDWARE_CONFIG_H */
