"""Offline RV32 test of extracted production SDM interrupt/guard logic.
Requires Unicorn and pyelftools; mocks registers and the shared FOC body.
No board access and no timing/peripheral-model validation.
"""
from pathlib import Path
import hashlib
import re
import json
import subprocess
import tempfile
import argparse

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--axis-count", type=int, choices=range(1, 5), default=4)
args = parser.parse_args()

ROOT = Path(__file__).resolve().parents[1]
from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32
from unicorn.riscv_const import UC_RISCV_REG_SP, UC_RISCV_REG_RA, UC_RISCV_REG_A0, UC_RISCV_REG_GP
from elftools.elf.elffile import ELFFile

path = ROOT / "software/core1/motor/drivers/motor_drv_sdm.c"
source = path.read_text(encoding="utf-8")
start = source.index("#if MOTOR_CONTROL_TICK_USES_SDM\nstatic volatile bool")
end = source.index("#if SDM_M0_MONITOR_ENABLE", start)
macro_start = source.index("#define SDM_CONTROL_READY_IRQ_MASK")
macro_end = source.index("\n\n", macro_start)
production = source[macro_start:macro_end] + "\n" + source[start:end]

mapping_start = source.index("#if SDM_M0_MONITOR_ENABLE")
mapping = source[mapping_start:start]
prefix = r'''
#include <stdint.h>
#include <stdbool.h>
#define MOTOR_CONTROL_TICK_USES_SDM 1
#define MOTOR_AXIS_COUNT 4U
#define SDM_M0_MONITOR_ENABLE 1
#include "motor_hardware_config.h"
#define SDM_CHANNELS_PER_MODULE 4U
#define SDM_INT_EN_CH0DRY_MASK 0x10U
#define SDM_INT_EN_CH1DRY_MASK 0x20U
#define SDM_INT_EN_CH2DRY_MASK 0x40U
#define SDM_INT_EN_CH3DRY_MASK 0x80U
#define SDM_CH_SDST_FIFO_DR_MASK 0x100U
#define SDM_CH_SDST_FILL_GET(s) ((s)&0xfU)
#define IRQn_SDM0 0
#define IRQn_SDM1 1
#define SDK_DECLARE_EXT_ISR_M(irq,fn)
typedef struct {uint32_t INT_EN,enabled,status[4];} SDM_Type;
static SDM_Type modules[2];
#define HPM_SDM0 (&modules[0])
#define HPM_SDM1 (&modules[1])
static uint32_t foc_calls,case_count;
static uint32_t injected_faults;
static uint32_t plic_enabled[2];
static void intc_m_disable_irq(uint32_t n){plic_enabled[n]=0;}
static void intc_m_enable_irq(uint32_t n){plic_enabled[n]=1;}
static struct {uint32_t axis_fault_mask;} shared;
#define motor_ipc_shm_get() (&shared)
static struct {uint32_t interrupts,ready_mask,completed,deadline_fallbacks,required_mask;} g_sdm_control_irq_diag;
static void sdm_enable_module_interrupt(SDM_Type *p,bool en){p->enabled=en;}
static uint32_t sdm_get_channel_filter_status(SDM_Type *p,uint8_t ch){return p->status[ch];}
static void intc_m_enable_irq_with_priority(uint32_t irq,uint32_t priority){(void)irq;(void)priority;}
static void motor_control_tick(void){
    foc_calls++;
    shared.axis_fault_mask |= injected_faults;injected_faults=0;
    for(uint32_t m=0;m<2;m++)for(uint32_t ch=0;ch<4;ch++)modules[m].status[ch]=0;
}
'''
tests = r'''
static void set_ready(uint32_t i){modules[i<4?1:0].status[3-(i&3)]=0x101U;}
static void reset(void){
    foc_calls=0;shared.axis_fault_mask=0;injected_faults=0;
    for(uint32_t m=0;m<2;m++){modules[m].INT_EN=0;for(uint32_t ch=0;ch<4;ch++)modules[m].status[ch]=0;}
    motor_sdm_control_irq_enable();
}
int test(void){
    /* Every partial set must wait, preserve FIFO evidence, and fall back at
     * the deadline. All-ready must run once and skip the deadline FOC. */
    for(uint32_t mask=0;mask<256;mask++){
        reset();
        for(uint32_t i=0;i<8;i++)if(mask&(1U<<i))set_ready(i);
        isr_sdm0_motor_control();
        if(foc_calls!=(mask==255))return 1;
        if(mask==255){isr_sdm1_motor_control();if(foc_calls!=1)return 12;}
        if(mask!=255){
            if(g_sdm_control_irq_diag.ready_mask!=mask)return 2;
            for(uint32_t i=0;i<8;i++)if(mask&(1U<<i)){
                SDM_Type *p=&modules[i<4?1:0];uint32_t ch=3-(i&3);
                if(p->status[ch]!=0x101U || !(p->INT_EN&(0x10U<<ch)))return 3;
            }
        }
        motor_sdm_control_deadline();
        if(foc_calls!=1 || g_sdm_control_irq_diag.deadline_fallbacks!=(mask!=255))return 4;
        if(modules[0].INT_EN!=0xf0 || modules[1].INT_EN!=0xf0)return 5;
        if(!modules[0].enabled || !modules[1].enabled)return 6;
        /* Pending PLIC delivery with no new FIFO must not run FOC again. */
        isr_sdm1_motor_control();if(foc_calls!=1)return 7;
        for(uint32_t i=0;i<8;i++)set_ready(i);
        isr_sdm1_motor_control();if(foc_calls!=2)return 8;
        motor_sdm_control_deadline();if(foc_calls!=2)return 9;
        case_count++;
    }
    /* All 8! arrival orders with actual PLIC delivery masking; partial
     * modules conservatively fall back at the deadline. */
    for(uint32_t permutation=0;permutation<40320;permutation++){
        reset();uint32_t remaining=255,code=permutation;
        for(uint32_t step=0;step<8;step++){
            uint32_t count=8-step,selected=code%count;code/=count;
            uint32_t i=0;for(;i<8;i++)if(remaining&(1U<<i)){if(!selected)break;selected--;}
            remaining&=~(1U<<i);set_ready(i);
            uint32_t module=i<4?1:0;
            if(plic_enabled[module]) {
                if(module)isr_sdm1_motor_control();else isr_sdm0_motor_control();
            }
            if(foc_calls>1 || (step<7 && foc_calls))return 10;
        }
        uint32_t expected_fallback = !foc_calls;
        motor_sdm_control_deadline();
        if(foc_calls!=1 || g_sdm_control_irq_diag.deadline_fallbacks!=expected_fallback)return 11;
        case_count++;
    }
    /* Every terminal-axis subset against every channel-ready subset. */
    for(uint32_t faults=0;faults<16;faults++)for(uint32_t ready=0;ready<256;ready++){
        reset();shared.axis_fault_mask=faults;
        uint32_t required=0;
        for(uint32_t axis=0;axis<4;axis++)if(!(faults&(1U<<axis)))required|=3U<<(2*axis);
        motor_sdm_control_deadline();foc_calls=0;
        for(uint32_t i=0;i<8;i++){
            uint32_t mask=0x10U<<(3-(i&3));
            if(!!(modules[i<4?1:0].INT_EN&mask)!=!!(required&(1U<<i)))return 13;
            if(ready&(1U<<i))set_ready(i);
        }
        isr_sdm0_motor_control();
        uint32_t expected=required && ((ready&required)==required);
        if(foc_calls!=expected || g_sdm_control_irq_diag.required_mask!=required)return 14;
        motor_sdm_control_deadline();if(foc_calls!=1)return 15;
        case_count++;
    }
    /* DR with an empty FIFO is masked, not accepted, and reaches deadline. */
    for(uint32_t missing=0;missing<8;missing++){
        reset();for(uint32_t i=0;i<8;i++)set_ready(i);
        SDM_Type *p=&modules[missing<4?1:0];uint32_t ch=3-(missing&3);
        p->status[ch]=0x100;
        isr_sdm0_motor_control();
        if(foc_calls || !(p->INT_EN&(0x10U<<ch)) || p->status[ch]!=0x100 || plic_enabled[0])return 16;
        motor_sdm_control_deadline();if(foc_calls!=1)return 17;
        case_count++;
    }
    /* First missing sample takes the guard path. Once that axis is latched
     * off, the remaining axes must resume ready-driven control next cycle. */
    for(uint32_t failed=0;failed<4;failed++){
        reset();
        for(uint32_t i=0;i<8;i++)if(i!=2*failed)set_ready(i);
        isr_sdm0_motor_control();if(foc_calls)return 18;
        injected_faults=1U<<failed;motor_sdm_control_deadline();
        if(foc_calls!=1 || shared.axis_fault_mask!=(1U<<failed))return 19;
        for(uint32_t i=0;i<8;i++)if(i/2!=failed)set_ready(i);
        isr_sdm1_motor_control();if(foc_calls!=2)return 20;
        motor_sdm_control_deadline();if(foc_calls!=2)return 21;
        case_count++;
    }
    return 0;
}
'''
expected_cases = 44684
if args.axis_count != 4:
    prefix = prefix.replace("#define MOTOR_AXIS_COUNT 4U", f"#define MOTOR_AXIS_COUNT {args.axis_count}U")
    tests = r'''
static void set_ready(uint32_t i){modules[i<4?1:0].status[3-(i&3)]=0x101U;}
int test(void){
    for(uint32_t faults=0;faults<(1U<<MOTOR_AXIS_COUNT);faults++){
        for(uint32_t ready=0;ready<256U;ready++){
            foc_calls=0;injected_faults=0;shared.axis_fault_mask=faults;
            for(uint32_t m=0;m<2;m++){modules[m].INT_EN=0;for(uint32_t ch=0;ch<4;ch++)modules[m].status[ch]=0;}
            motor_sdm_control_irq_enable();
            uint32_t required=0U;
            for(uint32_t a=0;a<MOTOR_AXIS_COUNT;a++)if(!(faults&(1U<<a)))required|=3U<<(a*2U);
            if(g_sdm_control_irq_diag.required_mask!=required)return 30;
            for(uint32_t i=0;i<8U;i++)if(ready&(1U<<i))set_ready(i);
            isr_sdm0_motor_control();isr_sdm1_motor_control();
            uint32_t expected=required && ((ready&required)==required);
            if(foc_calls!=expected)return 31;
            motor_sdm_control_deadline();
            if(foc_calls!=1U)return 32;
            if(g_sdm_control_irq_diag.deadline_fallbacks!=!expected)return 33;
            uint32_t masks[2]={0U,0U};
            for(uint32_t i=0;i<MOTOR_CURRENT_CHANNEL_COUNT;i++)if(required&(1U<<i))masks[i<4?1:0]|=0x10U<<(3U-(i&3U));
            if(modules[0].INT_EN!=masks[0] || modules[1].INT_EN!=masks[1])return 34;
            isr_sdm0_motor_control();isr_sdm1_motor_control();
            if(foc_calls!=1U)return 35;
            case_count++;
        }
    }
    return 0;
}
'''
    expected_cases = (1 << args.axis_count) * 256
