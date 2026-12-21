TARGET ?= qemu

ifeq ($(filter $(TARGET),qemu pi),)
$(error Unsupported VibeMach target "$(TARGET)". Use qemu or pi)
endif
ifeq ($(TARGET),pi)
.DEFAULT_GOAL := pi
endif

include native/services-qemu/Makefile
include ports/pi/Makefile
