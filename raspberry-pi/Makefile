PI_BUILD := build/pi
PI_FLAGS := -DVM_TARGET_PI $(PI_EXTRA_FLAGS)
PI_RAMFS ?= $(B)/initramfs.vrf
PI_PORT := ports/pi
PI_DRIVERS := $(PI_PORT)/wifi-usb/kernel
PI_USB := $(PI_DRIVERS)/hal/pizero2w
PI_USB_OBJECTS := $(patsubst $(PI_USB)/usb/%.c,$(PI_BUILD)/usb-%.o,$(wildcard $(PI_USB)/usb/*.c))
PI_DRIVER_FLAGS := $(PI_FLAGS) -I$(PI_PORT) -I$(PI_DRIVERS) -I$(PI_USB) -Isdk/include
DTC ?= dtc

.PHONY: pi test-pi test-pi-usb test-pi-sd test-pi-display test-pi-wifi
pi: $(PI_BUILD)/kernel8.img

$(PI_BUILD):
	mkdir -p $@

$(PI_BUILD)/boot.o: $(P)/boot.S $(P)/Makefile ports/pi/Makefile | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_FLAGS) -c $< -o $@

$(PI_BUILD)/main.o: $(P)/main.c $(wildcard $(P)/vibebios/*.h) $(wildcard $(P)/vibebios/*.inc) $(wildcard $(P)/*.h) $(wildcard $(P)/abi/*.h) $(wildcard $(PI_PORT)/*.h) $(PI_DRIVERS)/cyw43.h $(P)/Makefile ports/pi/Makefile VERSION | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_DRIVER_FLAGS) -c $< -o $@

$(PI_BUILD)/sdhost.o: $(PI_USB)/sdhost.c $(PI_PORT)/pi-sd.h $(PI_PORT)/vm-pi-driver.h ports/pi/Makefile | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_DRIVER_FLAGS) -c $< -o $@

$(PI_BUILD)/sdio-arasan.o: $(PI_USB)/sdio_arasan.c $(PI_USB)/sdio_arasan.h $(PI_PORT)/pi-gpio.h $(PI_PORT)/vm-pi-driver.h ports/pi/Makefile | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_DRIVER_FLAGS) -c $< -o $@

$(PI_BUILD)/cyw43.o: $(PI_DRIVERS)/cyw43.c $(PI_DRIVERS)/cyw43.h $(PI_USB)/sdio_arasan.h $(PI_PORT)/vm-pi-driver.h $(P)/abi/wifi_calls.h ports/pi/Makefile | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_DRIVER_FLAGS) -c $< -o $@

$(PI_BUILD)/wifi-firmware.o: $(PI_PORT)/wifi-firmware.S $(addprefix $(PI_PORT)/wifi-firmware/,fw.bin nvram.txt clm.bin) ports/pi/Makefile | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_FLAGS) -c $< -o $@

$(PI_BUILD)/pi-audio.o: $(PI_PORT)/pi-audio.c $(PI_PORT)/pi-audio.h $(PI_PORT)/pi-audio-core.h $(P)/abi/audio_calls.h ports/pi/Makefile | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_DRIVER_FLAGS) -c $< -o $@

$(PI_BUILD)/pi-display.o: $(PI_PORT)/pi-display.c $(PI_PORT)/pi-console.h $(PI_PORT)/console-glyphs.h $(PI_PORT)/pi-display.h $(PI_PORT)/vm-pi-driver.h $(PI_PORT)/v3d/v3d.h $(P)/abi/display_calls.h ports/pi/Makefile | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_DRIVER_FLAGS) -c $< -o $@

$(PI_BUILD)/usb-%.o: $(PI_USB)/usb/%.c $(wildcard $(PI_USB)/usb/*.h) $(PI_PORT)/vm-pi-driver.h ports/pi/Makefile | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_DRIVER_FLAGS) -fgnu89-inline -Wno-unused-parameter -c $< -o $@

$(PI_BUILD)/pi-usb.o: $(PI_PORT)/pi-usb.c $(PI_PORT)/pi-usb.h $(wildcard $(P)/vibebios/*.h) $(PI_PORT)/vm-pi-driver.h $(wildcard $(PI_USB)/usb/*.h) sdk/include/vibe/libc.h ports/pi/Makefile | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_DRIVER_FLAGS) -c $< -o $@

$(PI_BUILD)/sdk-%.o: sdk/src/%.c sdk/include/vibe/libc.h ports/pi/Makefile | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_DRIVER_FLAGS) -ffunction-sections -c $< -o $@

$(PI_BUILD)/payload.o: $(P)/payload.S $(B)/worker.elf $(PI_RAMFS) | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_FLAGS) -DVM_INITRAMFS_IMAGE='"$(abspath $(PI_RAMFS))"' -c $< -o $@

# VibeBIOS Pi: stable ABI tables and separate relocatable driver modules.
PI_BIOS_DIR ?= $(PI_BUILD)
PI_BIOS_OBJECTS := $(addprefix $(PI_BIOS_DIR)/vb-pi-,platform.o net.o storage.o audio.o display.o input.o entropy.o)
$(PI_BUILD)/vb-pi-platform.o: $(P)/vibebios/pi.c $(P)/vibebios/pi.inc $(P)/vibebios/arm64.inc $(wildcard $(P)/vibebios/*.h) $(P)/pi-platform.h $(P)/sched.h ports/pi/Makefile | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_DRIVER_FLAGS) -c $< -o $@

$(PI_BUILD)/vb-pi-%-abi.o: $(P)/vibebios/pi-%.c $(wildcard $(P)/vibebios/*.h) $(wildcard $(PI_PORT)/*.h) $(PI_DRIVERS)/cyw43.h $(P)/input.h $(P)/fdt.h $(wildcard $(P)/abi/*.h) ports/pi/Makefile | $(PI_BUILD)
	$(CC_ARM) $(CFLAGS) $(PI_DRIVER_FLAGS) -c $< -o $@

$(PI_BUILD)/vb-pi-net.o: $(PI_BUILD)/vb-pi-net-abi.o $(PI_BUILD)/cyw43.o $(PI_BUILD)/sdio-arasan.o $(PI_BUILD)/wifi-firmware.o
	$(LD_ARM) -r $^ -o $@
$(PI_BUILD)/vb-pi-storage.o: $(PI_BUILD)/vb-pi-storage-abi.o $(PI_BUILD)/sdhost.o
	$(LD_ARM) -r $^ -o $@
$(PI_BUILD)/vb-pi-audio.o: $(PI_BUILD)/vb-pi-audio-abi.o $(PI_BUILD)/pi-audio.o
	$(LD_ARM) -r $^ -o $@
$(PI_BUILD)/vb-pi-display.o: $(PI_BUILD)/vb-pi-display-abi.o $(PI_BUILD)/pi-display.o $(B)/pi-v3d.o
	$(LD_ARM) -r $^ -o $@
$(PI_BUILD)/vb-pi-input.o: $(PI_BUILD)/vb-pi-input-abi.o $(PI_BUILD)/pi-usb.o $(PI_USB_OBJECTS)
	$(LD_ARM) -r $^ -o $@
$(PI_BUILD)/vb-pi-entropy.o: $(PI_BUILD)/vb-pi-entropy-abi.o
	$(LD_ARM) -r $^ -o $@

$(PI_BUILD)/kernel8.elf: $(PI_BUILD)/boot.o $(PI_BUILD)/main.o $(PI_BIOS_OBJECTS) $(PI_BUILD)/sdk-strings.o $(PI_BUILD)/sdk-format.o $(B)/native_entry.o $(PI_BUILD)/payload.o $(P)/linker.ld
	$(LD_ARM) -nostdlib --gc-sections --defsym=__kernel_base=0x80000 -T $(P)/linker.ld -z max-page-size=4096 $(filter %.o,$^) -o $@

$(PI_BUILD)/kernel8.img: $(PI_BUILD)/kernel8.elf
	$(OBJCOPY_ARM) -O binary $< $@

$(PI_BUILD)/raspi-test.dtb: ports/pi/raspi-test.dts | $(PI_BUILD)
	$(DTC) -I dts -O dtb -o $@ $<

test-pi: pi $(PI_BUILD)/raspi-test.dtb
	python3 ports/pi/test-boot.py "$(QEMU)" $(PI_BUILD)/kernel8.img $(PI_BUILD)/raspi-test.dtb $(PI_BUILD)/boot-test.log

test-pi-usb: pi $(PI_BUILD)/raspi-test.dtb
	python3 ports/pi/test-boot.py "$(QEMU)" $(PI_BUILD)/kernel8.img $(PI_BUILD)/raspi-test.dtb $(PI_BUILD)/usb-root-test.log root
	python3 ports/pi/test-boot.py "$(QEMU)" $(PI_BUILD)/kernel8.img $(PI_BUILD)/raspi-test.dtb $(PI_BUILD)/usb-hub-test.log hub

test-pi-sd: pi $(PI_BUILD)/raspi-test.dtb
	python3 ports/pi/test-boot.py "$(QEMU)" $(PI_BUILD)/kernel8.img $(PI_BUILD)/raspi-test.dtb $(PI_BUILD)/sd-test.log sd
	python3 ports/pi/test-boot.py "$(QEMU)" $(PI_BUILD)/kernel8.img $(PI_BUILD)/raspi-test.dtb $(PI_BUILD)/sd-corrupt-test.log sd-corrupt

test-pi-display: pi $(PI_BUILD)/raspi-test.dtb check-pi-v3d
	python3 ports/pi/test-boot.py "$(QEMU)" $(PI_BUILD)/kernel8.img $(PI_BUILD)/raspi-test.dtb $(PI_BUILD)/display-test.log display
	python3 ports/pi/test-boot.py "$(QEMU)" $(PI_BUILD)/kernel8.img $(PI_BUILD)/raspi-test.dtb $(PI_BUILD)/display-settings-test.log display-settings

test-pi-wifi: pi $(PI_BUILD)/raspi-test.dtb
	python3 ports/pi/test-boot.py "$(QEMU)" $(PI_BUILD)/kernel8.img $(PI_BUILD)/raspi-test.dtb $(PI_BUILD)/wifi-unavailable-test.log wifi
