"""Execute linked Monitor constructors on RV32 emulation; no hardware access.

Requires pyelftools and unicorn in the caller's Python environment.
"""
from pathlib import Path
import argparse
import hashlib
import json
import re

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32, UC_HOOK_CODE, UC_HOOK_MEM_INVALID
from unicorn.riscv_const import UC_RISCV_REG_SP, UC_RISCV_REG_RA, UC_RISCV_REG_GP, UC_RISCV_REG_TP

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--variant", default="rs485_sdm_sdm_irq")
args = parser.parse_args()
path = ROOT / "release" / args.variant / "core0/core0.elf"
u = Uc(UC_ARCH_RISCV, UC_MODE_RISCV32)
for address, size in ((0, 0x80000), (0x200000, 0x80000),
                      (0x1200000, 0x100000), (0x80000000, 0x400000)):
    u.mem_map(address, size)
with path.open("rb") as stream:
    elf = ELFFile(stream)
    for segment in elf.iter_segments():
        if segment["p_type"] == "PT_LOAD" and segment["p_filesz"]:
            u.mem_write(segment["p_vaddr"], segment.data())
    symbols = {s.name: (s["st_value"], s["st_size"])
               for s in elf.get_section_by_name(".symtab").iter_symbols()}
constructors = sorted(name for name in symbols if name.startswith("__register_monitor_"))
count_address = next(v[0] for k, v in symbols.items() if k.endswith("_monitor_registry_count"))
registry_address, registry_size = next(v for k, v in symbols.items() if k.endswith("_monitor_registry"))
config = (ROOT / "software/core0/monitor/monitor_config.h").read_text(encoding="utf-8")
capacity = int(re.search(r"#define MONITOR_CHANNEL_MAXCOUNT\s+\((\d+)U?\)", config)[1])
assert 0 < len(constructors) <= capacity
assert registry_size % capacity == 0
entry_size = registry_size // capacity
sentinel = b"\xA5" * 16
u.mem_write(registry_address + registry_size, sentinel)
u.reg_write(UC_RISCV_REG_GP, symbols["__global_pointer$"][0])
u.reg_write(UC_RISCV_REG_TP, symbols["__thread_pointer$"][0])

def invoke(name):
    u.reg_write(UC_RISCV_REG_SP, 0x23ff00)
    u.reg_write(UC_RISCV_REG_RA, 0x70000)
    u.emu_start(symbols[name][0], 0x70000, count=10000)

def invalid(uc, access, address, size, value, data):
    print(f"Unmapped memory {address:#x}, size={size}, constructor={name}", flush=True)
    return False
u.hook_add(UC_HOOK_MEM_INVALID, invalid)

for index, name in enumerate(constructors, 1):
    invoke(name)
    assert int.from_bytes(u.mem_read(count_address, 4), "little") == index, name
assert bytes(u.mem_read(registry_address + registry_size, 16)) == sentinel
entries = [bytes(u.mem_read(registry_address + i * entry_size, entry_size))
           for i in range(len(constructors))]
assert all(any(entry) for entry in entries)

# Fill the remaining slots with a real constructor to exercise the last valid
# index as well. This is a capacity test, not a channel-discovery scenario.
for index in range(len(constructors) + 1, capacity + 1):
    invoke(constructors[0])
    assert int.from_bytes(u.mem_read(count_address, 4), "little") == index
assert bytes(u.mem_read(registry_address + registry_size, 16)) == sentinel

# The same binary must take its overflow path at full capacity, without
# touching the registry. Stop on printf before its hardware-dependent backend.
u.mem_write(count_address, capacity.to_bytes(4, "little"))
before = bytes(u.mem_read(registry_address, registry_size))
overflow = []
printf_address = symbols["printf"][0]
def stop_on_printf(uc, address, size, data):
    if address == printf_address:
        overflow.append(True)
        uc.emu_stop()
hook = u.hook_add(UC_HOOK_CODE, stop_on_printf)
invoke(constructors[0])
u.hook_del(hook)
assert overflow and bytes(u.mem_read(registry_address, registry_size)) == before
report = {"passed": True, "variant": args.variant, "constructors_executed": len(constructors),
          "capacity": capacity, "last_valid_slot_verified": True, "overflow_path_verified": True,
          "elf_sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
          "scope": "Linked production RV32 constructors, zeroed registry and RAM; not complete C startup or hardware validation"}
(ROOT / "build/validation").mkdir(parents=True, exist_ok=True)
(ROOT / "build/validation" / ("monitor_registry_validation_" + args.variant + ".json")).write_text(
    json.dumps(report, indent=2) + "\n", encoding="utf-8")
print(json.dumps(report, indent=2))
