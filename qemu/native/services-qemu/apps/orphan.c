#include "lib.h"

/* The writer remains blocked when this process exits. The kernel adopts it
 * and cleans up its port and descriptors after the pipe readers disappear. */
void _start(void) {
    unsigned pipe[2];
    uint64_t value;
    long port = call(62, 0, 0, 0);
    if (port < 0 || call(60, (uintptr_t)pipe, 0, 0)) exit(1);
    long child = call(61, (uintptr_t)"/bin/service", pipe[1], port);
    if (child < 0 || close(pipe[1]) || call(64, port, (uintptr_t)&value, 300) ||
        value != 0x12345678) exit(2);
    print("[USER] orphan fixture parent exiting\n");
    exit(0);
}
