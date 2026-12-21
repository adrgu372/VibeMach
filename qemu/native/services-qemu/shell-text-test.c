#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "apps/shell-text.h"
static struct st_buffer b[2];
static int load(const char *p,struct st_buffer *out){out->n=0;if(st_eq(p,"/big"))return -27;if(!st_eq(p,"/test"))return -2;return st_add(out,"alpha\nBeta beta\nalpha\nlast",26);}
static void check(const char *line,const char *expected,int rc){char command[256];strcpy(command,line);struct st_buffer *out=0;int r=st_run(command,b,&out,load);assert(r==rc);if(!rc){assert(out&&out->n==strlen(expected)&&!memcmp(out->data,expected,out->n));}}
int main(void){
 check("echo Salut VibeMach | wc -w","2\n",0);
 check("cat /test | grep -in beta","2:Beta beta\n",0);
 check("grep -cF alpha /test","2\n",0);
 check("grep -v alpha /test","Beta beta\nlast\n",0);
 check("head -n 2 /test","alpha\nBeta beta\n",0);
 check("cat /test | tail -n 1","last",0);
 check("cat /test | head -n 0 | wc -c","0\n",0);
 check("echo 'a|b' | grep -F 'a|b'","a|b\n",0);
 check("echo a\\|b | wc -c","4\n",0);
 check("wc /test","3 5 26\n",0);
 check("echo x | grep z | wc -l","0\n",0);
 check("cat /big | wc",0,-27);check("grep x /absent",0,-2);check("echo x |",0,-22);check("echo 'unterminated | wc",0,-22);check("echo x | rm /test",0,-38);check("echo x | cat | cat | cat | cat",0,-7);check("echo x | grep -E x",0,-22);check("head -n -1 /test",0,-22);
 check("sort /test","Beta beta\nalpha\nalpha\nlast\n",0);
 check("sort -u /test","Beta beta\nalpha\nlast\n",0);
 check("sort -r /test","last\nalpha\nalpha\nBeta beta\n",0);
 check("sort /test | uniq","Beta beta\nalpha\nlast\n",0);
 check("echo Abc | tr a-z A-Z","ABC\n",0);
 check("echo aabbcc | tr -d ab","cc\n",0);
 check("echo abc:def:ghi | cut -d : -f 2","def\n",0);
 check("echo abcdef | cut -c 2-4","bcd\n",0);
 check("echo a:b | cut -d : -f 3","\n",0);
 check("echo abc | cut -d : -f 2","abc\n",0);
 check("echo abc | tr z-a Z-A",0,-22);
 check("echo abc | cut -c 4-2",0,-22);
 puts("[SHELL] PASS bounded text pipelines, literal grep, head/tail/wc, quoting, limits and errors");
}
