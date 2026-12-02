# validate lookup result

ifeq ($(BUILD),debug)
ccflags-y += -DDEBUG
endif

obj-$(CONFIG_SPRD_WCN_BT) += sprdbt_tty.o
sprdbt_tty-objs := tty.o \
                   rfkill.o \
                   lpm.o \
                   alignment/sitm.o \
 
modules:
	$(MAKE) ARCH=$(ARCH) -C $(CURDIR) M=$(CURDIR) $@

clean:
	$(MAKE) ARCH=$(ARCH) -C $(CURDIR) M=$(CURDIR) $@

kernelrelease:
	$(MAKE) ARCH=$(ARCH) -C $(CURDIR) $@

