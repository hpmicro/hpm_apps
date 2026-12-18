"""Run the real SEI first-frame startup gate on RV32 with IRQ/DMA mocks.
Checks stable diagnostic states and foreground/ISR exclusion; no hardware.
"""
from pathlib import Path
import re,json,subprocess,tempfile
from unicorn import Uc,UC_ARCH_RISCV,UC_MODE_RISCV32
from unicorn.riscv_const import UC_RISCV_REG_SP,UC_RISCV_REG_RA,UC_RISCV_REG_A0,UC_RISCV_REG_GP
from elftools.elf.elffile import ELFFile
ROOT=Path(__file__).resolve().parents[1]
s=(ROOT/'software/core1/motor/drivers/motor_sei_drv.c').read_text(encoding='utf-8')
h=(ROOT/'software/core1/motor/drivers/motor_sei_drv.h').read_text(encoding='utf-8')
a=s.index('bool motor_sei_dma_chain_wait_first_samples(');b=s.index('{',a);depth=1;i=b+1
while depth:depth+=(s[i]=='{')-(s[i]=='}');i+=1
production=s[a:i]
enum=re.search(r'typedef enum \{[^}]*\} sei_chain_startup_status_t;',h,re.S)[0]
prefix=r'''
#include <stdint.h>
#include <stdbool.h>
#include "motor_control_config.h"
#define CSR_MSTATUS_MIE_MASK 8U
typedef struct {bool dma_chain_sample_valid;} sei_ctx_t;
static sei_ctx_t sei_ctx_motor0,sei_ctx_motor1,sei_ctx_motor2,sei_ctx_motor3;
static bool sei_dma_chain_started;
static uint32_t g_sei_dma_chain_error,g_sei_dma_chain_startup_status,g_sei_dma_chain_first_valid_mask;
static uint32_t irq,locks,unlocks,delays,consumes,race,cases,inject_error,ready_at;
static uint32_t disable_global_irq(uint32_t mask){uint32_t saved=irq;irq&=~mask;locks++;return saved;}
static void enable_global_irq(uint32_t saved){irq=saved;unlocks++;}
static void motor_sei_dma_bench_service(void){
 if(irq & CSR_MSTATUS_MIE_MASK)race++;
 consumes++;
 if(inject_error)g_sei_dma_chain_error=inject_error;
 if(ready_at && consumes>=ready_at)sei_ctx_motor0.dma_chain_sample_valid=sei_ctx_motor1.dma_chain_sample_valid=true;
}
static void board_delay_us(uint32_t us){if(!(irq & CSR_MSTATUS_MIE_MASK) || us!=MOTOR_STARTUP_POLL_INTERVAL_US)race++;delays++;}
'''
tests=r'''
static void reset(void){
 sei_dma_chain_started=true;g_sei_dma_chain_error=0;g_sei_dma_chain_startup_status=SEI_CHAIN_STARTUP_NOT_REQUESTED;
 g_sei_dma_chain_first_valid_mask=0;irq=CSR_MSTATUS_MIE_MASK;locks=unlocks=delays=consumes=race=inject_error=ready_at=0;
 sei_ctx_motor0.dma_chain_sample_valid=sei_ctx_motor1.dma_chain_sample_valid=sei_ctx_motor2.dma_chain_sample_valid=sei_ctx_motor3.dma_chain_sample_valid=false;
}
#define CHECK(x,n) do{if(!(x))return n;}while(0)
int test(void){
 CHECK(SEI_CHAIN_STARTUP_NOT_REQUESTED==0 && SEI_CHAIN_STARTUP_WAITING==1 && SEI_CHAIN_STARTUP_PASSED==2 && SEI_CHAIN_STARTUP_TIMEOUT==3 && SEI_CHAIN_STARTUP_ERROR==4,1);
 reset();sei_dma_chain_started=false;CHECK(!motor_sei_dma_chain_wait_first_samples(1,100),2);CHECK(g_sei_dma_chain_startup_status==4 && !locks && irq==8,3);cases++;
 reset();CHECK(!motor_sei_dma_chain_wait_first_samples(0,100),4);CHECK(g_sei_dma_chain_startup_status==4 && !consumes,5);cases++;
 reset();CHECK(!motor_sei_dma_chain_wait_first_samples(16,100),6);CHECK(g_sei_dma_chain_startup_status==4 && !consumes,7);cases++;
 reset();inject_error=7;CHECK(!motor_sei_dma_chain_wait_first_samples(1,100),8);CHECK(g_sei_dma_chain_startup_status==4 && locks==1 && unlocks==1 && irq==8 && !race,9);cases++;
 reset();sei_ctx_motor0.dma_chain_sample_valid=true;CHECK(motor_sei_dma_chain_wait_first_samples(1,100),10);CHECK(g_sei_dma_chain_startup_status==2 && g_sei_dma_chain_first_valid_mask==1 && locks==unlocks && irq==8 && !delays && !race,11);cases++;
 reset();sei_ctx_motor3.dma_chain_sample_valid=true;CHECK(motor_sei_dma_chain_wait_first_samples(8,100),12);CHECK(g_sei_dma_chain_first_valid_mask==8 && !race,13);cases++;
 reset();CHECK(!motor_sei_dma_chain_wait_first_samples(1,20),14);CHECK(g_sei_dma_chain_startup_status==3 && consumes==2 && delays==2 && locks==unlocks && irq==8 && !race,15);cases++;
 reset();CHECK(!motor_sei_dma_chain_wait_first_samples(1,0),16);CHECK(g_sei_dma_chain_startup_status==3 && !locks && !delays,17);cases++;
 reset();irq=0;sei_ctx_motor0.dma_chain_sample_valid=true;CHECK(motor_sei_dma_chain_wait_first_samples(1,100),18);CHECK(irq==0 && locks==unlocks && !race,19);cases++;
 reset();sei_ctx_motor1.dma_chain_sample_valid=true;CHECK(motor_sei_dma_chain_wait_first_samples(2,100),20);CHECK(!sei_ctx_motor0.dma_chain_sample_valid && g_sei_dma_chain_first_valid_mask==2 && !race,21);cases++;
 reset();ready_at=2;CHECK(motor_sei_dma_chain_wait_first_samples(3,100),22);CHECK(consumes==2 && delays==1 && locks==unlocks && g_sei_dma_chain_startup_status==2 && !race,23);cases++;
 return 0;
}
'''
folder=Path(tempfile.mkdtemp(prefix='sei_startup_'));(folder/'test.c').write_text(prefix+enum+production+tests,encoding='utf-8')
gcc=ROOT.parents[2]/'toolchains/rv32imac_zicsr_zifencei_multilib_b_ext-win/bin/riscv32-unknown-elf-gcc.exe'
subprocess.run([str(gcc),'-march=rv32im','-mabi=ilp32','-O1','-ffreestanding','-fno-builtin','-nostdlib','-I'+str(ROOT/'software/common/config'),'-Wl,-Ttext=0x10000,-e,test',str(folder/'test.c'),'-o',str(folder/'test.elf')],check=True)
u=Uc(UC_ARCH_RISCV,UC_MODE_RISCV32);u.mem_map(0,0x220000);u.mem_map(0x400000,0x100000)
with (folder/'test.elf').open('rb') as stream:
 elf=ELFFile(stream)
 for seg in elf.iter_segments():
  if seg['p_type']=='PT_LOAD':u.mem_write(seg['p_vaddr'],seg.data())
 symbols={s.name:s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()}
u.reg_write(UC_RISCV_REG_SP,0x4ffff0);u.reg_write(UC_RISCV_REG_RA,0x200000);u.reg_write(UC_RISCV_REG_GP,symbols['__global_pointer$']);u.emu_start(symbols['test'],0x200000,count=1000000)
failure=u.reg_read(UC_RISCV_REG_A0);cases=int.from_bytes(u.mem_read(symbols['cases'],4),'little')
report=dict(passed=failure==0 and cases==11,failure=failure,cases=cases,scope='Extracted first-frame gate with mocked DMA/IRQ: stable states, timeout/error restoration, physical masks, channel isolation; no hardware timing proof')
print(json.dumps(report,indent=2));out=ROOT/'build/validation/sei_startup_validation.json';out.parent.mkdir(parents=True,exist_ok=True);out.write_text(json.dumps(report,indent=2),encoding='utf-8')
if not report['passed']:raise SystemExit(1)
