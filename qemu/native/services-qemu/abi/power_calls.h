#ifndef VM_POWER_CALLS_H
#define VM_POWER_CALLS_H
/* GPL-3.0-only: explicit confirmation and filesystem-worker serialized power control. */
enum {VM_SYS_POWER=123};
enum {VM_POWER_OFF=1,VM_POWER_REBOOT=2};
#define VM_POWER_CONFIRM 0x564d5057u
#endif
