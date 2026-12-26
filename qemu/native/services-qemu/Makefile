# Invoke from repository root: make -f native/services-qemu/Makefile test
CROSS_COMPILE ?= aarch64-linux-gnu-
CC_ARM = $(CROSS_COMPILE)gcc
LD_ARM = $(CROSS_COMPILE)ld
OBJCOPY_ARM = $(CROSS_COMPILE)objcopy
HOST_CC ?= cc
QEMU ?= qemu-system-aarch64
QEMU_MEMORY ?= 128M
QEMU_CORES ?= 4
# Compact core target; larger boot payloads and optional drivers are not capped.
CORE_BUDGET_BYTES ?= 1048576
BOOT_BUDGET_BYTES ?= 0
VERSION := $(strip $(shell cat VERSION))
P := native/services-qemu
B := build/services-qemu
CFLAGS := -DVM_VERSION='"$(VERSION)"' -mcpu=cortex-a53 -mstrict-align -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-unwind-tables -fno-asynchronous-unwind-tables -mno-outline-atomics -Os -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation -I$(P) -I$(P)/abi
.PHONY: all run test host-test clean size-check test-prerequisites
all: size-check sdk
$(B):
	mkdir -p $@
$(B)/worker.o: $(P)/worker.S | $(B)
	$(CC_ARM) $(CFLAGS) -c $< -o $@
$(B)/worker.elf: $(B)/worker.o $(P)/abi/user.ld
	$(LD_ARM) -nostdlib -T $(P)/abi/user.ld -z max-page-size=4096 $< -o $@
$(B)/payload.o: $(P)/payload.S $(B)/worker.elf $(B)/initramfs.vrf | $(B)
	$(CC_ARM) $(CFLAGS) -c $< -o $@
$(B)/boot.o: $(P)/boot.S | $(B)
	$(CC_ARM) $(CFLAGS) -c $< -o $@
$(B)/native_entry.o: $(P)/abi/native_entry.S | $(B)
	$(CC_ARM) $(CFLAGS) -c $< -o $@
