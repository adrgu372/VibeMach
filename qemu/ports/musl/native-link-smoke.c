/* SPDX-License-Identifier: GPL-3.0-only */
/* Compile INSIDE VibeMach with TinyCC --musl, then execute the result. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void){
    char *p=malloc(128);
    if(!p)return 1;
    strcpy(p,"VIBEMACH NATIVE MUSL LINK PASS");
    FILE *f=fopen("/disk/native-musl.txt","w");
    if(!f){free(p);return 2;}
    if(fputs(p,f)<0||fclose(f)){free(p);return 3;}
    puts(p);free(p);return 7;
}
