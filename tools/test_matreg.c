/* Host harness for item 3 (MATREG-LOOKUP). tgfx_c3d.c is 3DS-only, so this compiles the SAME hash
 * (port/src/tgfx_matreg.h) and re-implements the table protocol of c3d_native_stage_mat against synthetic
 * 736-byte records with heavy duplication, checking new lookup == old first-match linear scan for every
 * draw, across registry growth. Build: cc -O1 -I port/src tools/test_matreg.c -o /tmp/test_matreg */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tgfx_matreg.h"
typedef struct { uint32_t hash; int ref; unsigned char b[736]; unsigned char pad[64]; } E;
static E *reg; static int cnt, cap; static uint32_t *tab; static unsigned mask; static int last = -1;
static int conf(const E *o, const E *c){ return o->hash==c->hash && o->ref==c->ref && !memcmp(o->b,c->b,sizeof c->b); }
static int old(const E *c){ for(int i=0;i<cnt;i++) if(conf(&reg[i],c)) return i; return -1; }
static void ins(int idx,uint32_t h,int slot){ if(slot<0){ slot=h&mask; while(tab[slot]) slot=(slot+1)&mask; } tab[slot]=(h&0xFFFF0000u)|(uint32_t)(idx+1); }
static void rebuild(int c){ unsigned sz=16; while(sz<(unsigned)c*2u) sz<<=1; tab=realloc(tab,sz*4); mask=sz-1; memset(tab,0,sz*4); for(int i=0;i<cnt;i++) ins(i,reg[i].hash,-1); }
int main(void){
    unsigned long long x = 88172645463325252ull; long mism=0, draws=0; int maxcnt=0;
    for (int frame=0; frame<200; frame++) {
        cnt=0; if(tab) memset(tab,0,(mask+1)*4); last=-1;
        int distinct = 1 + (frame*37) % 1500;       /* up to 1500 -> grows past 256/512/1024 */
        for (int d=0; d<4000; d++) {
            E c; memset(&c,0,sizeof c);
            x^=x<<13; x^=x>>7; x^=x<<17;
            unsigned k = (unsigned)(x % (unsigned)distinct);
            if (d%3==0 && last>=0) k = (unsigned)last;   /* temporal locality */
            unsigned s = k*2654435761u;
            for (int i=0;i<(int)sizeof c.b;i+=4) { if (i<48 || (i>=500 && i<520)) memcpy(c.b+i,&s,4), s=s*1664525u+1013904223u; }
            c.ref = (int)(k&3);
            uint32_t h = MATREG_SEED; h = matreg_hash_words(h,c.b,sizeof c.b); c.hash = matreg_finish(h,(uint32_t)c.ref);
            int hit=-1, found=0; unsigned slot=0; draws++;
            if (last>=0 && last<cnt && conf(&reg[last],&c)) hit=last;
            else if (tab) { slot=c.hash&mask; for(;;){ uint32_t sv=tab[slot]; if(!sv){found=1;break;} if((sv>>16)==(c.hash>>16)){int ci=(int)(sv&0xFFFF)-1; if(conf(&reg[ci],&c)){hit=ci;break;}} slot=(slot+1)&mask; } }
            if (hit != old(&c)) mism++;
            if (hit<0) { if(cnt>=cap){ cap=cap?cap*2:256; reg=realloc(reg,cap*sizeof(E)); rebuild(cap); found=0; }
                reg[cnt]=c; ins(cnt,c.hash,found?(int)slot:-1); hit=cnt++; if(cnt>maxcnt)maxcnt=cnt; }
            last=hit;
        }
    }
    printf("draws=%ld mismatches=%ld max_registry=%d\n",draws,mism,maxcnt);
    return mism!=0;
}
