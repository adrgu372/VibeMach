/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VIBE_CALC_MODEL_H
#define VIBE_CALC_MODEL_H
#include <stdint.h>
struct calc_model {int64_t value,left;unsigned op,fresh,error;};
static void calc_apply(struct calc_model *m){int64_t r=0;int err=0;switch(m->op){case '+':err=__builtin_add_overflow(m->left,m->value,&r);break;case '-':err=__builtin_sub_overflow(m->left,m->value,&r);break;case '*':err=__builtin_mul_overflow(m->left,m->value,&r);break;case '/':if(!m->value||(m->left==INT64_MIN&&m->value==-1))err=1;else r=m->left/m->value;break;default:return;}m->error=err!=0;m->value=err?0:r;m->op=0;}
static void calc_key(struct calc_model *m,unsigned c){if(c=='C'||c=='c'){*m=(struct calc_model){0};return;}if(m->error)return;if(c>='0'&&c<='9'){if(m->fresh){m->value=0;m->fresh=0;}int64_t next;if(m->value<0||__builtin_mul_overflow(m->value,INT64_C(10),&next)||__builtin_add_overflow(next,(int64_t)(c-'0'),&m->value)){m->error=1;m->value=0;}return;}if(c=='='){if(!m->fresh)calc_apply(m);m->fresh=1;return;}if(c=='+'||c=='-'||c=='*'||c=='/'){if(m->op&&!m->fresh)calc_apply(m);if(!m->error){m->left=m->value;m->op=c;m->fresh=1;}}}
#endif
