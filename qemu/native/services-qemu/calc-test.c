/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include "apps/calc-model.h"
static void input(struct calc_model *m,const char *s){for(;*s;s++)calc_key(m,(unsigned)*s);}
int main(void){struct calc_model m={0};input(&m,"12+34=");assert(m.value==46&&!m.error);input(&m,"C9*7-3=");assert(m.value==60&&!m.error);input(&m,"C2-5=");assert(m.value==-3&&!m.error);input(&m,"C100/4=");assert(m.value==25&&!m.error);input(&m,"C4/0=");assert(m.error);input(&m,"C9223372036854775807+1=");assert(m.error);input(&m,"C9223372036854775808");assert(m.error);input(&m,"C0=");assert(!m.error&&!m.value);puts("[CALC] PASS native calculator arithmetic, clear, signed result, division by zero and checked overflow");}
