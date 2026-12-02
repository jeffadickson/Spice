/* Model-host integration glue: standard allocation/string formatting and
 * the compact-model caller's fixed default frontend options. No analysis loop. */
#include "ngspice/ngspice.h"
#include "ngspice/wordlist.h"
#include "ngspice/cpdefs.h"
#include "ngspice/cktdefs.h"
#include "ngspice/gendefs.h"
#include "ngspice/sperror.h"
#include <stdarg.h>
/* Unused SOA-report sink referenced by upstream mathematical support. */
FILE *slogp=NULL;
void *tmalloc(size_t n){return calloc(1,n?n:1);}
char *dup_string(const char *s,size_t n){char *p=malloc(n+1);if(!p)return NULL;memcpy(p,s,n);p[n]=0;return p;}
char *tprintf(const char *format,...){va_list a,b;va_start(a,format);va_copy(b,a);int n=vsnprintf(NULL,0,format,a);va_end(a);if(n<0){va_end(b);return NULL;}char *p=malloc((size_t)n+1);if(p)vsnprintf(p,(size_t)n+1,format,b);va_end(b);return p;}
void wl_free(wordlist *w){while(w){wordlist *next=w->wl_next;free(w->wl_word);free(w);w=next;}}
void wl_append_word(wordlist **first,wordlist **last,char *s){wordlist *w=calloc(1,sizeof(*w));w->wl_word=s;w->wl_prev=*last;if(*last)(*last)->wl_next=w;else *first=w;*last=w;}
/* Typed SI inputs already carry scale; checks are enabled. No session variables. */
bool cp_getvar(char *name,enum cp_types type,void *value,size_t size){(void)name;(void)type;(void)value;(void)size;return FALSE;}
