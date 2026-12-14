#include "lib.h"
#include "abi/port_calls.h"
#include "abi/task_control.h"

#define PATH "/bin/ports-fixture"
#define CHECK_WORD UINT64_C(0x55ab34cd)
#define DEATH_ACK UINT64_C(0x9921abc)

void _start(uint64_t bootstrap) {
    uint64_t value;
    if (bootstrap) {
        long inbox = call(62, 0, 0, 0);
        if (inbox < 0) exit(1);
        long parent_name = call(VM_SYS_PORT_COPY_SEND, inbox, 0, 0);
        if (parent_name < 0 || call(63, bootstrap, parent_name, 0) ||
            call(64, inbox, (uintptr_t)&value, 300)) exit(2);
        if (value == UINT64_MAX) {
            asm volatile("brk #0x412");
            exit(11);
        }
        uint64_t delegated = value;
        if (delegated == (uint64_t)inbox || delegated == bootstrap ||
            call(64, delegated, (uintptr_t)&value, 0) != -13 ||
            call(63, delegated, CHECK_WORD, 0)) exit(3);
        for (unsigned i = 0; i < 300; i++) {
            long dead = call(VM_SYS_PORT_DEAD_NAME, 0, 0, 0);
            if (dead == (long)delegated) {
                if (call(63, delegated, 0, 0) != -3 ||
                    call(VM_SYS_PORT_DEAD_NAME, 0, 0, 0) != -11 ||
                    call(63, bootstrap, DEATH_ACK, 0)) exit(4);
                exit(0);
            }
            if (dead != -11) exit(5);
            sleep(1);
        }
        exit(6);
    }

    long box = call(62, 0, 0, 0), event = call(62, 0, 0, 0);
    if (box < 0 || event < 0) exit(7);
    long child = call(61, (uintptr_t)PATH, UINT64_MAX, box);
    if (child < 0 || call(64, box, (uintptr_t)&value, 300)) exit(8);
    uint64_t child_inbox = value;
    long child_alias = call(VM_SYS_PORT_COPY_SEND, event, child, 0);
    if (child_alias < 0 || call(63, child_inbox, child_alias, 0) ||
        call(64, event, (uintptr_t)&value, 300) || value != CHECK_WORD ||
        call(65, event, 0, 0)) exit(9);
    if (call(64, box, (uintptr_t)&value, 300) || value != DEATH_ACK ||
        wait(child) || call(65, box, 0, 0) || call(63, child_inbox, 0, 0) != -3) exit(10);
    print("[MACH] PASS port namespaces, SEND delegation and dead-name events\n");
    box = call(62, 0, 0, 0);
    long exception = call(62, 0, 0, 0);
    if (box < 0 || exception < 0) exit(11);
    child = call(61, (uintptr_t)PATH, UINT64_MAX, box);
    if (child < 0 || call(64, box, (uintptr_t)&value, 300) ||
        call(VM_SYS_EXCEPTION_SET, child, exception, 0) ||
        call(63, value, UINT64_MAX, 0)) exit(12);
    struct vm_exception report;
    if (call(VM_SYS_EXCEPTION_RECEIVE, exception, (uintptr_t)&report, 300) ||
        report.child != (uint64_t)child || (report.esr >> 26) != 0x3c ||
        (report.esr & 0xffff) != 0x412 || report.far ||
        report.pc < UINT64_C(0x80000000) || report.pc >= UINT64_C(0x80040000) ||
        wait(child) != 128 + VM_SIGSEGV || call(65, box, 0, 0) ||
        call(65, exception, 0, 0)) exit(13);
    print("[MACH] PASS exception port delivery for EL0 trap\n");
    exit(0);
}
