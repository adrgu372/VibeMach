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
$(B)/main.o: $(P)/main.c $(wildcard $(P)/*.h) $(wildcard $(P)/abi/*.h) $(P)/Makefile VERSION | $(B)
	$(CC_ARM) $(CFLAGS) -c $< -o $@
$(B)/kernel.elf: $(B)/boot.o $(B)/main.o $(B)/native_entry.o $(B)/payload.o $(P)/linker.ld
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
$(B)/initramfs.vrf: $(B)/app-init.elf $(B)/app-sh.elf $(B)/app-hello.elf $(B)/app-service.elf $(B)/app-desktop-demo.elf $(B)/app-surface-client.elf $(P)/apps/motd.txt $(P)/mkramfs.py
	python3 $(P)/mkramfs.py $@ /sbin/init=$(B)/app-init.elf /bin/sh=$(B)/app-sh.elf /bin/hello=$(B)/app-hello.elf /bin/service=$(B)/app-service.elf /bin/desktop-demo=$(B)/app-desktop-demo.elf /bin/surface-client=$(B)/app-surface-client.elf /etc/motd=$(P)/apps/motd.txt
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
$(B)/pi-v3d.o: $(V3D)/v3d.c $(V3D)/v3d.h $(V3D)/v3d_cl.h $(V3D)/v3d_draw.h | $(B)
	$(CC_ARM) $(CFLAGS) -c $< -o $@
$(B)/v3d-packet-test: $(V3D)/packet-test.c $(V3D)/v3d_cl.h $(V3D)/v3d_draw.h | $(B)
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
$(B)/main-bio-test.o: $(P)/main.c $(wildcard $(P)/*.h) $(wildcard $(P)/abi/*.h) $(P)/Makefile VERSION | $(B)
	$(CC_ARM) $(CFLAGS) -DVM_BIO_TEST=1 -c $< -o $@
$(B)/bio-test.elf: $(B)/boot.o $(B)/main-bio-test.o $(B)/native_entry.o $(B)/payload.o $(P)/linker.ld
	$(LD_ARM) -nostdlib -T $(P)/linker.ld -z max-page-size=4096 $(filter %.o,$^) -o $@
$(B)/bio-test.img: $(B)/bio-test.elf
	$(OBJCOPY_ARM) -O binary $< $@

.PHONY: test-io-cancel
test-io-cancel: test-prerequisites $(B)/io-cancel-test.img disk
	python3 $(P)/qemu-test.py "$(QEMU)" $(B)/io-cancel-test.img $(B)/disk.ext4 --cancel > $(B)/io-cancel.log 2>&1 || { cat $(B)/io-cancel.log; exit 1; }
	@cat $(B)/io-cancel.log
$(B)/main-io-cancel-test.o: $(P)/main.c $(wildcard $(P)/*.h) $(wildcard $(P)/abi/*.h) $(P)/Makefile VERSION | $(B)
	$(CC_ARM) $(CFLAGS) -DVM_IO_CANCEL_TEST=1 -c $< -o $@
$(B)/io-cancel-ramfs.vrf: $(B)/app-init.elf $(B)/app-sh.elf $(B)/app-hello.elf $(B)/app-service.elf $(B)/app-io-cancel.elf $(B)/app-orphan.elf $(B)/app-ports-fixture.elf $(B)/app-file-fixture.elf $(B)/app-posix-fixture.elf $(B)/app-pty-echo.elf $(B)/app-runtime-fixture.elf $(B)/app-runtime-child.elf $(B)/app-net-fixture.elf $(B)/app-desktop-demo.elf $(B)/app-surface-client.elf $(P)/apps/motd.txt $(P)/mkramfs.py
	python3 $(P)/mkramfs.py $@ /sbin/init=$(B)/app-init.elf /bin/sh=$(B)/app-sh.elf /bin/hello=$(B)/app-hello.elf /bin/service=$(B)/app-service.elf /bin/io-cancel=$(B)/app-io-cancel.elf /bin/orphan=$(B)/app-orphan.elf /bin/ports-fixture=$(B)/app-ports-fixture.elf /bin/file-fixture=$(B)/app-file-fixture.elf /bin/posix-fixture=$(B)/app-posix-fixture.elf /bin/pty-echo=$(B)/app-pty-echo.elf /bin/runtime-fixture=$(B)/app-runtime-fixture.elf /bin/runtime-child=$(B)/app-runtime-child.elf /bin/net-fixture=$(B)/app-net-fixture.elf /bin/desktop-demo=$(B)/app-desktop-demo.elf /bin/surface-client=$(B)/app-surface-client.elf /etc/motd=$(P)/apps/motd.txt
$(B)/payload-io-cancel.o: $(P)/payload.S $(B)/worker.elf $(B)/io-cancel-ramfs.vrf | $(B)
	$(CC_ARM) $(CFLAGS) -DVM_INITRAMFS_IMAGE='"$(B)/io-cancel-ramfs.vrf"' -c $< -o $@
$(B)/io-cancel-test.elf: $(B)/boot.o $(B)/main-io-cancel-test.o $(B)/native_entry.o $(B)/payload-io-cancel.o $(P)/linker.ld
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
$(B)/net-test: $(P)/net-test.c $(P)/net.h $(P)/abi/network_calls.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation $< -o $@
host-test: bulk-host-test
$(B)/app-sh.elf: $(B)/app-sh.o $(B)/sdk-strings.o $(P)/abi/user.ld
	$(LD_ARM) -nostdlib -T $(P)/abi/user.ld -z max-page-size=4096 $(filter %.o,$^) -o $@

$(B)/sdk-ui.o: sdk/src/ui.c sdk/include/vibe/ui.h | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(B)/libvibeui.a: $(B)/sdk-ui.o
	$(AR_ARM) rcs $@ $^
sdk: $(B)/libvibeui.a
BULK_APPS := runtime-fixture runtime-child net-fixture desktop-demo surface-client
$(addprefix $(B)/app-,$(addsuffix .o,$(BULK_APPS))): $(B)/app-%.o: $(P)/apps/%.c $(P)/apps/lib.h $(wildcard sdk/include/vibe/*.h) $(wildcard $(P)/abi/*.h) | $(B)
	$(CC_ARM) $(SDK_CFLAGS) -c $< -o $@
$(addprefix $(B)/app-,$(addsuffix .elf,$(BULK_APPS))): $(B)/app-%.elf: $(B)/app-%.o $(B)/crt-arm64.o $(B)/libvibe.a $(B)/libvibeui.a $(P)/abi/user.ld
	$(LD_ARM) -nostdlib -T $(P)/abi/user.ld -z max-page-size=4096 $(filter %.o %.a,$^) -o $@
$(B)/ui-test: $(P)/ui-test.c $(P)/gpu-wire.h $(P)/input.h sdk/src/ui.c sdk/include/vibe/ui.h | $(B)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation -Isdk/include $(filter %.c,$^) -o $@
.PHONY: ui-test
ui-test: $(B)/ui-test
	$(B)/ui-test
host-test: ui-test

.PHONY: test-bulk
test-bulk: test-prerequisites $(B)/io-cancel-test.img disk
	python3 $(P)/qemu-test.py "$(QEMU)" $(B)/io-cancel-test.img $(B)/disk.ext4 --bulk
test-all: test-bulk
