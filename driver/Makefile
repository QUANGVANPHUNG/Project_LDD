# Makefile cho module sbpipe.ko
#
#   make                      # build sbpipe.ko voi kernel trong KDIR
#   make KDIR=/duong/dan/kernel
#   make BUG=nolock           # bien the loi co y (nolock | sleeplock | spinsleep)
#   make clean

obj-m := sbpipe.o

KDIR ?= $(HOME)/kbuild/linux-5.15.163-dbg
BUG  ?=

# Coi moi canh bao la loi: module phai bien dich sach.
ccflags-y += -Werror

ifeq ($(BUG),nolock)
ccflags-y += -DSBPIPE_BUG_NOLOCK
endif
ifeq ($(BUG),sleeplock)
ccflags-y += -DSBPIPE_BUG_SLEEP_LOCKED
endif
ifeq ($(BUG),spinsleep)
ccflags-y += -DSBPIPE_BUG_SPIN_SLEEP
endif

all:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" modules

clean:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" clean

.PHONY: all clean
