/* SPDX-License-Identifier: GPL-3.0-only */
/* Only a link/loader-validation fixture; not a runnable TLS program. */
_Thread_local volatile int initialized=19;
_Thread_local volatile int uninitialized;
volatile int regular;
__attribute__((section(".text.start"))) void _start(void){regular=initialized+uninitialized;for(;;){}}
