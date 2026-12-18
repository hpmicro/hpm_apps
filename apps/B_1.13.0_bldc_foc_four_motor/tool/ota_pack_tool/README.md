# EtherCAT FoE OTA package

## Release files

Current application release: **1.35 / build 4** (SDK **1.13.0**).
Compilation and package integrity checks passed; new-board validation is pending.
`rs485_adc_update.bin` is the SHA-256 FoE package for `rs485_adc.bin`.
The legacy `demo.bin` and `update_sign.bin` aliases also match RS485+ADC.

The three lowercase BIN files in this directory are **raw application images**,
matching the original `demo.bin` workflow. Each contains Core0 and its matched
embedded Core1 image, with the linker's placeholder APP1 header and no bootuser.
Run `pack_ota.py` to produce the FoE upgrade package before uploading.

| File | Hardware |
|---|---|
| `rs485_adc.bin` | RS485 encoder + ADC current feedback |
| `rs485_sdm.bin` | RS485 encoder + SDM current feedback |
| `qei_adc.bin` | QEI encoder + ADC current feedback |

The delivered `rs485_sdm.bin` uses SDM-ready FOC interrupts
(`MOTOR_SDM_CONTROL_IRQ_ENABLE=1`), matching the current board test.
When rebuilding, the SDM mode follows the source switch or explicit
`--sdm-control-irq 0/1`; the public hardware filename remains unchanged.

`tool/build_release.py` refreshes the matching file only after image and
package checks pass. Single-profile builds refresh one file; `--variant all`
refreshes all three. Profiling, standalone bench and four-axis FAULT-link
variants stay under `release/` and do not overwrite these files.

For initial programming, use the corresponding
`release/<variant>/merge_bootuser_app1.bin` at mapped address `0x80000400`
(Flash offset `0x400`), or the existing ELF/J-Link workflow. The three files
above are inputs to the packaging step, not ready-to-upload FoE packages.

## Package a raw application image

Build the `core1` image first and regenerate `software/core0/generated/sec_core_img.c` as in
the normal dual-core build.  Then generate the **Flash/XIP APP1** SEGGER
project for `core0` and use its `demo.bin` to create the FoE package:

```powershell
cd C:\work\sdk_env_v1.13.0\hpm_apps\apps\bldc_foc_four_motor\tool\ota_pack_tool
python .\pack_ota.py 4 `
  rs485_adc.bin `
  update_sign.bin
```

Replace `rs485_adc.bin` with `rs485_sdm.bin` or `qei_adc.bin` for the other
hardware configurations. Keep the input filename and output filename different.

`4` selects SHA-256, matching the reference EtherCAT bootuser flow.
Upload the resulting `update_sign.bin` through EtherCAT FoE.  The script
removes the 92-byte placeholder APP header emitted by the linker and rebuilds
it with image length, version, and SHA-256, so the bootuser can verify and
jump to the image at APP1 offset `0x43000`.

For an initial factory image only, append the bootuser arguments to also make
the optional combined J-Link burn file:

```powershell
python .\pack_ota.py 4 <app-demo.bin> update_sign.bin 0 <bootuser-demo.bin>
```

For a blank MCU it is sufficient to program the bootuser `demo.bin` by
J-Link.  It starts FoE recovery when APP1 is empty; `update_sign.bin` then
installs the first APP.  Bootuser itself is not part of an EtherCAT update and
must be updated with J-Link.
