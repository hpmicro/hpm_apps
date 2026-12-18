# EtherCAT Master

## Verified Environment

- **SDK version**: 1.13.0
- **IDE**: SEGGER Embedded Studio 8.24

## Overview

This section is mainly based on the open-source EtherCAT master [CherryECAT](https://github.com/cherry-embedded/CherryECAT), demonstrating the EtherCAT master functionality running on HPMicro MCUs. Upstream API documentation: [CherryECAT API](https://cherryecat.readthedocs.io/zh-cn/latest/api.html).

## Feature

- ~ 4K ram, ~40K flash(24K + 16K shell cmd, including log)
- Asynchronous queue-based transfer (one transfer can carry multiple datagrams)
- Zero-copy technology: directly use enet tx/rx buffer to fill and parse ethercat data
- Support hot-plugging
	- Automatic scanning bus
	- Automatic updating slave information when the topology changes
- Support automatic monitoring slave status
- Support distributed clocks
- Support CANopen over EtherCAT(COE)
- Support File over EtherCAT(FOE)
- Support Ethernet over EtherCAT(EOE)
- Support Slave SII access
- Support Slave register access
- Support multi master
- **Minimum PDO cyclic time < 40 us (depends on master and slave hardware)**
- **DC jitter < 3us (depends on master and slave hardware)**
- Support ethercat cmd with shell, ref to IgH

The pic shows dc jitter < 3us (hpm6800evk with flash_xip):
![ethercat](doc/api/assets/ethercat_dc.png)

## Running the example

The default demo uses shell to test ethercat slave.

![ethercat](doc/api/assets/ethercat.png)
![ethercat](doc/api/assets/ethercat1.png)
![ethercat](doc/api/assets/ethercat2.png)
![ethercat](doc/api/assets/ethercat3.png)
![ethercat](doc/api/assets/ethercat4.png)
![ethercat](doc/api/assets/ethercat5.png)
![ethercat](doc/api/assets/ethercat6.png)
![ethercat](doc/api/assets/ethercat7.png)

### HPMicro IO Example

The example supports HPM IO slaves (VID ``0x0048504D``, PID ``0x00000001`` / ``0x00000002`` / ``0x00000005``). Run the following commands:

```
    ethercat start 1000
    ethercat pdo_read -p 0
    ethercat stop
```

In the HPMicro demo, ``ec_pdo_callback`` copies the 32-bit input value to the output when the IO slave is in the OP state. The core logic is:

```
    uint32_t value = EC_READ_U32(input);
    EC_WRITE_U32(output, value);
```

To test a fixed output value, replace the above logic in the IO branch with:

```
    EC_WRITE_U32(output, 0x00000001U);
```

After rebuilding and running the demo, use ``ethercat pdo_read -p 0`` to inspect the output area. The fixed value 1 appears as the byte sequence
``01 00 00 00``. ``output`` contains the data sent from the master to the slave, while ``input`` contains the data returned from the slave to the master.

### HPMicro CIA402 Motor Example

The example supports HPM CIA402 slaves (VID ``0x0048504D``, PID ``0x00000003`` / ``0x00000004``) in CSV / CSP modes.

- ``motor_control -p <idx> <0|1>``: Disable or enable the motor. This command only updates the enable variable. When disabled, the callback sends Disable voltage directly. When enabled, it sends Shutdown, Switch on, and Enable operation in sequence according to the statusword, and sends Fault reset once when a Fault is detected. Disabling the motor preserves the velocity and position commands.
- ``speed_control -p <idx> <value>``: Set the CSV target velocity (0x60FF). Signed 32-bit integers are supported.
- ``position_control -p <idx> <value>``: Set the CSP absolute target position (0x607A). Signed 32-bit integers are supported.

In the HPMicro demo, ``ec_pdo_callback`` handles starting and stopping the CIA402 motor, as well as updating its velocity and position.

Before using CSV / CSP, set the operating mode at ``0x6060`` in the PREOP state using ``coe_write``: 9 selects CSV, and 8 selects CSP. The complete command sequences are shown below.

CSV example (``0x6060 = 9``, with the mode argument of ``ethercat start`` set to 2):

```
    ethercat coe_write -p 0 6060 00 09
    ethercat start 1000 2
    ethercat coe_read -p 0 6061 00
    motor_control -p 0 1
    speed_control -p 0 100
    ethercat pdo_read -p 0
    speed_control -p 0 0
    motor_control -p 0 0
    ethercat stop
```

The value read from ``0x6061`` should be ``09``. ``speed_control`` sets the target velocity; it does not replace setting the operating mode at ``0x6060``.

CSP example (``0x6060 = 8``, with the mode argument of ``ethercat start`` set to 1):

```
    ethercat coe_write -p 0 6060 00 08
    ethercat start 1000 1
    ethercat coe_read -p 0 6061 00
    motor_control -p 0 1
    position_control -p 0 1000
    ethercat pdo_read -p 0
    motor_control -p 0 0
    ethercat stop
```

The value read from ``0x6061`` should be ``08``. Before switching modes, disable the motor and run ``ethercat stop``.
After returning to PREOP, write the new mode to ``0x6060``, then start communication with the corresponding mode argument.

## API

:::{eval-rst}

For the software API, see the `API documentation <../../_static/apps/C_1.13.0_ethercat_master/html/index.html>`_ .
:::