$(B)/main.o: $(P)/main.c $(P)/vibebios/io.h $(P)/vibebios/drivers.h $(P)/vibebios/private-dma.h $(P)/vibebios/abi.h $(P)/vibebios/platform.h $(wildcard $(P)/*.h) $(wildcard $(P)/abi/*.h) $(P)/Makefile VERSION | $(B)
	$(CC_ARM) $(CFLAGS) -c $< -o $@
$(B)/vibebios-qemu.o: $(P)/vibebios/qemu.c $(P)/vibebios/abi.h $(P)/vibebios/platform.h $(P)/vibebios/arm64.inc $(wildcard $(P)/*.h) | $(B)
	$(CC_ARM) $(CFLAGS) -c $< -o $@
$(B)/vb-%.o: $(P)/vibebios/%.c $(P)/vibebios/io.h $(P)/vibebios/drivers.h $(P)/vibebios/private-dma.h $(wildcard $(P)/*.h) $(P)/abi/display_calls.h | $(B)
	$(CC_ARM) $(CFLAGS) -c $< -o $@
$(B)/kernel.elf: $(B)/boot.o $(B)/main.o $(B)/vibebios-qemu.o $(B)/vb-display.o $(B)/vb-input.o $(B)/vb-net.o $(B)/vb-storage.o $(B)/vb-audio.o $(B)/native_entry.o $(B)/payload.o $(P)/linker.ld
	$(LD_ARM) -nostdlib -T $(P)/linker.ld -z max-page-size=4096 $(filter %.o,$^) -o $@
$(B)/kernel.img: $(B)/kernel.elf
	$(OBJCOPY_ARM) -O binary $< $@
size-check: $(B)/kernel.img
	python3 $(P)/size-report.py $(B) --cross "$(CROSS_COMPILE)" --core-budget $(CORE_BUDGET_BYTES) --boot-budget $(BOOT_BUDGET_BYTES) > $(B)/size-report.txt
	@cat $(B)/size-report.txt
run: all disk
	@test -f $(B)/run-disk.ext4 || cp $(B)/disk.ext4 $(B)/run-disk.ext4
	$(QEMU) -accel tcg,thread=multi -M virt,gic-version=2,secure=off,virtualization=off -cpu cortex-a53 -smp $(QEMU_CORES) -m $(QEMU_MEMORY) -nographic -monitor none -global virtio-mmio.force-legacy=false -drive file=$(B)/run-disk.ext4,format=raw,if=none,id=vd0,cache=writeback -device virtio-blk-device,drive=vd0 -object rng-random,id=vrng,filename=/dev/urandom -device virtio-rng-device,rng=vrng -kernel $(B)/kernel.img
host-test: $(B)/host-test
	$(B)/host-test
$(B)/host-test: $(P)/host-test.c $(P)/sched.h $(P)/vm_pages.h $(P)/abi/vm_calls.h $(P)/physmem.h $(P)/lifecycle.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -pthread $< -o $@
test: test-prerequisites host-test storage-test persist-test tx-test all disk
	QEMU_CORES=$(QEMU_CORES) QEMU_MEMORY=$(QEMU_MEMORY) python3 $(P)/qemu-test.py $(QEMU) $(B)/kernel.img $(B)/disk.ext4 $(B) > $(B)/qemu.log 2>&1 || { cat $(B)/qemu.log; exit 1; }
	@cat $(B)/qemu.log
test-prerequisites:
	@command -v "$(QEMU)" >/dev/null
	@command -v python3 >/dev/null
	@command -v e2fsck >/dev/null
	@command -v debugfs >/dev/null
clean:
	rm -rf $(B)

$(B)/app-%.o: $(P)/apps/%.c $(P)/apps/lib.h $(P)/apps/services-test.h $(P)/apps/stream.h $(P)/argv.h $(wildcard $(P)/abi/*.h) VERSION | $(B)
	$(CC_ARM) $(CFLAGS) -c $< -o $@
$(B)/app-%.elf: $(B)/app-%.o $(P)/abi/user.ld
	$(LD_ARM) -nostdlib -T $(P)/abi/user.ld -z max-page-size=4096 $< -o $@
$(B)/test-tone.wav: VibeDesktopKDE/make-tone.py | $(B)
	python3 $< $@
$(B)/demo.y4m: VibeDesktopKDE/make-video.py | $(B)
	python3 $< $@
$(B)/initramfs.vrf: $(B)/demo.y4m $(B)/test-tone.wav $(B)/app-init.elf $(B)/app-sh.elf $(B)/app-hello.elf $(B)/app-service.elf $(B)/app-windowserver.elf $(B)/app-surface-client.elf $(B)/app-vibepkg.elf $(B)/app-vibesettings.elf $(B)/app-nslookup.elf $(B)/app-httpget.elf $(B)/app-sshd.elf $(B)/app-vibeutils.elf $(B)/app-vibecalc.elf $(B)/app-desktop.elf $(P)/apps/motd.txt $(P)/mkramfs.py
	python3 $(P)/mkramfs.py $@ /sbin/init=$(B)/app-init.elf /bin/sh=$(B)/app-sh.elf /bin/hello=$(B)/app-hello.elf /bin/service=$(B)/app-service.elf /sbin/windowserver=$(B)/app-windowserver.elf /bin/surface-client=$(B)/app-surface-client.elf /bin/vibepkg=$(B)/app-vibepkg.elf /bin/vibesettings=$(B)/app-vibesettings.elf /bin/nslookup=$(B)/app-nslookup.elf /bin/httpget=$(B)/app-httpget.elf /bin/sshd=$(B)/app-sshd.elf /bin/vibeutils=$(B)/app-vibeutils.elf /bin/vibecalc=$(B)/app-vibecalc.elf /bin/desktop=$(B)/app-desktop.elf /etc/motd=$(P)/apps/motd.txt /etc/test-tone.wav=$(B)/test-tone.wav /etc/demo.y4m=$(B)/demo.y4m
.PHONY: vfs-test
host-test: vfs-test
vfs-test: $(B)/vfs-test $(B)/initramfs.vrf
	$(B)/vfs-test $(B)/initramfs.vrf
$(B)/vfs-test: $(P)/vfs-test.c $(P)/vfs.h $(P)/abi/native_elf.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation -I$(P)/abi $< -o $@

.PHONY: disk storage-test
disk: $(B)/disk.ext4
$(B)/disk.ext4: $(B)/app-hello.elf $(P)/mkdisk.sh $(P)/make-fixture.c | $(B)
	$(P)/mkdisk.sh $@ $<
$(B)/storage-test: $(P)/storage-test.c $(P)/storage.h $(P)/ext4ro.h $(P)/block.h $(P)/vfs.h $(P)/abi/native_elf.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation -I$(P)/abi $< -o $@
storage-test: $(B)/storage-test disk
	$(B)/storage-test $(B)/disk.ext4

.PHONY: persist-test
$(B)/persist-test: $(P)/persist-test.c $(P)/persist.h $(P)/group-layout.h $(P)/extent-tree.h $(P)/storage.h $(P)/ext4ro.h $(P)/block.h $(P)/vfs.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation $< -o $@
persist-test: $(B)/persist-test disk
	$(B)/persist-test $(B)/disk.ext4 $(B)/host-persisted.ext4
	@if command -v e2fsck >/dev/null 2>&1; then e2fsck -fn $(B)/host-persisted.ext4; else echo 'e2fsck unavailable: independent fsck not run'; fi

.PHONY: tx-test
$(B)/tx-test: $(P)/tx-test.c $(P)/tx.h $(P)/abi/storage_limits.h $(P)/persist.h $(P)/group-layout.h $(P)/extent-tree.h $(P)/storage.h $(P)/ext4ro.h $(P)/block.h $(P)/vfs.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation $< -o $@
tx-test: $(B)/tx-test disk
	$(B)/tx-test $(B)/disk.ext4 $(B)
	@if command -v e2fsck >/dev/null 2>&1 && command -v debugfs >/dev/null 2>&1; then $(P)/check-crash.sh $(B); else echo 'e2fsck/debugfs unavailable: external replay not tested'; fi

.PHONY: metadata-test
$(B)/metadata-test: $(P)/metadata-test.c $(P)/metadata.h $(P)/extent-run.h $(P)/extent-tree.h $(P)/abi/storage_limits.h $(P)/recovery.h $(P)/tx.h $(P)/group-layout.h $(P)/vfs.h $(P)/tx-test.c | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation $< -o $@
metadata-test: $(B)/metadata-test tx-test
	$(B)/metadata-test $(B)/disk.ext4 $(B)
	e2fsck -fn $(B)/meta-large.ext4
	e2fsck -fn $(B)/meta-fragmented.ext4
	e2fsck -fn $(B)/meta-clean.ext4
test: metadata-test
.PHONY: services-test
services-test: $(B)/services-test
	$(B)/services-test
$(B)/services-test: $(P)/services-test.c $(P)/services.h $(P)/port_space.h $(P)/vfs.h $(P)/apps/stream.h $(P)/argv.h $(wildcard $(P)/abi/*.h) VERSION | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation $< -o $@
host-test: services-test

.PHONY: image release test-host test-storage test-crash test-all
image: all disk

test-host: host-test
test-storage: storage-test persist-test
test-crash: tx-test metadata-test
test-all: test check-pi-v3d test-bio test-io-cancel test-file test-matrix test-fdt

release: test-all
	tar -czf $(B)/VibeMach-Native-v$(VERSION)-QEMU.tar.gz -C $(B) kernel.img kernel.elf initramfs.vrf disk.ext4 size-report.txt qemu.log bio-test.log io-cancel.log file-test.log disk-multi.ext4 multi-crash-checkpoint.ext4 multi-cross.ext4 multi-clean.ext4 range-large.ext4 range-clean.ext4 tree-links.ext4 tree-clean.ext4 symlinks.ext4 symlink-clean.ext4 libvibe.a libvibeui.a crt-arm64.o io-cancel-test.img bio-test.img disk-wide.ext4.gz matrix

V3D := ports/pi/v3d
.PHONY: check-pi-v3d
check-pi-v3d: $(B)/pi-v3d.o $(B)/v3d-packet-test
	$(B)/v3d-packet-test
$(B)/pi-v3d.o: $(V3D)/v3d.c $(V3D)/v3d.h $(V3D)/v3d_cl.h $(V3D)/v3d_draw.h $(V3D)/v3d_blit.h | $(B)
	$(CC_ARM) $(CFLAGS) -c $< -o $@
$(B)/v3d-packet-test: $(V3D)/packet-test.c $(V3D)/v3d_cl.h $(V3D)/v3d_draw.h $(V3D)/v3d_blit.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror $< -o $@

.PHONY: cache-test
host-test: cache-test dma-test physmem-test time-test zone-test futex-test port-space-test extent-run-test
cache-test: $(B)/cache-test
	$(B)/cache-test
$(B)/cache-test: $(P)/cache-test.c $(P)/block.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror $< -o $@

.PHONY: test-bio
test-bio: test-prerequisites $(B)/bio-test.img
	python3 $(P)/bio-test.py "$(QEMU)" $(B)/bio-test.img > $(B)/bio-test.log 2>&1 || { cat $(B)/bio-test.log; exit 1; }
	@cat $(B)/bio-test.log
$(B)/main-bio-test.o: $(P)/main.c $(P)/vibebios/io.h $(P)/vibebios/drivers.h $(P)/vibebios/private-dma.h $(wildcard $(P)/*.h) $(wildcard $(P)/abi/*.h) $(P)/Makefile VERSION | $(B)
	$(CC_ARM) $(CFLAGS) -DVM_BIO_TEST=1 -c $< -o $@
$(B)/bio-test.elf: $(B)/boot.o $(B)/main-bio-test.o $(B)/vibebios-qemu.o $(B)/vb-display.o $(B)/vb-input.o $(B)/vb-net.o $(B)/vb-storage-bio.o $(B)/vb-audio.o $(B)/native_entry.o $(B)/payload.o $(P)/linker.ld
	$(LD_ARM) -nostdlib -T $(P)/linker.ld -z max-page-size=4096 $(filter %.o,$^) -o $@
$(B)/bio-test.img: $(B)/bio-test.elf
	$(OBJCOPY_ARM) -O binary $< $@

.PHONY: test-io-cancel
test-io-cancel: test-prerequisites $(B)/io-cancel-test.img disk
	python3 $(P)/qemu-test.py "$(QEMU)" $(B)/io-cancel-test.img $(B)/disk.ext4 --cancel > $(B)/io-cancel.log 2>&1 || { cat $(B)/io-cancel.log; exit 1; }
	@cat $(B)/io-cancel.log
$(B)/main-io-cancel-test.o: $(P)/main.c $(P)/vibebios/io.h $(P)/vibebios/drivers.h $(P)/vibebios/private-dma.h $(wildcard $(P)/*.h) $(wildcard $(P)/abi/*.h) $(P)/Makefile VERSION | $(B)
	$(CC_ARM) $(CFLAGS) -DVM_IO_CANCEL_TEST=1 -c $< -o $@
$(B)/io-cancel-ramfs.vrf: $(B)/app-init.elf $(B)/app-sh.elf $(B)/app-hello.elf $(B)/app-service.elf $(B)/app-io-cancel.elf $(B)/app-orphan.elf $(B)/app-ports-fixture.elf $(B)/app-file-fixture.elf $(B)/app-posix-fixture.elf $(B)/app-pty-echo.elf $(B)/app-runtime-fixture.elf $(B)/app-runtime-child.elf $(B)/app-net-fixture.elf $(B)/app-windowserver.elf $(B)/app-surface-client.elf $(B)/app-vibepkg.elf $(B)/app-vibesettings.elf $(B)/app-desktop.elf $(P)/apps/motd.txt $(P)/mkramfs.py
	python3 $(P)/mkramfs.py $@ /sbin/init=$(B)/app-init.elf /bin/sh=$(B)/app-sh.elf /bin/hello=$(B)/app-hello.elf /bin/service=$(B)/app-service.elf /bin/io-cancel=$(B)/app-io-cancel.elf /bin/orphan=$(B)/app-orphan.elf /bin/ports-fixture=$(B)/app-ports-fixture.elf /bin/file-fixture=$(B)/app-file-fixture.elf /bin/posix-fixture=$(B)/app-posix-fixture.elf /bin/pty-echo=$(B)/app-pty-echo.elf /bin/runtime-fixture=$(B)/app-runtime-fixture.elf /bin/runtime-child=$(B)/app-runtime-child.elf /bin/net-fixture=$(B)/app-net-fixture.elf /sbin/windowserver=$(B)/app-windowserver.elf /bin/surface-client=$(B)/app-surface-client.elf /bin/vibepkg=$(B)/app-vibepkg.elf /bin/vibesettings=$(B)/app-vibesettings.elf /bin/desktop=$(B)/app-desktop.elf /etc/motd=$(P)/apps/motd.txt
$(B)/payload-io-cancel.o: $(P)/payload.S $(B)/worker.elf $(B)/io-cancel-ramfs.vrf | $(B)
	$(CC_ARM) $(CFLAGS) -DVM_INITRAMFS_IMAGE='"$(B)/io-cancel-ramfs.vrf"' -c $< -o $@
$(B)/io-cancel-test.elf: $(B)/boot.o $(B)/main-io-cancel-test.o $(B)/vibebios-qemu.o $(B)/vb-display.o $(B)/vb-input.o $(B)/vb-net.o $(B)/vb-storage-io-cancel.o $(B)/vb-audio.o $(B)/native_entry.o $(B)/payload-io-cancel.o $(P)/linker.ld
	$(LD_ARM) -nostdlib -T $(P)/linker.ld -z max-page-size=4096 $(filter %.o,$^) -o $@
$(B)/io-cancel-test.img: $(B)/io-cancel-test.elf
	$(OBJCOPY_ARM) -O binary $< $@

.PHONY: test-smp test-vm test-ipc test-guest test-matrix
# The guest runs scheduler, VM and IPC regressions in one boot.
test-smp test-vm test-ipc: test-guest
test-guest: test-prerequisites all disk
	QEMU_CORES=$(QEMU_CORES) QEMU_MEMORY=$(QEMU_MEMORY) python3 $(P)/qemu-test.py "$(QEMU)" $(B)/kernel.img $(B)/disk.ext4 --smoke
test-matrix: test-prerequisites all disk
	@mkdir -p $(B)/matrix
	@set -e; for memory in 128M 512M; do \
		for cores in 1 2 4; do \
			for iteration in 1 2; do \
				log=$(B)/matrix/$$cores-cpu-$$memory-$$iteration.log; \
				QEMU_CORES=$$cores QEMU_MEMORY=$$memory python3 $(P)/qemu-test.py "$(QEMU)" $(B)/kernel.img $(B)/disk.ext4 --smoke > "$$log" 2>&1 || { cat "$$log"; exit 1; }; \
				echo "[MATRIX] PASS $$cores CPUs $$memory run $$iteration"; \
			done; \
		done; \
	done

.PHONY: test-fdt
test-fdt: test-prerequisites $(B)/fdt-test $(B)/qemu-fixture.dtb
	$(B)/fdt-test $(B)/qemu-fixture.dtb
$(B)/fdt-test: $(P)/fdt-test.c $(P)/fdt.h $(P)/vibekit.h $(P)/qemu-platform.h $(P)/physmem.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror $< -o $@
$(B)/qemu-fixture.dtb: $(P)/Makefile | $(B)
	$(QEMU) -M virt,gic-version=2,secure=off,virtualization=off,dumpdtb=$@ -cpu cortex-a53 -smp 4 -m 128M -nographic -monitor none -nodefaults

.PHONY: test-fdt-sanitize
test-fdt-sanitize: $(B)/fdt-test-sanitize $(B)/qemu-fixture.dtb
	$(B)/fdt-test-sanitize $(B)/qemu-fixture.dtb
$(B)/fdt-test-sanitize: $(P)/fdt-test.c $(P)/fdt.h $(P)/vibekit.h $(P)/qemu-platform.h $(P)/physmem.h | $(B)
	$(HOST_CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fno-pie -no-pie -fsanitize=address,undefined $< -o $@

.PHONY: dma-test
dma-test: $(B)/dma-test
	$(B)/dma-test
$(B)/dma-test: $(P)/dma-test.c $(P)/dma.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror $< -o $@

.PHONY: physmem-test
physmem-test: $(B)/physmem-test
	$(B)/physmem-test
$(B)/physmem-test: $(P)/physmem-test.c $(P)/physmem.h $(P)/vm_pages.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror $< -o $@

.PHONY: time-test
time-test: $(B)/time-test
	$(B)/time-test
$(B)/time-test: $(P)/time-test.c $(P)/vm_clock.h $(P)/abi/vm_time.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror $< -o $@

.PHONY: zone-test
zone-test: $(B)/zone-test
	$(B)/zone-test
$(B)/zone-test: $(P)/zone-test.c $(P)/zone.h $(P)/vm_pages.h $(P)/physmem.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror $< -o $@

.PHONY: futex-test
futex-test: $(B)/futex-test
	$(B)/futex-test
$(B)/futex-test: $(P)/futex-test.c $(P)/futex.h $(P)/mutex_sched.h $(P)/sched.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror $< -o $@

.PHONY: port-space-test
port-space-test: $(B)/port-space-test
	$(B)/port-space-test
$(B)/port-space-test: $(P)/port-space-test.c $(P)/port_space.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror $< -o $@

.PHONY: extent-run-test
extent-run-test: $(B)/extent-run-test
	$(B)/extent-run-test
$(B)/extent-run-test: $(P)/extent-run-test.c $(P)/extent-run.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror $< -o $@

.PHONY: test-file
test-file: test-prerequisites $(B)/io-cancel-test.img disk
	python3 $(P)/qemu-test.py "$(QEMU)" $(B)/io-cancel-test.img $(B)/disk.ext4 --file > $(B)/file-test.log 2>&1 || { cat $(B)/file-test.log; exit 1; }
	@cat $(B)/file-test.log

# Optional independent library verifier, requires libext2fs development headers.
.PHONY: verify-large
$(B)/verify-large: $(P)/verify-large.c | $(B)
	$(HOST_CC) -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror $< -lext2fs -lcom_err -o $@
verify-large: metadata-test $(B)/verify-large
	$(B)/verify-large $(B)/disk.ext4 $(B)/meta-large.ext4 $(B)/meta-fragmented.ext4 $(B)/meta-clean.ext4

.PHONY: disk-multi multigroup-test verify-multi test-multi
# The deterministic two-group fixture generator requires libext2fs-dev.
disk-multi: $(B)/disk-multi.ext4
$(B)/disk-multi.ext4: $(B)/app-hello.elf $(P)/mkdisk.sh $(P)/make-fixture.c | $(B)
	$(P)/mkdisk.sh $@ $< --multi
$(B)/multigroup-test: $(P)/multigroup-test.c $(P)/tx-test.c $(P)/metadata.h $(P)/tx.h $(P)/group-layout.h $(P)/recovery.h $(P)/persist.h $(P)/extent-tree.h $(P)/extent-run.h $(P)/abi/storage_limits.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation $< -o $@
multigroup-test: $(B)/multigroup-test disk-multi
	$(B)/multigroup-test $(B)/disk-multi.ext4 $(B)
	@if command -v e2fsck >/dev/null 2>&1; then e2fsck -fn $(B)/multi-cross.ext4 && e2fsck -fn $(B)/multi-clean.ext4; else echo 'e2fsck unavailable: independent fsck not run'; fi
$(B)/verify-multi: $(P)/verify-multi.c | $(B)
	$(HOST_CC) -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror $< -lext2fs -lcom_err -o $@
verify-multi: multigroup-test $(B)/verify-multi
	$(B)/verify-multi $(B)/disk-multi.ext4 $(B)/multi-cross.ext4 $(B)/multi-clean.ext4
test-multi: test-prerequisites all multigroup-test
	python3 $(P)/qemu-test.py "$(QEMU)" $(B)/kernel.img $(B)/disk-multi.ext4 --multi $(B)
test-all: test-multi

.PHONY: range-test verify-range
$(B)/range-test: $(P)/range-test.c $(P)/tx-test.c $(wildcard $(P)/*.h) $(wildcard $(P)/abi/*.h) | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation $< -o $@
range-test: $(B)/range-test disk
	$(B)/range-test $(B)/disk.ext4 $(B)
	@if command -v e2fsck >/dev/null 2>&1; then e2fsck -fn $(B)/range-large.ext4 && e2fsck -fn $(B)/range-clean.ext4; else echo 'e2fsck unavailable: range external fsck not run'; fi
$(B)/verify-range: $(P)/verify-range.c | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror $< -lext2fs -lcom_err -o $@
verify-range: range-test $(B)/verify-range
	$(B)/verify-range $(B)/disk.ext4 $(B)/range-large.ext4 $(B)/range-clean.ext4
test: range-test
test-crash: range-test

.PHONY: tree-link-test disk-wide wide-test verify-tree-wide test-wide
$(B)/tree-link-test: $(P)/tree-link-test.c $(P)/range-test.c $(P)/tx-test.c $(wildcard $(P)/*.h) $(wildcard $(P)/abi/*.h) | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation $< -o $@
tree-link-test: $(B)/tree-link-test disk
	$(B)/tree-link-test $(B)/disk.ext4 $(B)
	@if command -v e2fsck >/dev/null 2>&1; then e2fsck -fn $(B)/tree-links.ext4 && e2fsck -fn $(B)/tree-clean.ext4; else echo 'e2fsck unavailable: tree external fsck not run'; fi
$(B)/disk-wide.ext4: $(B)/app-hello.elf $(P)/mkdisk.sh $(P)/make-fixture.c | $(B)
	$(P)/mkdisk.sh $@ $< --wide
disk-wide: $(B)/disk-wide.ext4
$(B)/disk-wide.ext4.gz: $(B)/disk-wide.ext4
	gzip -n -c $< > $@
$(B)/wide-test: $(P)/wide-test.c $(wildcard $(P)/*.h) $(wildcard $(P)/abi/*.h) | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation $< -o $@
wide-test: $(B)/wide-test disk-wide
	cp --sparse=always $(B)/disk-wide.ext4 $(B)/wide-after.ext4
	$(B)/wide-test $(B)/wide-after.ext4
	@if command -v e2fsck >/dev/null 2>&1; then e2fsck -fn $(B)/wide-after.ext4; else echo 'e2fsck unavailable: wide external fsck not run'; fi
$(B)/verify-tree-wide: $(P)/verify-tree-wide.c | $(B)
	$(HOST_CC) -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror $< -lext2fs -lcom_err -o $@
verify-tree-wide: tree-link-test wide-test $(B)/verify-tree-wide
	$(B)/verify-tree-wide $(B)/disk.ext4 $(B)/tree-links.ext4 $(B)/tree-clean.ext4 $(B)/disk-wide.ext4 $(B)/wide-after.ext4
test-wide: test-prerequisites all $(B)/disk-wide.ext4.gz
	python3 $(P)/qemu-test.py "$(QEMU)" $(B)/kernel.img $(B)/disk-wide.ext4.gz --wide
test: tree-link-test wide-test
test-crash: tree-link-test wide-test
test-all: test-wide

# Optional sparse >4 GiB volume; exercises a second ownership-audit window.
.PHONY: wide-window-test
wide-window-test: $(B)/wide-test $(B)/app-hello.elf
	$(P)/mkdisk.sh $(B)/disk-window.ext4 $(B)/app-hello.elf --wide-window
	$(B)/wide-test $(B)/disk-window.ext4
	@if command -v e2fsck >/dev/null 2>&1; then e2fsck -fn $(B)/disk-window.ext4; fi

# Public initial userspace SDK. No host libc is linked into native ELF apps.
AR_ARM ?= $(CROSS_COMPILE)ar
SDK_CFLAGS := $(CFLAGS) -Isdk/include
$(B)/sdk-strings.o: sdk/src/strings.c sdk/include/vibe/libc.h $(wildcard $(P)/abi/*.h) | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(B)/sdk-syscall.o: sdk/src/syscall-arm64.c sdk/include/vibe/libc.h $(wildcard $(P)/abi/*.h) | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(B)/libvibe.a: $(B)/sdk-strings.o $(B)/sdk-syscall.o $(B)/sdk-env.o $(B)/sdk-heap.o $(B)/sdk-format.o
	$(AR_ARM) rcs $@ $^
.PHONY: sdk
sdk: $(B)/libvibe.a
$(B)/app-posix-fixture.o: $(P)/apps/posix-fixture.c $(P)/apps/lib.h sdk/include/vibe/libc.h | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(B)/app-pty-echo.o: $(P)/apps/pty-echo.c sdk/include/vibe/libc.h | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(B)/app-posix-fixture.elf: $(B)/app-posix-fixture.o $(B)/libvibe.a $(P)/abi/user.ld
	$(LD_ARM) -nostdlib -T $(P)/abi/user.ld -z max-page-size=4096 $(filter %.o %.a,$^) -o $@
$(B)/app-pty-echo.elf: $(B)/app-pty-echo.o $(B)/libvibe.a $(P)/abi/user.ld
	$(LD_ARM) -nostdlib -T $(P)/abi/user.ld -z max-page-size=4096 $(filter %.o %.a,$^) -o $@

.PHONY: symlink-test pty-test sdk-test test-posix verify-symlinks
$(B)/symlink-test: $(P)/symlink-test.c $(P)/range-test.c $(P)/tx-test.c $(wildcard $(P)/*.h) $(wildcard $(P)/abi/*.h) | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation $< -o $@
symlink-test: $(B)/symlink-test disk
	$(B)/symlink-test $(B)/disk.ext4 $(B)
	@if command -v e2fsck >/dev/null 2>&1; then e2fsck -fn $(B)/symlinks.ext4 && e2fsck -fn $(B)/symlink-clean.ext4; else echo 'e2fsck unavailable: symlink external fsck not run'; fi
$(B)/pty-test: $(P)/pty-test.c $(P)/services.h $(P)/vfs.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation $< -o $@
pty-test: $(B)/pty-test
	$(B)/pty-test
$(B)/sdk-test: $(P)/sdk-test.c sdk/src/strings.c sdk/include/vibe/libc.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -fno-builtin -I$(P) -Isdk/include $(filter %.c,$^) -o $@
sdk-test: $(B)/sdk-test
	$(B)/sdk-test
host-test: pty-test sdk-test
test: symlink-test
test-crash: symlink-test
test-posix: test-prerequisites $(B)/io-cancel-test.img disk
	python3 $(P)/qemu-test.py "$(QEMU)" $(B)/io-cancel-test.img $(B)/disk.ext4 --posix
test-all: test-posix
$(B)/verify-symlinks: $(P)/verify-symlinks.c $(P)/verify-tree-wide.c | $(B)
	$(HOST_CC) -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror $< -lext2fs -lcom_err -o $@
verify-symlinks: symlink-test $(B)/verify-symlinks
	$(B)/verify-symlinks $(B)/disk.ext4 $(B)/symlinks.ext4 $(B)/symlink-clean.ext4

# SDK runtime and independent host checks.
$(B)/sdk-%.o: sdk/src/%.c sdk/include/vibe/libc.h $(wildcard $(P)/abi/*.h) | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(B)/crt-arm64.o: sdk/src/crt-arm64.S | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
sdk: $(B)/crt-arm64.o
.PHONY: bulk-host-test
bulk-host-test: $(B)/launch-test $(B)/termios-test $(B)/runtime-test $(B)/net-test
	$(B)/launch-test
	$(B)/termios-test
	$(B)/runtime-test
	$(B)/net-test
$(B)/launch-test: $(P)/launch-test.c $(P)/launch.h $(P)/argv.h $(P)/abi/process_calls.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation $< -o $@
$(B)/termios-test: $(P)/termios-test.c $(P)/services.h $(P)/abi/process_calls.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation $< -o $@
$(B)/runtime-test: $(P)/runtime-test.c sdk/src/heap.c sdk/src/format.c sdk/src/env.c sdk/src/strings.c sdk/include/vibe/libc.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -fno-builtin -I$(P) -Isdk/include $(filter %.c,$^) -o $@
$(B)/net-test: $(P)/net-test.c $(P)/net.h $(P)/tcp.h $(P)/dhcp.h $(P)/abi/network_calls.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation $< -o $@
host-test: bulk-host-test
$(B)/app-sh.elf: $(B)/app-sh.o $(B)/sdk-strings.o $(P)/abi/user.ld
	$(LD_ARM) -nostdlib -T $(P)/abi/user.ld -z max-page-size=4096 $(filter %.o,$^) -o $@

$(B)/sdk-ui.o: sdk/src/ui.c sdk/include/vibe/ui.h sdk/src/ui-font.h | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(B)/libvibeui.a: $(B)/sdk-ui.o
	$(AR_ARM) rcs $@ $^
sdk: $(B)/libvibeui.a
BULK_APPS := runtime-fixture runtime-child net-fixture windowserver surface-client vibepkg vibesettings
$(addprefix $(B)/app-,$(addsuffix .o,$(BULK_APPS))): $(B)/app-%.o: $(P)/apps/%.c $(P)/apps/lib.h $(wildcard sdk/include/vibe/*.h) $(wildcard $(P)/abi/*.h) | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(addprefix $(B)/app-,$(addsuffix .elf,$(BULK_APPS))): $(B)/app-%.elf: $(B)/app-%.o $(B)/crt-arm64.o $(B)/libvibe.a $(B)/libvibeui.a $(P)/abi/user.ld
	$(LD_ARM) -nostdlib $(NATIVE_APP_LDFLAGS) -T $(P)/abi/user.ld -z max-page-size=4096 $(filter %.o %.a,$^) -o $@
$(B)/ui-test: $(P)/ui-test.c $(P)/gpu-wire.h $(P)/input.h sdk/src/ui.c sdk/include/vibe/ui.h sdk/src/ui-font.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation -Isdk/include $(filter %.c,$^) -o $@
.PHONY: ui-test
ui-test: $(B)/ui-test
	$(B)/ui-test
host-test: ui-test

.PHONY: test-bulk
test-bulk: test-prerequisites $(B)/io-cancel-test.img disk
	python3 $(P)/qemu-test.py "$(QEMU)" $(B)/io-cancel-test.img $(B)/disk.ext4 --bulk
test-all: test-bulk

UPDATE_CRYPTO := vendor/monocypher
UPDATE_CRYPTO_HEADERS := $(wildcard $(UPDATE_CRYPTO)/*.h)
$(B)/app-vibepkg.o: private SDK_CFLAGS += -I$(UPDATE_CRYPTO)
$(B)/app-vibepkg.o: $(P)/apps/pkg-v2.h $(P)/apps/pkg-v2-fs.h $(P)/apps/pkg-v3.h $(P)/apps/pkg-fetch.h $(P)/apps/pkg-sha256.h $(UPDATE_CRYPTO_HEADERS)
$(B)/app-vibepkg.elf: private NATIVE_APP_LDFLAGS := --gc-sections
$(B)/app-vibepkg.elf: $(B)/monocypher.o $(B)/monocypher-ed25519.o
$(B)/monocypher.o $(B)/monocypher-ed25519.o: $(B)/%.o: $(UPDATE_CRYPTO)/%.c $(UPDATE_CRYPTO_HEADERS) $(P)/Makefile | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -ffunction-sections -fdata-sections -c $< -o $@

.PHONY: test-vibepkg
test-vibepkg: test-prerequisites all disk $(B)/app-hello.elf
	python3 $(P)/qemu-test.py "$(QEMU)" $(B)/kernel.img $(B)/disk.ext4 --vibepkg $(B)/app-hello.elf

test-all: test-vibepkg

$(B)/app-windowserver.o $(B)/app-vibesettings.o: $(P)/apps/desktop-settings.h

.PHONY: test-vibesettings
test-vibesettings: test-prerequisites all disk ui-test
	python3 $(P)/qemu-test.py "$(QEMU)" $(B)/kernel.img $(B)/disk.ext4 --vibesettings

test-all: test-vibesettings

.PHONY: test-vibeupdate
test-vibeupdate: test-prerequisites all disk $(B)/app-hello.elf
	python3 $(P)/qemu-test.py "$(QEMU)" $(B)/kernel.img $(B)/disk.ext4 --vibeupdate $(B)/app-hello.elf

test-all: test-vibeupdate

# Shared-kernel Full HD desktop, native user process, no disk install needed.
$(B)/app-desktop.o: VibeDesktopKDE/desktop.c $(wildcard VibeDesktopKDE/*.h) $(wildcard sdk/include/vibe/*.h) $(wildcard $(P)/abi/*.h) | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(B)/app-desktop.elf: $(B)/app-desktop.o $(B)/crt-arm64.o $(B)/libvibe.a $(B)/libvibeui.a VibeDesktopKDE/desktop.ld
	$(LD_ARM) -nostdlib -T VibeDesktopKDE/desktop.ld -z max-page-size=4096 $(filter %.o %.a,$^) -o $@

$(B)/app-sh.o: $(P)/apps/shell-text.h
$(B)/shell-text-test: $(P)/shell-text-test.c $(P)/apps/shell-text.h $(P)/argv.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation -I$(P) $< -o $@
.PHONY: shell-text-test
shell-text-test: $(B)/shell-text-test
	$(B)/shell-text-test
host-test: shell-text-test

.PHONY: test-desktop-preview
test-desktop-preview: test-prerequisites all
	QEMU_CORES=4 QEMU_MEMORY=512M python3 $(P)/qemu-test.py "$(QEMU)" $(B)/kernel.img prebuilt/v0.16.0/disk.ext4 --desktop-preview

$(B)/app-nslookup.o: $(P)/apps/nslookup.c $(P)/apps/dns-wire.h $(wildcard $(P)/abi/*.h) $(wildcard sdk/include/vibe/*.h) | $(B)
	$(CC_ARM) $(CFLAGS) -Isdk/include -c $< -o $@
$(B)/app-nslookup.elf: $(B)/app-nslookup.o $(B)/crt-arm64.o $(B)/libvibe.a $(P)/abi/user.ld
	$(LD_ARM) -nostdlib -T $(P)/abi/user.ld -z max-page-size=4096 $(filter %.o %.a,$^) -o $@

$(B)/app-vibecalc.o: $(P)/apps/vibecalc.c $(P)/apps/calc-model.h $(wildcard sdk/include/vibe/*.h) $(wildcard $(P)/abi/*.h) | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(B)/app-vibecalc.elf: $(B)/app-vibecalc.o $(B)/crt-arm64.o $(B)/libvibe.a $(B)/libvibeui.a $(P)/abi/user.ld
	$(LD_ARM) -nostdlib -T $(P)/abi/user.ld -z max-page-size=4096 $(filter %.o %.a,$^) -o $@

$(B)/app-httpget.o: $(P)/apps/httpget.c $(wildcard $(P)/abi/*.h) $(wildcard sdk/include/vibe/*.h) | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(B)/app-httpget.elf: $(B)/app-httpget.o $(B)/crt-arm64.o $(B)/libvibe.a $(P)/abi/user.ld
	$(LD_ARM) -nostdlib -T $(P)/abi/user.ld -z max-page-size=4096 $(filter %.o %.a,$^) -o $@
.PHONY: tcp-test
tcp-test: $(B)/tcp-test
	$(B)/tcp-test
$(B)/tcp-test: $(P)/tcp-test.c $(P)/tcp.h $(P)/dhcp.h $(P)/net.h $(P)/abi/network_calls.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation $< -o $@
host-test: tcp-test

.PHONY: dhcp-test
dhcp-test: $(B)/dhcp-test
	$(B)/dhcp-test
$(B)/dhcp-test: $(P)/dhcp-test.c $(P)/dhcp.h $(P)/tcp.h $(P)/net.h $(P)/abi/network_calls.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation $< -o $@
host-test: dhcp-test

$(B)/app-vibeutils.o: $(P)/apps/vibeutils.c $(P)/apps/coreutils.h $(P)/apps/pkg-sha256.h $(wildcard $(P)/abi/*.h) $(wildcard sdk/include/vibe/*.h) | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(B)/app-vibeutils.elf: $(B)/app-vibeutils.o $(B)/crt-arm64.o $(B)/libvibe.a $(P)/abi/user.ld
	$(LD_ARM) -nostdlib -T $(P)/abi/user.ld -z max-page-size=4096 $(filter %.o %.a,$^) -o $@

.PHONY: coreutils-test httpget-test
coreutils-test: $(B)/vibeutils-test
	$(B)/vibeutils-test
$(B)/vibeutils-test: $(P)/vibeutils-test.c $(P)/apps/vibeutils.c $(P)/apps/pkg-sha256.h | $(B)
	$(HOST_CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isdk/include -I$(P) $< -o $@
httpget-test: $(B)/httpget-test
	$(B)/httpget-test
$(B)/httpget-test: $(P)/httpget-test.c $(P)/apps/httpget.c | $(B)
	$(HOST_CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isdk/include -I$(P) $< -o $@
host-test: coreutils-test httpget-test

$(B)/app-sshd.o: $(P)/apps/sshd.c $(P)/apps/sftp-mini.h $(P)/apps/ssh-sha256.h $(UPDATE_CRYPTO_HEADERS) $(wildcard $(P)/abi/*.h) $(wildcard sdk/include/vibe/*.h) | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -I$(UPDATE_CRYPTO) -ffunction-sections -fdata-sections -c $< -o $@
$(B)/app-sshd.elf: $(B)/app-sshd.o $(B)/crt-arm64.o $(B)/libvibe.a $(B)/monocypher.o $(B)/monocypher-ed25519.o $(P)/abi/user.ld
	$(LD_ARM) -nostdlib --gc-sections -T $(P)/abi/user.ld -z max-page-size=4096 $(filter %.o %.a,$^) -o $@

$(B)/app-vpkg2.elf: $(B)/app-vibepkg.o $(B)/crt-arm64.o $(B)/libvibe.a $(B)/monocypher.o $(B)/monocypher-ed25519.o ports/tinycc/bootstrap/extended.ld
	$(LD_ARM) -nostdlib --gc-sections -T ports/tinycc/bootstrap/extended.ld -z max-page-size=4096 $(filter %.o %.a,$^) -o $@

# Full-HD Pi desktop; same ABI as QEMU.
$(B)/app-desktop-pi.o: VibeDesktopKDE/desktop.c $(wildcard VibeDesktopKDE/*.h) $(wildcard sdk/include/vibe/*.h) $(wildcard $(P)/abi/*.h) | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -DVM_PI_DESKTOP -c $< -o $@
$(B)/app-desktop-pi.elf: $(B)/app-desktop-pi.o $(B)/crt-arm64.o $(B)/libvibe.a $(B)/libvibeui.a VibeDesktopKDE/desktop.ld
	$(LD_ARM) -nostdlib -T VibeDesktopKDE/desktop.ld -z max-page-size=4096 $(filter %.o %.a,$^) -o $@

$(B)/vb-storage-bio.o: $(P)/vibebios/storage.c $(wildcard $(P)/vibebios/*.h) $(wildcard $(P)/*.h) | $(B)
	$(CC_ARM) $(CFLAGS) -DVM_BIO_TEST=1 -c $< -o $@

$(B)/vb-storage-io-cancel.o: $(P)/vibebios/storage.c $(wildcard $(P)/vibebios/*.h) $(wildcard $(P)/*.h) | $(B)
	$(CC_ARM) $(CFLAGS) -DVM_IO_CANCEL_TEST=1 -c $< -o $@

# Bounded TCP RX/FD performance regression, no ARM64 tools needed.
.PHONY: net-perf-test
net-perf-test: $(B)/net-perf-test
	$(B)/net-perf-test
$(B)/net-perf-test: $(P)/net-perf-test.c $(P)/net-fd.h $(P)/tcp.h $(P)/net.h $(P)/dhcp.h $(P)/abi/network_calls.h $(P)/abi/socket_calls.h $(P)/abi/posix_calls.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation $< -o $@
host-test: net-perf-test
