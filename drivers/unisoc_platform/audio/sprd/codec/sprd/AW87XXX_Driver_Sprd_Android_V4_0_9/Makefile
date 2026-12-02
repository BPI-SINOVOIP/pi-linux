#for AWINIC AW87XXX Smart K PA

SPRD_SOUND_TREE := drivers/unisoc_platform/audio/sprd
ccflags-y += -I$(srctree)/$(SPRD_SOUND_TREE)/codec/sprd

aw87xxx-pa-objs := aw87xxx.o  aw87xxx_device.o  aw87xxx_monitor.o  aw87xxx_bin_parse.o  aw87xxx_dsp.o  aw87xxx_acf_bin.o
obj-$(CONFIG_SND_SOC_AW87XXX) += aw87xxx-pa.o