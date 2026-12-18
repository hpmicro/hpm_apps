# Common dual-core code

This directory contains source shared by Core0 and Core1 only.

- `shared_mem/`: shared-memory layout, synchronisation protocol, and implementation.
- `config/`: product-wide feature switches used by both cores.

Core-specific code remains under `software/core0/` and `software/core1/`. Generated Core1 image source
remains at `software/core0/generated/sec_core_img.c`; it is produced by the Core1 build and must not be
edited manually.
