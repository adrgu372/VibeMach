#ifndef VIBE_ARGV_H
#define VIBE_ARGV_H
/* In-place shell word splitter. Quotes and backslash escapes; no expansion,
 * globbing, pipelines or substitution. Empty quoted arguments are preserved. */
static inline int vm_split_words(char *line,char **out,unsigned cap){
 char *r=line,*w=line;unsigned n=0;
 while(*r){while(*r==' '||*r=='\t')r++;if(!*r)break;if(n==cap)return -7;
  out[n++]=w;char quote=0;
  while(*r){char c=*r++;
   if(!quote&&(c==' '||c=='\t'))break;
   if(c=='\\'&&quote!='\''){if(!*r)return -22;*w++=*r++;continue;}
   if(c=='\''||c=='"'){if(!quote){quote=c;continue;}if(quote==c){quote=0;continue;}}
   *w++=c;
  }
  if(quote)return -22;*w++=0;
 }
 return (int)n;
}
#endif
