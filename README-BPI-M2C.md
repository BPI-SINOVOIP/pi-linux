# Linux 5.4.180 for Banana Pi BPI-M2C

[繁體中文](README-BPI-M2C_zh-TW.md) | [简体中文](README-BPI-M2C_zh-CN.md)

This branch (`uis7885-5.4`) holds the Linux 5.4.180 kernel source for the Banana Pi BPI-M2C
(Unisoc UIS7885 / T820, board 2c10). It is the kernel used by the BPI-M2C Armbian v28.1 images
(kernel version `m2c39`, 2026-12-02); the multi-distro and Yocto images use the same source.

The tree is the Unisoc 5.4 kernel with the BPI board support and the BPI-M2C changes. It is published as a single
snapshot of the final source; the original development history is not included.

## BPI-M2C parts of the tree

| Path | Contents |
|---|---|
| `drivers/m2c/wlan_combo` | Unisoc WCN Wi-Fi driver (TX thread idle wait; SAE not advertised by default) |
| `drivers/m2c/rtl8111_power` | Power-up sequence for the on-board RTL8111H Ethernet controller. The enable line is driven on ap_gpio 127 and 147 together (module parameter `power_gpio`, default `127,147`), so the same kernel works on both main board revisions |
| `drivers/m2c/npu` | IMG NNA NPU driver |
| `drivers/m2c/vdsp` | VDSP driver |
| `drivers/m2c/camera` | Camera drivers (ISP 2.6, CPP lite r6p0, CSI r3p1v2, sensor) |
| `drivers/gpu/arm/midgard` | Arm Mali kbase r32p0 (Mali-G57, platform qogirn6pro). The userspace driver (libmali) is a separate binary package |
| `arch/arm64/boot/dts/sprd/m2c-0922.dts` | BPI-M2C device tree |
| `arch/arm64/boot/dts/sprd/overlay/sprd-m2c-lcd7.dts` | Overlay for the 7-inch MIPI DSI display (JD9365 / ILI9881C) |
| `arch/arm64/configs/bpi_m2c_defconfig` | Kernel configuration used by the images |

## Build

```bash
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- CC=aarch64-linux-gnu-gcc-11 O=../out bpi_m2c_defconfig
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- CC=aarch64-linux-gnu-gcc-11 O=../out LOCALVERSION= -j"$(nproc)" Image modules dtbs
```

- Use GCC 11: Ubuntu's `gcc-11-aarch64-linux-gnu`, or Arm GNU Toolchain 11.3.Rel1
  (`CROSS_COMPILE=<path>/bin/aarch64-none-linux-gnu-`, no `CC` needed; the Armbian board family uses this toolchain).
- `LOCALVERSION=` keeps the version string at `5.4.180`.
- Boot files: `arch/arm64/boot/Image`, `arch/arm64/boot/dts/sprd/m2c-0922.dtb`, `overlay/sprd-m2c-lcd7.dtbo` and the modules from `modules_install`.

## Armbian

The `sprd-uis7885` board family (board `bananapim2c`) on the `bpi-m2c` branches of
[BPI-SINOVOIP/armbian-build](https://github.com/BPI-SINOVOIP/armbian-build) builds this branch directly.
The matching U-Boot is the `uis7885-2023.01` branch of [BPI-SINOVOIP/pi-u-boot](https://github.com/BPI-SINOVOIP/pi-u-boot).

## Not included

Images, factory NV / license / calibration data, certificates and private keys are not part of this repository.
