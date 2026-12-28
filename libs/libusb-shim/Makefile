# libusb-1.0 shim over the QNX 6.5 USB DDK (libusbdi.so.2)
#
#   source ~/Android_Auto_on_QNX/env.sh
#   make
#
# Produces libusb.a (static) for armle-v7.  Link with -lusbdi -lsocket.

CC      ?= ntoarmv7-gcc
AR      ?= ntoarmv7-ar
ARCHFLAGS ?= -mcpu=cortex-a15 -mtune=cortex-a15 -mfpu=neon-vfpv4 -mfloat-abi=softfp
CFLAGS  ?= -O2 -Wall -Wextra -include stddef.h -ffunction-sections -fdata-sections $(ARCHFLAGS)
CPPFLAGS += -Iinclude

all: libusb.a

libusb_qnx.o: src/libusb_qnx.c include/libusb.h
	$(CC) $(CFLAGS) $(CPPFLAGS) -c -o $@ $<

libusb.a: libusb_qnx.o
	$(AR) rcs $@ $^

clean:
	rm -f libusb_qnx.o libusb.a

.PHONY: all clean