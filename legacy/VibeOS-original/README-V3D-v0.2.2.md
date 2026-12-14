# V3D 0.2.2 - experimental binning correction
Requires V3D 0.2.1. Only v3d.c and v3d_draw.h change. Keep KAPI v4 and the existing v3dtest binary. Preserve a known-good boot kernel and the /etc/v3d_probe opt-in.

The 0.2.1 log shows BFC=0, PCS=1 and INTCTL=7, with the control-list current and end addresses equal. The interrupt flags may include stale events. The out-of-memory flag is a clue, not proof of actual pool exhaustion.

Changes: dedicated 512 KiB initial bin pool, 512 KiB bounded overflow pool, 4 KiB aligned tile-state memory; clear stale interrupt flags; explicit bin completion semaphore (7,4) and render-side wait (8); log pool and bin completion. No arbitrary GPU addresses or unbounded allocation. Preserve the existing clear probe, VPM initialization and fragment shader. No timeout or pixel checks bypassed.

Install from VibeOS project root: unzip -o ~/Downloads/VibeOS-V3D-v0.2.2.zip -d . ; make TARGET=pi -j$(nproc). Copy the new kernel8.img to the card only after build success. Boot and run grep V3D /vibeos.log. Keep /etc/v3d_probe enabled. If the board hangs, remove that marker or restore the previous image. Do not retry failed GPU jobs without restarting.

Expected: both clear tests pass, v0.2.2 pool line, bin PASS with BFC incremented, then triangle checks. If it fails, send all V3D lines. The first failing phase is still important.

Host packet layout/bounds test passed; driver compiled for Cortex-A53 with Clang -O3 -Werror. No full kernel build or physical GPU test performed. This is a diagnostic correction, not a confirmed hardware fix or GLES support.

References: Linux VC4 vc4_validate.c, vc4_render_cl.c, vc4_irq.c, vc4_v3d.c; Broadcom VideoCore IV architecture guide, V3D interrupt and overflow registers.
