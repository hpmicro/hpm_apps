"""Compare extracted production numeric policies with pre-refactor equations on RV32.
Requires Unicorn and pyelftools; no hardware access.
"""
from pathlib import Path
import subprocess,tempfile,json,re
from unicorn import Uc,UC_ARCH_RISCV,UC_MODE_RISCV32
from unicorn.riscv_const import UC_RISCV_REG_SP,UC_RISCV_REG_RA,UC_RISCV_REG_A0,UC_RISCV_REG_GP
from elftools.elf.elffile import ELFFile
ROOT=Path(__file__).resolve().parents[1]
def extract(s,name):
 a=s.index(name);b=s.index('{',a);d=1;i=b+1
 while d:d+=(s[i]=='{')-(s[i]=='}');i+=1
 return s[a:i]+'\n'
sdm=(ROOT/'software/core1/motor/drivers/motor_drv_sdm.c').read_text(encoding='utf-8')
sei=(ROOT/'software/core1/motor/drivers/motor_sei_drv.c').read_text(encoding='utf-8')
h=(ROOT/'software/core1/motor/drivers/motor_sei_drv.h').read_text(encoding='utf-8')
policy='\n'.join(x for x in h.splitlines() if x.startswith('#define SEI_') and any(n in x for n in ['POSITION_JITTER','DELTA_WINDOW','STALE_TIMEOUT','STALE_TICKS','SINGLE_TURN_RESOLUTION']))
state=sei[sei.index('/* Fixed diagnostic wire/debug layout'):sei.index('extern float abs_position_theta_motor0;')]
prefix='''#include <stdint.h>
#include <stdbool.h>
#include <limits.h>
#include "motor_current_config.h"
#define MOTOR_SDM_CLOCK_ROOT 0
#define BOARD_RUNNING_CORE 1U
static uint32_t root_hz,cases;
static void clock_add_to_group(uint32_t c,uint32_t g){(void)c;(void)g;}
static uint32_t clock_get_frequency(uint32_t c){(void)c;return root_hz;}
#define SEI_GET_THETA_DECIMATE 8U
#define SH60_SEI_MAX_SPEED_RPS 50U
'''
production=extract(sdm,'static bool sdm_clock_period(')+extract(sei,'static uint32_t sei_chain_delta_limit(')+extract(sei,'static uint32_t sei_chain_recovery_limit(')
tests=r'''
static uint32_t reference_period(uint32_t hz){
 uint32_t best=0;uint64_t err=UINT64_MAX;
 for(uint32_t n=2;n<=hz/5000000UL;n++){
  uint32_t high=(n+1)/2;
  if(high*1000<n*450 || high*1000>n*575)continue;
  if((uint64_t)hz>20000000ULL*n)continue;
  if((uint64_t)hz<=3ULL*128*16000*n)continue;
  uint64_t wanted=10000000ULL*n,e=wanted>hz?wanted-hz:hz-wanted;
  if(!best || e*best<err*n){best=n;err=e;}
 }
 return best;
}
int test(void){
 for(uint32_t hz=1000000;hz<=400000000;hz+=1000000){
  root_hz=hz;uint32_t got,clock;bool ok=sdm_clock_period(&clock,&got);
  uint32_t expected=reference_period(hz);
  if(got!=expected || clock!=hz || ok!=(expected!=0))return 1;
  cases++;
 }
 for(uint32_t t=0;t<1024;t++){
  uint32_t v=t?t:1;if(v<16)v+=8;if(v>16)v=16;
  if(sei_chain_delta_limit(t)!=(131072U*50*v)/16000+128)return 2;
  v=t>160?160:t;v+=8;uint32_t limit=(131072U*50*v)/16000+128;
  if(limit>65535)limit=65535;
  if(sei_chain_recovery_limit(t)!=limit)return 3;
  cases+=2;
 }
 for(uint32_t ch=0;ch<4;ch++){
  if(SEI_CHAIN_STATE_CHANNEL_BIT(SEI_CHAIN_STATE_RX_DESC0_SHIFT,ch)!=(1UL<<ch))return 4;
  if(SEI_CHAIN_STATE_CHANNEL_BIT(SEI_CHAIN_STATE_RX_DESC1_SHIFT,ch)!=(1UL<<(4+ch)))return 5;
  if(SEI_CHAIN_STATE_CHANNEL_BIT(SEI_CHAIN_STATE_RX_CHANNEL_SHIFT,ch)!=(1UL<<(8+ch)))return 6;
  if(SEI_CHAIN_STATE_CHANNEL_BIT(SEI_CHAIN_STATE_UART_SHIFT,ch)!=(1UL<<(12+ch)))return 7;
  cases+=4;
 }
 if(SDM_ZERO_MAX_ABS_COUNT!=(SDM_NATIVE_FULL_SCALE*100000ULL+16777215ULL)/16777216ULL)return 8;
 if(SDM_ZERO_MAX_SPAN_COUNT!=(SDM_NATIVE_FULL_SCALE*50000ULL+16777215ULL)/16777216ULL)return 9;
 cases+=2;return 0;
}
'''
folder=Path(tempfile.mkdtemp(prefix='numeric_policy_'));(folder/'test.c').write_text(prefix+policy+'\n'+state+production+tests,encoding='utf-8')
gcc=ROOT.parents[2]/'toolchains/rv32imac_zicsr_zifencei_multilib_b_ext-win/bin/riscv32-unknown-elf-gcc.exe'
subprocess.run([str(gcc),'-march=rv32im','-mabi=ilp32','-O2','-ffreestanding','-fno-builtin','-nostdlib','-I'+str(ROOT/'software/common/config'),'-Wl,-Ttext=0x10000,-e,test',str(folder/'test.c'),'-o',str(folder/'test.elf')],check=True)
u=Uc(UC_ARCH_RISCV,UC_MODE_RISCV32);u.mem_map(0,0x220000);u.mem_map(0x400000,0x100000)
with (folder/'test.elf').open('rb') as stream:
 elf=ELFFile(stream)
 for seg in elf.iter_segments():
  if seg['p_type']=='PT_LOAD':u.mem_write(seg['p_vaddr'],seg.data())
 symbols={s.name:s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()}
u.reg_write(UC_RISCV_REG_SP,0x4ffff0);u.reg_write(UC_RISCV_REG_RA,0x200000);u.reg_write(UC_RISCV_REG_GP,symbols['__global_pointer$'])
u.emu_start(symbols['test'],0x200000,count=50000000)
failure=u.reg_read(UC_RISCV_REG_A0);cases=int.from_bytes(u.mem_read(symbols['cases'],4),'little')
report=dict(passed=failure==0 and cases==2466,failure=failure,cases=cases,scope='Production clock selector, encoder bounds, diagnostic layout and calibration limits versus original equations; no hardware timing proof')
print(json.dumps(report,indent=2));out=ROOT/'build/validation/numeric_policy_validation.json';out.parent.mkdir(parents=True,exist_ok=True);out.write_text(json.dumps(report,indent=2),encoding='utf-8')
if not report['passed']:raise SystemExit(1)
