#ifndef U_SERVICES_TEST_H
#define U_SERVICES_TEST_H
#include "stream.h"
#include "abi/task_control.h"
static int services_test(void){
 unsigned f[2];uint64_t value=0;
 long notice=call(VM_SYS_CHILD_EVENT,0,0,0);
 if((notice!=-11&&notice!=VM_SIGCHLD)||call(VM_SYS_CHILD_EVENT,2,0,0)!=-110)return 25;
 if(call(60,0x40080000,0,0)!=-14||call(60,(uintptr_t)f,0,0))return 1;
 if(seek(f[0],0,0)!=-29||write(f[0],"x",1)!=-9||read(f[1],&value,1)!=-9||close(f[0])||write(f[1],"x",1)!=-32||close(f[1]))return 2;
 if(call(60,(uintptr_t)f,0,0)||close(f[1])||read(f[0],&value,1)||close(f[0]))return 3;
 long port=call(62,0,0,0);if(port<0)return 4;
 if(call(64,port,(uintptr_t)&value,0)!=-11||call(64,port,(uintptr_t)&value,2)!=-110||call(64,port,0x40080000,0)!=-14)return 5;
 if(call(60,(uintptr_t)f,0,0))return 6;
 long h=call(61,(uintptr_t)"/bin/service",f[1],port);if(h<0||close(f[1]))return 7;
 if(call(64,port,(uintptr_t)&value,300)!=0||value!=0x12345678)return 8;
 /* The producer cannot complete until we drain the bounded ring. */
 for(unsigned j=0;!call(66,0,0,0)&&j<300;j++)sleep(1);
 if(!call(66,0,0,0))return 9;
 if(call(VM_SYS_CHILD_CONTROL,h,VM_CHILD_SUSPEND,0)||call(VM_SYS_CHILD_CONTROL,h,VM_CHILD_SUSPENDED,0)!=1)return 19;
 unsigned char b[137];unsigned pos=0;for(;;){long n=read(f[0],b,sizeof(b));if(n<0)return 10;if(!n)break;if(!pos&&(call(VM_SYS_CHILD_CONTROL,h,VM_CHILD_SUSPENDED,0)!=1||call(VM_SYS_CHILD_CONTROL,h,VM_CHILD_RESUME,0)))return 20;for(long j=0;j<n;j++)if(b[j]!=(unsigned char)(pos++%251))return 11;if(pos>STREAM_BYTES)return 12;}
 if(pos!=STREAM_BYTES||close(f[0])||wait(h)||call(65,port,0,0)||call(63,port,1,0)!=-3)return 13;
 if(call(VM_SYS_CHILD_EVENT,0,0,0)!=VM_SIGCHLD||call(VM_SYS_CHILD_EVENT,0,0,0)!=-11)return 26;
 long newer=call(62,0,0,0);if(newer<0||newer==port||call(63,port,1,0)!=-3)return 14;
 for(unsigned j=0;j<8;j++)if(call(63,newer,j,0))return 15;
 if(call(63,newer,9,0)!=-11)return 16;
 for(unsigned j=0;j<8;j++)if(call(64,newer,(uintptr_t)&value,0)||value!=j)return 17;
 if(call(65,newer,0,0))return 18;
 if(call(VM_SYS_CHILD_CONTROL,h,VM_CHILD_RESUME,0)!=-3)return 21;
 for(unsigned index=0;index<2;index++){
    unsigned signal=index?VM_SIGINT:VM_SIGTERM;
    long mailbox=call(62,0,0,0);if(mailbox<0||call(60,(uintptr_t)f,0,0))return 22;
    long child=call(61,(uintptr_t)"/bin/service",f[1],mailbox);
    if(child<0||close(f[1])||call(64,mailbox,(uintptr_t)&value,300)||value!=0x12345678)return 23;
    if(call(VM_SYS_SIGNAL_CHILD,child,1,0)!=-22||call(VM_SYS_SIGNAL_CHILD,child,signal,0)||
       wait(child)!=128+(long)signal||close(f[0])||call(65,mailbox,0,0))return 24;
 }
 print("[MACH] PASS child suspend, resume and default signals\n");
 print("[SERVICES] PASS blocking pipe, EOF, EPIPE, dynamic port, rights, timeout, stale handles\n");return 0;
}
#endif
