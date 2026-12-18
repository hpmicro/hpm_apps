"""Preprocess the shared selectors; no firmware build or hardware access.

Verify encoder/current independence, both SDM interrupt modes, unchanged
motor voltage policy, and rejection of obsolete/invalid configuration.
"""
from pathlib import Path
import argparse
import itertools
import subprocess

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_CPP = (ROOT.parents[2] / "toolchains" /
               "rv32imac_zicsr_zifencei_multilib_b_ext-win/bin/riscv32-unknown-elf-gcc.exe")
SOURCE = r'''
#include "motor_current_config.h"
#include "protection_config.h"
#if MOTOR_AXIS_COUNT != EXPECT_AXIS_COUNT
#error "Axis count override ignored"
#endif
#if MOTOR_ALL_AXIS_MASK != ((1U << EXPECT_AXIS_COUNT) - 1U)
#error "Axis readiness/protection mask differs from configured count"
#endif
#if MOTOR_CURRENT_FEEDBACK_SELECTED != EXPECT_CURRENT
#error "Current selector depends on encoder profile"
#endif
#if MOTOR_PROTECTION_BEFORE_ALIGNMENT != EXPECT_EARLY
#error "SDM startup must arm protection before alignment"
#endif
#if VBUS_UV_MV != EXPECT_UV || VBUS_OV_MV != EXPECT_OV
#error "Current feedback must not change motor voltage policy"
#endif
#if MOTOR_CONTROL_TICK_USES_SDM != EXPECT_IRQ
#error "SDM ready interrupt selection is inconsistent"
#endif
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cpp", type=Path, default=DEFAULT_CPP,
                        help="C preprocessor executable (SDK GCC by default)")
    args = parser.parse_args()
    command = [str(args.cpp), "-E", "-P", "-x", "c",
               "-I" + str(ROOT / "software/common/config"),
               "-I" + str(ROOT / "software/core0/protection"), "-"]
    profiles = [("BLDC_FOC_MOTOR_PROFILE_WILDFIRE", 18000, 35000),
                ("BLDC_FOC_MOTOR_PROFILE_SH60_RS485", 30000, 55000)]
    for axis_count in range(1, 5):
        for profile, uv, ov in profiles:
            for current in ("MOTOR_CURRENT_FEEDBACK_ADC", "MOTOR_CURRENT_FEEDBACK_SDM"):
                for irq in (0, 1):
                    sdm = current == "MOTOR_CURRENT_FEEDBACK_SDM"
                    definitions = {
                        "BLDC_FOC_MOTOR_PROFILE_SOURCE_OVERRIDE": profile,
                        "MOTOR_CURRENT_FEEDBACK_SELECTED": current,
                        "MOTOR_SDM_CONTROL_IRQ_ENABLE": irq,
                        "EXPECT_CURRENT": current,
                        "MOTOR_AXIS_COUNT": axis_count, "EXPECT_AXIS_COUNT": axis_count,
                        "EXPECT_EARLY": int(sdm or profile == profiles[1][0]),
                        "EXPECT_UV": uv, "EXPECT_OV": ov,
                        "EXPECT_IRQ": int(sdm and irq),
                    }
                    result = subprocess.run(command + [f"-D{k}={v}" for k, v in definitions.items()],
                                            input=SOURCE, text=True, capture_output=True)
                    if result.returncode:
                        raise SystemExit(f"{profile}/{current}/irq={irq}:\n{result.stderr}")
    for definition in ("MOTOR_AXIS_COUNT=0", "MOTOR_AXIS_COUNT=5",
                       "MOTOR_CURRENT_FEEDBACK_SELECTED=99",
                       "MOTOR_CURRENT_ADC_BOARD_VARIANT=0",
                       "MOTOR_SDM_CONTROL_IRQ_ENABLE=2",
                       "BLDC_FOC_MOTOR_PROFILE_SOURCE_OVERRIDE=99"):
        result = subprocess.run(command + [f"-D{definition}"],
                                input='#include "motor_current_config.h"\n',
                                text=True, capture_output=True)
        if result.returncode == 0:
            raise SystemExit(f"Invalid configuration accepted: {definition}")
    mapping_source = '#include "motor_hardware_config.h"\n'
    mapping_cases = 0
    for count in range(1, 5):
        for channels in itertools.permutations(range(4), count):
            flags = [f"-DMOTOR_AXIS_COUNT={count}"] + [
                f"-DBLDC_FOC_RS485_M{i}_SEI_CHANNEL={channel}"
                for i, channel in enumerate(channels)]
            result = subprocess.run(command + flags, input=mapping_source,
                                    text=True, capture_output=True)
            if result.returncode:
                raise SystemExit(f"Valid active channel map rejected: {channels}\n{result.stderr}")
            mapping_cases += 1
    for count, axis in ((2, 1), (3, 2), (4, 3)):
        flags = [f"-DMOTOR_AXIS_COUNT={count}",
                 f"-DBLDC_FOC_RS485_M{axis}_SEI_CHANNEL=0"]
        result = subprocess.run(command + flags, input=mapping_source,
                                text=True, capture_output=True)
        if result.returncode == 0:
            raise SystemExit(f"Duplicate active channel accepted: count={count}, axis={axis}")
    print(f"PASS: 32 selector/axis combinations, 6 invalid selectors; {mapping_cases} valid maps and 3 duplicate-map rejections")


if __name__ == "__main__":
    main()
