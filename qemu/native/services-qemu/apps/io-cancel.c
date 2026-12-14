#include "lib.h"

#define PATH "/bin/io-cancel"
#define OFFSET 12288u
#define LENGTH 57u

void _start(uint64_t port) {
    unsigned char data[LENGTH];
    if (port) {
        long fd = open("/disk/pattern.bin", 1);
        if (fd < 0 || seek(fd, OFFSET, 0) != OFFSET || call(68, 0, 0, 0))
            exit(1);
        /* The test kernel holds the first doorbell until the parent traps.
         * This blocked read must never return to EL0 in the killed child. */
        read(fd, data, sizeof(data));
        exit(2);
    }

    long notify = call(62, 0, 0, 0);
    if (notify < 0) exit(3);
    long child = call(61, (uintptr_t)PATH, UINT64_MAX, notify);
    if (child < 0) exit(4);
    long active = 0;
    for (unsigned i = 0; i < 60 && !active; ++i) {
        active = call(68, 1, child, 0);
        if (!active) sleep(1);
    }
    if (active != 1 || call(67, child, 0, 0) || wait(child) != 137 ||
        call(67, child, 0, 0) != -3 || call(65, notify, 0, 0)) exit(5);

    long fd = open("/disk/pattern.bin", 1);
    if (fd < 0 || seek(fd, OFFSET, 0) != OFFSET ||
        read(fd, data, sizeof(data)) != sizeof(data) || close(fd)) exit(6);
    for (unsigned i = 0; i < sizeof(data); ++i)
        if (data[i] != (OFFSET + i) % 251u) exit(7);
    print("[BIO] PASS child terminated during actual block I/O\n");
    exit(0);
}
