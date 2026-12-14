TARGET ?= qemu

ifeq ($(TARGET),qemu)
include native/services-qemu/Makefile
else
$(error Unsupported VibeMach target "$(TARGET)". The independent build currently supports qemu)
endif
