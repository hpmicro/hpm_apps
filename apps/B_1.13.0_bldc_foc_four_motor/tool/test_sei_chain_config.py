"""Execute production SEI chain startup and GPIO DE control with RV32 mocks."""
from pathlib import Path
import json, subprocess, tempfile, re
from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32
from unicorn.riscv_const import UC_RISCV_REG_SP, UC_RISCV_REG_RA, UC_RISCV_REG_A0, UC_RISCV_REG_GP
from elftools.elf.elffile import ELFFile
ROOT=Path(__file__).resolve().parents[1]
s=(ROOT/'software/core1/motor/drivers/motor_sei_drv.c').read_text(encoding='utf-8')
def function(signature):
 start=s.index(signature);begin=s.index('{',start);depth=1;end=begin+1
 while depth:
  depth+=(s[end]=='{')-(s[end]=='}');end+=1
 return s[start:end]+'\n'
constants=s[s.index('/* Bring-up codes/bit positions'):s.index('extern float abs_position_theta_motor0;')]
header=(ROOT/'software/core1/motor/drivers/motor_sei_drv.h').read_text(encoding='utf-8')
startup_enum=re.search(r'typedef enum \{[^}]*\} sei_chain_startup_status_t;',header,re.S)[0]
production=function('static inline void sei_set_de(')+function('void motor_sei_dma_chain_start(void)')
prefix=r"""
#include <stdint.h>
#include <stdbool.h>
#include "motor_control_config.h"
#include "motor_hardware_config.h"
#define GPIO_DO_GPIOC 2U
#define GPIO_DO_GPIOD 3U
#define SEI_READ_MODE 2U
#define SEI_READ_MODE_DMA_CHAIN 2U
#define SEI_CHAIN_DE_SETUP_US 2U
#define SEI_CHAIN_DE_RELEASE_US 9U
#define SEI_READ_FREQUENCY_HZ MOTOR_CONTROL_FREQUENCY_HZ
#define BOARD_RUNNING_CORE 1U
#define clock_gptmr2 2U
#define HPM_DMA_SRC_GPTMR2_1 1U
#define HPM_DMA_SRC_GPTMR2_2 2U
#define HPM_DMA_SRC_GPTMR2_3 3U
#define DMA_TRANSFER_WIDTH_WORD 2U
#define DMA_TRANSFER_WIDTH_BYTE 0U
#define gptmr_dma_request_on_cmp0 0U
typedef struct {uint32_t THR;} UART_Type;
typedef struct {struct {uint32_t SET,CLEAR;} DO[8];} GPIO_Type;
static GPIO_Type gpio;
#define HPM_GPIO0 (&gpio)
#define HPM_GPTMR2 ((void *)0)
typedef struct {bool uart_initialized;uint32_t motor_idx;UART_Type *uart_base;} sei_ctx_t;
typedef struct {sei_ctx_t *ctx;uint32_t de_gpio_port;uint8_t de_gpio_pin;} sei_channel_config_t;
typedef struct {uint32_t gpio_port;uint8_t high_dma_channel,low_dma_channel;} sei_de_bank_config_t;
typedef struct {bool debug_mode;uint32_t dma_request_event,reload,cmp[2];} gptmr_channel_config_t;
static UART_Type uart[4];static sei_ctx_t contexts[4];
static sei_channel_config_t s_sei_channel[4]={
 {&contexts[0],MOTOR0_RS485_DE_GPIO_PORT,MOTOR0_RS485_DE_GPIO_PIN},
 {&contexts[1],MOTOR1_RS485_DE_GPIO_PORT,MOTOR1_RS485_DE_GPIO_PIN},
 {&contexts[2],MOTOR2_RS485_DE_GPIO_PORT,MOTOR2_RS485_DE_GPIO_PIN},
 {&contexts[3],MOTOR3_RS485_DE_GPIO_PORT,MOTOR3_RS485_DE_GPIO_PIN}};
static const sei_de_bank_config_t s_sei_de_bank[2]={
 {SEI_DE_BANK0_GPIO_PORT,SEI_DMA_DE_HIGH_CH_C,SEI_DMA_DE_LOW_CH_C},
 {SEI_DE_BANK1_GPIO_PORT,SEI_DMA_DE_HIGH_CH_D,SEI_DMA_DE_LOW_CH_D}};
static const uint8_t sei_dma_chain_cmd[4]={2,2,2,2};
static bool sei_dma_chain_started;
static uint32_t g_sei_dma_chain_first_valid_mask,g_sei_dma_chain_startup_status,g_sei_dma_chain_error,g_sei_dma_chain_state;
static uint32_t sei_dma_chain_de_mask[2],g_sei_dma_channel_error[4];
static uint32_t pulses,timers,counters,case_count;
static int fail_rx,fail_pulse;
static struct {uint32_t slot,ch,request,value,dst,width;} pulse[8];
static gptmr_channel_config_t timer[4];
static bool sei_dma_chain_init_rx(sei_ctx_t *c){if((int)c->motor_idx==fail_rx){g_sei_dma_channel_error[c->motor_idx]=0x30U+c->motor_idx;return false;}return true;}
static bool sei_dma_chain_setup_pulse(uint32_t slot,uint8_t ch,uint32_t request,const void *src,uint32_t dst,uint8_t width){
 uint32_t n=pulses++;pulse[n].slot=slot;pulse[n].ch=ch;pulse[n].request=request;
 pulse[n].value=width==DMA_TRANSFER_WIDTH_WORD?*(const uint32_t*)src:*(const uint8_t*)src;
 pulse[n].dst=dst;pulse[n].width=width;return (int)slot!=fail_pulse;
}
static uint8_t sei_dma_chain_tx_channel(uint32_t i){const uint8_t ch[4]={SEI_DMA_TX_CH_MOTOR0,SEI_DMA_TX_CH_MOTOR1,SEI_DMA_TX_CH_MOTOR2,SEI_DMA_TX_CH_MOTOR3};return ch[i];}
static void clock_add_to_group(uint32_t c,uint32_t g){(void)c;(void)g;}
static uint32_t clock_get_frequency(uint32_t c){(void)c;return 100000000U;}
static void gptmr_channel_get_default_config(void *p,gptmr_channel_config_t *c){(void)p;*c=(gptmr_channel_config_t){0};}
static int gptmr_channel_config(void *p,uint32_t ch,gptmr_channel_config_t *c,bool start){(void)p;(void)start;timer[ch]=*c;timers++;return 0;}
static void gptmr_channel_reset_count(void *p,uint32_t ch){(void)p;(void)ch;}
static void gptmr_start_counter(void *p,uint32_t ch){(void)p;(void)ch;counters++;}
"""
tests=r"""
static void reset(uint32_t n){
 sei_dma_chain_started=false;g_sei_dma_chain_error=g_sei_dma_chain_state=0;
 pulses=timers=counters=0;fail_rx=fail_pulse=-1;
 for(uint32_t i=0;i<4;i++){contexts[i].uart_initialized=i<n;contexts[i].motor_idx=i;contexts[i].uart_base=&uart[i];g_sei_dma_channel_error[i]=0;}
}
int test(void){
 for(uint32_t count=1;count<=4;count++){
  reset(count);motor_sei_dma_chain_start();
  if(!sei_dma_chain_started || pulses!=4+count || timers!=3 || counters!=3)return 1;
  uint32_t c=(1U<<5)|(count>1?(1U<<13):0U);
  uint32_t d=(count>2?(1U<<29):0U)|(count>3?(1U<<21):0U);
  if(pulse[0].value!=c || pulse[1].value!=c || pulse[2].value!=d || pulse[3].value!=d)return 2;
  if(pulse[0].dst!=(uint32_t)&gpio.DO[2].SET || pulse[1].dst!=(uint32_t)&gpio.DO[2].CLEAR)return 3;
  if(pulse[2].dst!=(uint32_t)&gpio.DO[3].SET || pulse[3].dst!=(uint32_t)&gpio.DO[3].CLEAR)return 4;
  if(pulse[0].slot!=0 || pulse[1].slot!=2 || pulse[2].slot!=1 || pulse[3].slot!=3)return 5;
  if(pulse[0].ch!=16 || pulse[1].ch!=18 || pulse[2].ch!=17 || pulse[3].ch!=19)return 16;
  for(uint32_t a=0;a<count;a++)if(pulse[4+a].ch!=20+a || pulse[4+a].request!=2 || pulse[4+a].slot!=4+a || pulse[4+a].value!=2 || pulse[4+a].dst!=(uint32_t)&uart[a].THR)return 6;
  if(timer[1].cmp[0]!=100 || timer[2].cmp[0]!=300 || timer[3].cmp[0]!=900 || timer[1].reload!=6250)return 7;
  motor_sei_dma_chain_start();if(pulses!=4+count)return 8;
  case_count++;
 }
 /* Moving a DE pin must move BOTH CPU and DMA writes without a driver edit. */
 reset(3);s_sei_channel[0].de_gpio_port=3;s_sei_channel[0].de_gpio_pin=7;
 sei_set_de(&contexts[0],true);sei_set_de(&contexts[0],false);
 if(gpio.DO[3].SET!=(1U<<7) || gpio.DO[3].CLEAR!=(1U<<7))return 9;
 motor_sei_dma_chain_start();if(pulse[0].value!=(1U<<13) || pulse[2].value!=((1U<<7)|(1U<<29)))return 10;
 s_sei_channel[0].de_gpio_port=2;s_sei_channel[0].de_gpio_pin=5;case_count++;
 reset(3);fail_rx=1;motor_sei_dma_chain_start();
 if(!sei_dma_chain_started || pulses!=6 || g_sei_dma_chain_error || !g_sei_dma_channel_error[1] || pulse[0].value!=(1U<<5))return 11;
 case_count++;
 reset(3);fail_pulse=5;motor_sei_dma_chain_start();
 if(!sei_dma_chain_started || pulses!=7 || g_sei_dma_channel_error[1]!=0x51 || g_sei_dma_chain_error)return 12;
 case_count++;
 reset(3);fail_pulse=2;motor_sei_dma_chain_start();
 if(sei_dma_chain_started || g_sei_dma_chain_error!=0x42 || counters)return 13;
 case_count++;
 reset(0);motor_sei_dma_chain_start();if(sei_dma_chain_started || g_sei_dma_chain_error!=1 || pulses)return 14;
 case_count++;
 reset(3);s_sei_channel[0].de_gpio_port=7;motor_sei_dma_chain_start();
 if(sei_dma_chain_started || g_sei_dma_chain_error!=0x44 || pulses)return 15;
 case_count++;
 return 0;
}
"""
folder=Path(tempfile.mkdtemp(prefix='sei_chain_'));(folder/'test.c').write_text(prefix+startup_enum+constants+production+tests,encoding='utf-8')
gcc=ROOT.parents[2]/'toolchains/rv32imac_zicsr_zifencei_multilib_b_ext-win/bin/riscv32-unknown-elf-gcc.exe'
subprocess.run([str(gcc),'-march=rv32im','-mabi=ilp32','-O1','-ffreestanding','-fno-builtin','-nostdlib','-I'+str(ROOT/'software/common/config'),'-Wl,-Ttext=0x10000,-e,test',str(folder/'test.c'),'-o',str(folder/'test.elf')],check=True)
u=Uc(UC_ARCH_RISCV,UC_MODE_RISCV32);u.mem_map(0,0x220000);u.mem_map(0x400000,0x100000)
with (folder/'test.elf').open('rb') as stream:
 elf=ELFFile(stream)
 for segment in elf.iter_segments():
  if segment['p_type']=='PT_LOAD':u.mem_write(segment['p_vaddr'],segment.data())
 symbols={s.name:s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()}
u.reg_write(UC_RISCV_REG_SP,0x4ffff0);u.reg_write(UC_RISCV_REG_RA,0x200000);u.reg_write(UC_RISCV_REG_GP,symbols['__global_pointer$'])
u.emu_start(symbols['test'],0x200000,count=4000000)
failure=u.reg_read(UC_RISCV_REG_A0);cases=int.from_bytes(u.mem_read(symbols['case_count'],4),'little')
report=dict(passed=failure==0 and cases==10,failure=failure,cases=cases,scope='Production chain startup and GPIO DE functions; mocked SDK, no hardware timing validation')
print(json.dumps(report,indent=2))
(ROOT/'build/validation').mkdir(parents=True,exist_ok=True)
(ROOT/'build/validation/sei_chain_config_validation.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
if not report['passed']:raise SystemExit(1)
