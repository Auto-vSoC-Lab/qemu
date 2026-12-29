# SPDX-License-Identifier: GPL-2.0-or-later
#
# Build the SAIL-R52 bare-metal smoke firmware.
#
# Examples:
#   make CROSS_COMPILE=arm-none-eabi-
#   make CC="clang --target=arm-none-eabi -fuse-ld=lld"

CROSS_COMPILE ?= arm-none-eabi-
CC = $(CROSS_COMPILE)gcc
CFLAGS = -mcpu=cortex-r52 -marm -mfloat-abi=soft -ffreestanding \
         -fno-builtin -nostdlib -O2 -g -Wall -Wextra -Werror
LDFLAGS = -nostdlib -Wl,-T,sail-r52-smoke.ld -Wl,--build-id=none
OBJS = start.o sail-r52-smoke.o

all: sail-r52-smoke.elf

start.o: start.S
	$(CC) $(CFLAGS) -c -o $@ $<

sail-r52-smoke.o: sail-r52-smoke.c
	$(CC) $(CFLAGS) -c -o $@ $<

sail-r52-smoke.elf: $(OBJS) sail-r52-smoke.ld
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS)

clean:
	rm -f $(OBJS) sail-r52-smoke.elf

.PHONY: all clean
