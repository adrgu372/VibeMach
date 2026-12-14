# V3D 0.2.1 diagnostic fix
Requires installed V3D 0.2. Replaces only kernel/hal/pizero2w/v3d.c.
Backup current kernel image and source before applying. Keep /etc/v3d_probe.
Initialize VPMBASE to zero before the first triangle, after validated clear tests.
This mirrors Linux VC4 initialization: https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux/+/0dc2a4dac3d04e9e4479aeb0b46172feab1cca0a/drivers/gpu/drm/vc4/vc4_v3d.c
Add failure register diagnostics before resetting the control list executor.
No changes to KAPI, command packets, shader, or user application.
Build: make TARGET=pi -j$(nproc)
After boot: grep V3D /vibeos.log
VPMBASE before/after and CT position, bin memory and debug registers are logged.
If runtime remains disabled, report all V3D lines; do not run v3dtest.
Checks: Clang AArch64 object compilation and existing host packet tests passed.
Hardware execution and full GCC build not tested. This is a hypothesis, not a confirmed fix.
