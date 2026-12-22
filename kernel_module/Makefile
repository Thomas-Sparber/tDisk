obj-m := tdisk.o

ccflags-y := -O3 -I$(shell dirname $(realpath $(lastword $(MAKEFILE_LIST))))/include \
	-Wall \
	-Wextra \
	-Wshadow \
	-Wformat \
	-Wuninitialized \
	-Wno-unused-parameter \
	-Winit-self \
	-Wmissing-braces \
	-Wparentheses \
	-Wsequence-point \
	-Wreturn-type \
	-Wswitch \
	-Wswitch-default \
	-Wswitch-enum \
	-Wunused \
	-Wtype-limits \
	-Wcast-qual \
	-Wcast-align \
	-Wconversion \
	-Wjump-misses-init \
	-Wsign-compare \
	-Wsign-conversion \
	-Wlogical-op \
	-Waggregate-return \
	$(TD_CONFIG)

tdisk-objs := \
	src/tdisk.o \
	src/tdisk_control.o \
	src/tdisk_debug.o \
	src/tdisk_nl.o \
	src/worker_timeout.o

KDIR ?= /lib/modules/$(shell uname -r)/build

# The module is signed if a key is available. Needed with Secure Boot, see
# README.md ("Secure Boot"). Other keys can be given with
# make TD_SIGN_KEY=... TD_SIGN_CERT=...
TD_SIGN_KEY ?= /var/lib/tdisk-signing/MOK.priv
TD_SIGN_CERT ?= /var/lib/tdisk-signing/MOK.der

all: module sign

$(shell dirname $(realpath $(lastword $(MAKEFILE_LIST))))/tdisk.mod.o: disable_cflags

disable_cflags:
	$(eval ccflags-y=)

module:
	@$(MAKE) -C $(KDIR) M=$(shell pwd) $(MAKE_OPTS) modules

sign: module
	@if [ -r "$(TD_SIGN_KEY)" ] && [ -r "$(TD_SIGN_CERT)" ]; then \
		$(KDIR)/scripts/sign-file sha256 "$(TD_SIGN_KEY)" "$(TD_SIGN_CERT)" tdisk.ko && \
		echo "  SIGN    tdisk.ko ($(TD_SIGN_CERT))"; \
	else \
		echo "  NOTE    tdisk.ko is not signed (no key in $(TD_SIGN_KEY)). Loading fails with Secure Boot."; \
	fi

clean:
	@$(MAKE) -C $(KDIR) M=$(shell pwd) clean

.PHONY: all module sign clean disable_cflags