folder = Path(tempfile.mkdtemp(prefix="sdm_irq_"))
(folder / "test.c").write_text(prefix + mapping + production + tests, encoding="utf-8")
gcc = ROOT.parents[2] / "toolchains/rv32imac_zicsr_zifencei_multilib_b_ext-win/bin/riscv32-unknown-elf-gcc.exe"
subprocess.run([str(gcc), "-march=rv32im", "-mabi=ilp32", "-O1", "-ffreestanding", "-fno-builtin", "-nostdlib",
                "-I" + str(ROOT / "software/common/config"), "-Wl,-Ttext=0x10000,-e,test", str(folder / "test.c"), "-o", str(folder / "test.elf")], check=True)
u = Uc(UC_ARCH_RISCV, UC_MODE_RISCV32)
u.mem_map(0, 0x220000)
u.mem_map(0x400000, 0x100000)
with (folder / "test.elf").open("rb") as stream:
    elf = ELFFile(stream)
    for segment in elf.iter_segments():
        if segment["p_type"] == "PT_LOAD":
            u.mem_write(segment["p_vaddr"], segment.data())
    symbols = {s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()}
u.reg_write(UC_RISCV_REG_SP, 0x4ffff0)
u.reg_write(UC_RISCV_REG_RA, 0x200000)
u.reg_write(UC_RISCV_REG_GP, symbols["__global_pointer$"])
u.emu_start(symbols["test"], 0x200000, count=400000000)
failure = u.reg_read(UC_RISCV_REG_A0)
count = int.from_bytes(u.mem_read(symbols["case_count"], 4), "little")
report = {"passed": failure == 0 and count == expected_cases, "failure": failure, "cases": count, "axis_count": args.axis_count,
          "production_sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
          "scope": "RV32 extracted production IRQ dispatch and deadline fallback; mocked registers/FOC; no hardware timing validation"}
(ROOT / "build/validation").mkdir(parents=True, exist_ok=True)
(ROOT / f"build/validation/sdm_control_irq_validation_{args.axis_count}axis.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
print(json.dumps(report, indent=2))
if not report["passed"]:
    raise SystemExit("SDM IRQ checks failed")
