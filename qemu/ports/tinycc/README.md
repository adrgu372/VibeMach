# VibeMach TinyCC bootstrap port

Source provenance: `VibeOS(1).zip`, `VibeOS/tinycc/` (existing project
source snapshot). This is the recovered snapshot, not an assertion of
current upstream TinyCC release or security support. The original source
and file headers retain their licenses; see `upstream/COPYING` (LGPL 2.1)
and individual files. VibeMach-specific frontend, bootstrap runtime and
tests carry their own GPL-3.0-only notices. The snapshot's previous VibeOS
platform directory is not used.

Local changes in the recovered sources: target defaults and preprocessor
macro for VibeMach ARM64, disable JIT/backtrace/bounds/semaphore build
options, AOT ELF base 0x81000000, 4 KiB segment alignment, report input
read errors, exclusive output creation and checked output stream closure.
Legacy VibeOS-only debug calls removed. `cc-driver.c` uses the real TCC
compiler, parser, AArch64 code generator, assembler and static linker.
Supports C sources and relocatable ELF objects, -c, -Ipath, -Dname=value,
-Uname and explicit -o. No arbitrary linker scripts, -l options, automatic
musl linkage, JIT, compiler self-rebuild, or production compiler guarantee.
Output must not exist. Source files are limited by native FS constraints.
The bootstrap CRT is a small freestanding runtime, not the musl library.
The compiler executable itself is intended to be linked against the
already validated static musl port; the full compiler build and guest
execution have not been tested in the packaging environment.
