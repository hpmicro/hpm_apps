"""Generate SES projects and build matched release images. No hardware access."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
# Use the same named selectors as the shared source headers.
PROFILES = {
    "qei_adc": ("BLDC_FOC_MOTOR_PROFILE_WILDFIRE", "MOTOR_CURRENT_FEEDBACK_ADC"),
    "qei_sdm": ("BLDC_FOC_MOTOR_PROFILE_WILDFIRE", "MOTOR_CURRENT_FEEDBACK_SDM"),
    "rs485_adc": ("BLDC_FOC_MOTOR_PROFILE_SH60_RS485", "MOTOR_CURRENT_FEEDBACK_ADC"),
    "rs485_sdm": ("BLDC_FOC_MOTOR_PROFILE_SH60_RS485", "MOTOR_CURRENT_FEEDBACK_SDM"),
}
# QEI+SDM is software-configurable; keep the three existing distribution BINs.
DISTRIBUTION_PROFILES = {"qei_adc", "rs485_adc", "rs485_sdm"}


def read_release_identity():
    """Read the shared firmware header; reject mismatched release identifiers."""
    text = (ROOT / "software/common/config/firmware_version.h").read_text(encoding="utf-8")
    def numeric(name):
        match = re.search(r"^#define\s+" + name + r"\s+\(?(0x[0-9A-Fa-f]+|[0-9]+)[UuLl]*\)?\s*$", text, re.M)
        if not match:
            raise ValueError(f"Cannot read {name} from firmware_version.h")
        return int(match.group(1), 0)
    core0, core1 = numeric("CORE0_FW_VERSION"), numeric("CORE1_FW_VERSION")
    if core0 != core1:
        raise ValueError("Core0/Core1 release versions must match")
    release = f"{(core0 >> 8) & 0xFF:X}.{core0 & 0xFF:02X}"
    identifier = re.search(r'^#define\s+FW_RELEASE_ID\s+"([^"]+)"\s*$', text, re.M)
    if not identifier or identifier.group(1) != f"FOUR-AXIS-{release}":
        raise ValueError("FW_RELEASE_ID does not match the encoded firmware version")
    return release, numeric("FW_BUILD_ID")


def publish_application_bin(profile, application):
    """Export raw application BINs for the separate OTA packaging step."""
    if profile not in PROFILES:
        raise ValueError(f"Unknown hardware profile: {profile}")
    destination = ROOT / "tool/ota_pack_tool" / f"{profile}.bin"
    shutil.copy2(application, destination)
    return destination


def run(argv, cwd, log):
    log.parent.mkdir(parents=True, exist_ok=True)
    print("Building:", log.stem, flush=True)
    with log.open("w", encoding="utf-8") as stream:
        result = subprocess.run(argv, cwd=cwd, stdout=stream, stderr=subprocess.STDOUT)
    if result.returncode:
        print(log.read_text(encoding="utf-8", errors="replace")[-12000:])
        raise SystemExit(f"Failed; see {log}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--variant", choices=[*PROFILES, "all"], default="rs485_adc")
    parser.add_argument("--sdk-base", type=Path,
                        default=Path(os.environ["HPM_SDK_BASE"]) if os.environ.get("HPM_SDK_BASE") else ROOT.parents[2] / "hpm_sdk")
    parser.add_argument("--embuild", help="Optional explicit SES emBuild.exe")
    parser.add_argument("--toolchain-path", help="GNU path needed only for SDK project generation")
    parser.add_argument("--pwm-fault-link-all", type=int, choices=(0, 1), default=None,
                        help="Override source macro; otherwise use motor_axis_policy.h")
    parser.add_argument("--sdm-control-irq", type=int, choices=(0, 1), default=None,
                        help="0: PWM FOC; 1: SDM-ready FOC with PWM deadline guard")
    parser.add_argument("--isr-timing", type=int, choices=(0, 1), default=0,
                        help="Optional ISR profiling; production defaults to 0")
    parser.add_argument("--standalone-test", action="store_true",
                        help="Bench only: standalone diagnostics, disabled commands unless --standalone-motion")
    parser.add_argument("--standalone-motion", action="store_true",
                        help="Explicitly permit the bounded bench motion sequence")
    args = parser.parse_args()
    if args.standalone_motion and not args.standalone_test:
        parser.error("--standalone-motion requires --standalone-test")
    if args.standalone_test and args.variant != "rs485_sdm":
        parser.error("Standalone fixture is validated only for rs485_sdm")
    if args.sdm_control_irq is None:
        config = (ROOT / "software/common/config/motor_current_config.h").read_text(encoding="utf-8")
        setting = re.search(r"^#define MOTOR_SDM_CONTROL_IRQ_ENABLE\s+([01])\s*$", config, re.M)
        if not setting:
            parser.error("Cannot read MOTOR_SDM_CONTROL_IRQ_ENABLE; use explicit override")
        args.sdm_control_irq = int(setting.group(1))
    if args.pwm_fault_link_all is None:
        policy = (ROOT / "software/common/config/motor_axis_policy.h").read_text(encoding="utf-8")
        setting = re.search(r"^#define MOTOR_PWM_FAULT_LINK_ALL_ENABLE\s+\(?([01])\)?\s*$", policy, re.M)
        if not setting:
            parser.error("Cannot read MOTOR_PWM_FAULT_LINK_ALL_ENABLE; use explicit override")
        args.pwm_fault_link_all = int(setting.group(1))
    sdk = args.sdk_base.resolve()
    # This application resides under hpm_apps/apps; use its matching board,
    # even when the SDK lives in a different checkout or environment.
    boards = ROOT.parents[1] / "boards"
    helper = ROOT / "tool/build/hpm_ses_build.py"
    common = [sys.executable, str(helper), "build", "--repo", str(ROOT),
              "--sdk-base", str(sdk), "--board", "hpm6e00evk_motor_four",
              "--board-search-path", str(boards), "--build-type", "release",
              "--ses-config", "Release", "--ses-configs", "both"]
    if args.embuild:
        common += ["--embuild", args.embuild]
    if args.toolchain_path:
        common += ["--toolchain-path", args.toolchain_path]
    # End with the default image so generated/sec_core_img.c also matches it.
    variants = ["qei_adc", "qei_sdm", "rs485_sdm", "rs485_adc"] if args.variant == "all" else [args.variant]
    release_version, build_id = read_release_identity()
    report = {"sdk": "1.13.0", "release": release_version, "build_id": build_id, "pwm_fault_link_all_enable": args.pwm_fault_link_all, "validation_scope": "compile_and_image_checks_only", "hardware_validation": "pending", "variants": {}}

    report["sdm_control_irq_enable"] = args.sdm_control_irq
    report["isr_timing_enable"] = args.isr_timing
    report["standalone_test_enable"] = int(args.standalone_test)
    report["standalone_motion_enable"] = int(args.standalone_motion)

    def build(variant, core, defines=()):
        folder = ROOT / "build" / variant
        out = folder / core
        cmd = common + ["--source-dir", f"software/{core}", "--hpm-build-type",
                        "sec_core_img" if core == "core1" else "flash_xip",
                        "--build-dir", str(out), "--manifest", str(folder / f"{core}_manifest.json")]
        for define in defines:
            cmd += ["--define", define]
        run(cmd, ROOT, folder / f"{core}.log")
        project = next((out / "segger_embedded_studio").glob("*.emProject"))
        configurations = {c.get("Name") for c in ET.parse(project).getroot().findall("configuration")}
        if not {"Debug", "Release"} <= configurations:
            raise SystemExit(f"Missing SES configuration: {project}")
        dest = ROOT / "release" / variant / core
        dest.mkdir(parents=True, exist_ok=True)
        for ext in ("bin", "elf", "map"):
            files = list((out / "segger_embedded_studio/Output/Release/Exe").glob(f"*.{ext}"))
            if len(files) != 1:
                raise SystemExit(f"Expected exactly one {ext} output: {files}")
            shutil.copy2(files[0], dest / f"{core}.{ext}")
        return dest

    boot = build("boot", "bootuser") / "bootuser.bin"
    for variant in variants:
        public_profile = variant
        profile, current = PROFILES[variant]
        adc = current == "MOTOR_CURRENT_FEEDBACK_ADC"
        defines = [f"BLDC_FOC_MOTOR_PROFILE_SOURCE_OVERRIDE={profile}",
                   f"MOTOR_CURRENT_FEEDBACK_SELECTED={current}",
                   f"MOTOR_PWM_FAULT_LINK_ALL_ENABLE={args.pwm_fault_link_all}",
                   f"MOTOR_SDM_CONTROL_IRQ_ENABLE={args.sdm_control_irq}",
                   f"ENABLE_ISR_TIMING={args.isr_timing}",
                   f"MOTOR_STANDALONE_TEST_ENABLE={int(args.standalone_test)}",
                   f"MOTOR_STANDALONE_TEST_MOTION_ENABLE={int(args.standalone_motion)}"]
        if args.pwm_fault_link_all:
            variant += "_pwm_fault_link_all"
        if args.sdm_control_irq:
            variant += "_sdm_irq"
        if args.isr_timing:
            variant += "_isr_timing"
        if args.standalone_test:
            variant += "_standalone_test"
            if args.standalone_motion:
                variant += "_motion"
        core1 = build(variant, "core1", defines) / "core1.bin"
        core0 = build(variant, "core0", defines) / "core0.bin"
        # Constructor registration runs before main/console initialization.
        # Reject capacity overflow offline instead of discovering it on a board.
        monitor_config = (ROOT / "software/core0/monitor/monitor_config.h").read_text(encoding="utf-8")
        capacity_match = re.search(r"^#define MONITOR_CHANNEL_MAXCOUNT\s+\((\d+)U?\)", monitor_config, re.M)
        if not capacity_match:
            raise SystemExit("Cannot validate Monitor registry capacity")
        registry_capacity = int(capacity_match.group(1))
        map_text = core0.with_suffix(".map").read_text(encoding="utf-8", errors="replace")
        # Four axes share motor0/ADC3 completion; the other ADCs are DMA-only.
        core1_map = core1.with_suffix(".map").read_text(encoding="utf-8", errors="replace")
        adc_isrs = sorted(set(re.findall(r"\bisr_adc_motor\d+\b", core1_map)))
        expected_adc_isrs = ["isr_adc_motor0"] if adc else []
        if adc_isrs != expected_adc_isrs:
            raise SystemExit(f"Unexpected current-control ADC ISR entries: {adc_isrs}; expected {expected_adc_isrs}")
        registry_entries = len(set(re.findall(r"__register_monitor_[A-Za-z0-9_]+", map_text)))
        if not 0 < registry_entries <= registry_capacity:
            raise SystemExit(f"Monitor constructor registry overflow: {registry_entries}/{registry_capacity}")
        data0, data1 = core0.read_bytes(), core1.read_bytes()
        offset = data0.find(data1)
        if offset < 0:
            raise SystemExit(f"Core1 image does not match Core0: {variant}")
        if len(data0) > 0x100000:
            raise SystemExit("APP1 slot exceeded")
        output = core0.parent.parent
        run([sys.executable, str(ROOT / "tool/ota_pack_tool/pack_ota.py"), "4",
             str(core0), str(output / "update_sign.bin"), "0", str(boot)],
            output, ROOT / "build" / variant / "package.log")
        package = (output / "update_sign.bin").read_bytes()
        magic, touch, device, length = struct.unpack_from("<IIII", package)
        if (magic, touch, length) != (0xbeaf5aa5, 0xa5a55a5a, len(package) - 92):
            raise SystemExit("Invalid OTA header")
        if package[28:60] != hashlib.sha256(package[92:]).digest() or package[92:] != data0[92:]:
            raise SystemExit("Invalid OTA SHA-256 or payload")
        merged = (output / "merge_bootuser_app1.bin").read_bytes()
        if merged[:boot.stat().st_size] != boot.read_bytes() or merged[0x42c00:] != package:
            raise SystemExit("Invalid merged boot/APP1 placement")
        # Bench/profiling and alternative fault-policy builds must not
        # overwrite the three production application files.
        distribution = None
        if public_profile in DISTRIBUTION_PROFILES and not (args.standalone_test or args.isr_timing or args.pwm_fault_link_all):
            distribution = publish_application_bin(public_profile, core0)
        report["variants"][variant] = {
            "result": "passed", "adc_control_isrs": adc_isrs, "monitor_registry_entries": registry_entries,
            "monitor_registry_capacity": registry_capacity, "core1_embedded_offset": offset,
            "core0_size": len(data0), "core1_size": len(data1),
            "ota_sha256_verified": True, "merged_app1_verified": True,
            "artifacts": {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest()
                          for p in sorted(output.rglob("*")) if p.is_file()}}
        if distribution:
            report["variants"][variant]["application_bin"] = str(distribution.relative_to(ROOT))
            report["variants"][variant]["application_sha256"] = hashlib.sha256(distribution.read_bytes()).hexdigest()
    report_name = "validation_pwm_fault_link_all" if args.pwm_fault_link_all else "validation"
    if args.sdm_control_irq:
        report_name += "_sdm_irq"
    if args.isr_timing:
        report_name += "_isr_timing"
    if args.standalone_test:
        report_name += "_standalone_test"
        if args.standalone_motion:
            report_name += "_motion"
    (ROOT / "release" / (report_name + ".json")).write_text(json.dumps(report, indent=2), encoding="utf-8")
    print("Release compilation and image verification passed; no board was accessed.")


if __name__ == "__main__":
    os.environ.setdefault("PYTHONDONTWRITEBYTECODE", "1")
    main()
