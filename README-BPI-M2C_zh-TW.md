# Banana Pi BPI-M2C 的 Linux 5.4.180

[English](README-BPI-M2C.md) | [简体中文](README-BPI-M2C_zh-CN.md)

本分支（`uis7885-5.4`）是 Banana Pi BPI-M2C（展銳 UIS7885／T820，板型 2c10）的 Linux 5.4.180 核心原始碼，
也就是 BPI-M2C Armbian v28.1 映像用的核心（核心版本 `m2c39`，2026-12-02）；多發行版與 Yocto 映像也用同一份原始碼。

內容是展銳 5.4 核心加上比派的板級支援與 BPI-M2C 的修改，以最終原始碼的單一快照發布，不含原本的開發歷史。

## 樹內的 BPI-M2C 部分

| 路徑 | 內容 |
|---|---|
| `drivers/m2c/wlan_combo` | 展銳 WCN Wi-Fi 驅動（TX 執行緒閒置等待；預設不宣告 SAE） |
| `drivers/m2c/rtl8111_power` | 板載 RTL8111H 網口的上電時序。電源開關同時驅動 ap_gpio 127 與 147（模組參數 `power_gpio`，預設 `127,147`），同一個核心新舊兩版主板都能用 |
| `drivers/m2c/npu` | IMG NNA NPU 驅動 |
| `drivers/m2c/vdsp` | VDSP 驅動 |
| `drivers/m2c/camera` | 相機驅動（ISP 2.6、CPP lite r6p0、CSI r3p1v2、感測器） |
| `drivers/gpu/arm/midgard` | Arm Mali kbase r32p0（Mali-G57，平台 qogirn6pro）；使用者空間驅動（libmali）是另外的二進位套件 |
| `arch/arm64/boot/dts/sprd/m2c-0922.dts` | BPI-M2C 裝置樹 |
| `arch/arm64/boot/dts/sprd/overlay/sprd-m2c-lcd7.dts` | 7 吋 MIPI DSI 屏（JD9365／ILI9881C）的 overlay |
| `arch/arm64/configs/bpi_m2c_defconfig` | 映像用的核心設定 |

## 建置

```bash
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- CC=aarch64-linux-gnu-gcc-11 O=../out bpi_m2c_defconfig
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- CC=aarch64-linux-gnu-gcc-11 O=../out LOCALVERSION= -j"$(nproc)" Image modules dtbs
```

- 用 GCC 11：Ubuntu 的 `gcc-11-aarch64-linux-gnu`，或 Arm GNU Toolchain 11.3.Rel1
  （`CROSS_COMPILE=<路徑>/bin/aarch64-none-linux-gnu-`、不必另給 `CC`；Armbian 板族用這個工具鏈）。
- `LOCALVERSION=` 讓版本字串維持 `5.4.180`。
- 開機用的檔案：`arch/arm64/boot/Image`、`arch/arm64/boot/dts/sprd/m2c-0922.dtb`、`overlay/sprd-m2c-lcd7.dtbo` 與 `modules_install` 的模組。

## Armbian

[BPI-SINOVOIP/armbian-build](https://github.com/BPI-SINOVOIP/armbian-build) 的 `bpi-m2c` 分支裡的 `sprd-uis7885` 板族（板子 `bananapim2c`）直接用本分支建置。
對應的 U-Boot 是 [BPI-SINOVOIP/pi-u-boot](https://github.com/BPI-SINOVOIP/pi-u-boot) 的 `uis7885-2023.01` 分支。

## 不放的東西

映像、出廠 NV／License／校準資料、憑證與私鑰都不在本倉。
