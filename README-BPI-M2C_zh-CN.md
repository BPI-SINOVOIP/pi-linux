# Banana Pi BPI-M2C 的 Linux 5.4.180

[English](README-BPI-M2C.md) | [繁體中文](README-BPI-M2C_zh-TW.md)

本分支（`uis7885-5.4`）是 Banana Pi BPI-M2C（展锐 UIS7885／T820，板型 2c10）的 Linux 5.4.180 内核源代码，
也就是 BPI-M2C Armbian v28.1 镜像用的内核（内核版本 `m2c39`，2026-12-02）；多发行版与 Yocto 镜像也用同一份源代码。

内容是展锐 5.4 内核加上比派的板级支持与 BPI-M2C 的修改，以最终源代码的单一快照发布，不含原本的开发历史。

## 树内的 BPI-M2C 部分

| 路径 | 内容 |
|---|---|
| `drivers/m2c/wlan_combo` | 展锐 WCN Wi-Fi 驱动（TX 线程闲置等待；默认不声明 SAE） |
| `drivers/m2c/rtl8111_power` | 板载 RTL8111H 网口的上电时序。电源开关同时驱动 ap_gpio 127 与 147（模块参数 `power_gpio`，默认 `127,147`），同一个内核新旧两版主板都能用 |
| `drivers/m2c/npu` | IMG NNA NPU 驱动 |
| `drivers/m2c/vdsp` | VDSP 驱动 |
| `drivers/m2c/camera` | 相机驱动（ISP 2.6、CPP lite r6p0、CSI r3p1v2、传感器） |
| `drivers/gpu/arm/midgard` | Arm Mali kbase r32p0（Mali-G57，平台 qogirn6pro）；用户空间驱动（libmali）是另外的二进位软件包 |
| `arch/arm64/boot/dts/sprd/m2c-0922.dts` | BPI-M2C 设备树 |
| `arch/arm64/boot/dts/sprd/overlay/sprd-m2c-lcd7.dts` | 7 英寸 MIPI DSI 屏（JD9365／ILI9881C）的 overlay |
| `arch/arm64/configs/bpi_m2c_defconfig` | 镜像用的内核设置 |

## 构建

```bash
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- CC=aarch64-linux-gnu-gcc-11 O=../out bpi_m2c_defconfig
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- CC=aarch64-linux-gnu-gcc-11 O=../out LOCALVERSION= -j"$(nproc)" Image modules dtbs
```

- 用 GCC 11：Ubuntu 的 `gcc-11-aarch64-linux-gnu`，或 Arm GNU Toolchain 11.3.Rel1
  （`CROSS_COMPILE=<路徑>/bin/aarch64-none-linux-gnu-`、不必另给 `CC`；Armbian 板族用这个工具链）。
- `LOCALVERSION=` 让版本字符串维持 `5.4.180`。
- 开机用的文件：`arch/arm64/boot/Image`、`arch/arm64/boot/dts/sprd/m2c-0922.dtb`、`overlay/sprd-m2c-lcd7.dtbo` 与 `modules_install` 的模块。

## Armbian

[BPI-SINOVOIP/armbian-build](https://github.com/BPI-SINOVOIP/armbian-build) 的 `bpi-m2c` 分支里的 `sprd-uis7885` 板族（板子 `bananapim2c`）直接用本分支构建。
对应的 U-Boot 是 [BPI-SINOVOIP/pi-u-boot](https://github.com/BPI-SINOVOIP/pi-u-boot) 的 `uis7885-2023.01` 分支。

## 不放的东西

镜像、出厂 NV／License／校准数据、凭据与私钥都不在本仓库。
