# SPDX-License-Identifier: GPL-2.0
# BPI-M2C overlays（dtbs_install 依 dtb-y 安裝到 dtb-<版本>/sprd/overlay/）
dtbo-$(CONFIG_ARCH_SPRD) += sprd-m2c-lcd7.dtbo
dtb-$(CONFIG_ARCH_SPRD) += sprd-m2c-lcd7.dtbo
# 片段沒有父節點時 dtc 1.5 以預設 cells 檢查 reg，原廠 Makefile.lib 又設成錯誤（-Ereg_format）；關掉後內容與原 dtbo 逐位元組相同
DTC_FLAGS_sprd-m2c-lcd7 := -Eno-reg_format -Wno-reg_format -Eno-avoid_default_addr_size -Wno-avoid_default_addr_size
always := $(dtb-y)
clean-files := *.dtbo
