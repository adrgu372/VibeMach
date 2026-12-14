#!/usr/bin/env python3
"""Measure the boot image and the resident static memory separately."""
import argparse
import pathlib
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=pathlib.Path)
    parser.add_argument("--cross", default="aarch64-linux-gnu-")
    parser.add_argument("--core-budget", type=int, default=1048576)
    parser.add_argument("--boot-budget", type=int, default=0)
    args = parser.parse_args()
    if args.core_budget < 0 or args.boot_budget < 0:
        parser.error("budgets must be nonnegative; zero disables the check")
    elf = args.build / "kernel.elf"
    image_bytes = (args.build / "kernel.img").stat().st_size
    initramfs_bytes = (args.build / "initramfs.vrf").stat().st_size
    symbols = {}
    output = subprocess.check_output([args.cross + "nm", "-S", str(elf)], text=True)
    for line in output.splitlines():
        fields = line.split()
        if len(fields) >= 3:
            symbols[fields[-1]] = tuple(int(value, 16) for value in fields[:-2])

    def span(first, end):
        return symbols[end][0] - symbols[first][0]

    bss_bytes = span("__bss_start", "__bss_end")
    payload_bytes = span("worker_start", "worker_end")
    if span("ramfs_start", "ramfs_end") != initramfs_bytes:
        raise SystemExit("InitRAMFS size differs from the embedded payload")

    core_bytes = image_bytes - initramfs_bytes - payload_bytes
    measurements = (
        ("Complete boot image", image_bytes),
        ("Kernel image excluding InitRAMFS and regression worker", core_bytes),
        ("Embedded InitRAMFS", initramfs_bytes),
        ("Embedded regression worker ELF", payload_bytes),
        ("Static BSS", bss_bytes),
        ("General kernel heap", 0),
        ("Reserved CPU stacks (in BSS)", symbols["cpu_stacks"][1]),
        ("Reserved user stacks (in BSS)", symbols["stacks"][1]),
        ("Reserved user images (in BSS)", symbols["images"][1]),
        ("Reserved driver DMA pool (in BSS)", symbols["dma_pages"][1]),
        ("Total static boot memory including alignment", span("_start", "__bss_end")),
    )
    for label, amount in measurements:
        print(f"{label}: {amount} bytes")
    print(f"Configured core budget: {args.core_budget or 'disabled'}")
    print(f"Configured boot image budget: {args.boot_budget or 'disabled'}")
    if args.core_budget and core_bytes > args.core_budget:
        raise SystemExit("Kernel core exceeds configured budget; review or override CORE_BUDGET_BYTES")
    if args.boot_budget and image_bytes > args.boot_budget:
        raise SystemExit("Boot image exceeds configured BOOT_BUDGET_BYTES")


if __name__ == "__main__":
    main()
