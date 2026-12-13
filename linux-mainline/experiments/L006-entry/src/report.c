// SPDX-License-Identifier: BSD-2-Clause
#include <libfdt.h>
#include "font.h"

typedef uint64_t U64;
typedef uint32_t U32;
typedef unsigned char Byte;
#define FB 0x83401000UL
#define FIRST (FB + 1952 * 3240)
#define LAST (FIRST + 192 * 3240)
_Static_assert(FIRST >= 0x83a00000 && LAST <= 0x83aad980, "display outside safe band");

// Only this function writes outside the stack. 60 columns x 8 lines.
static void text(unsigned row, const char *label, U64 value, unsigned digits, unsigned col)
{
    for (; row < 8 && col < 60 && (*label || digits); ++col) {
        char c = *label ? *label++ : "0123456789ABCDEF"[(value >> (4 * --digits)) & 15];
        unsigned i = c == ' ' ? 36 : c <= '9' ? c-'0' : c-'A'+10;
        if (i > 36) return;
        for (unsigned y = 0; y < 24; ++y) {
            volatile Byte *pixel = (volatile Byte *)(FIRST + (row*24+y)*3240 + col*54);
            for (unsigned x = 0; x < 18; ++x) {
                unsigned on = x < 15 && ((glyphs[i][x/3] >> (y/3)) & 1);
                *pixel++ = on ? 255 : 0;
                *pixel++ = on ? 255 : 0;
                *pixel++ = on ? 255 : 0;
            }
        }
    }
}
static U32 crc32(const Byte *p, U32 n)
{
    U32 table[256], v = ~0U;
    for (U32 i=0; i<256; i++) {
        U32 t=i;
        for (int k=0; k<8; k++) t=(t>>1)^((t&1)?0xedb88320U:0);
        table[i]=t;
    }
    while (n--) v=table[(v^*p++)&255]^(v>>8);
    return ~v;
}
static U64 cells(const void *ptr, int n)
{
    const Byte *p=ptr;
    U64 result=0;
    for (int i=0; i<n; i++) result=(result<<8)|p[i];
    return result;
}
static U64 field(const void *dt, int node, const char *key, int *len)
{
    const void *p=fdt_getprop(dt,node,key,len);
    return p && (*len==4 || *len==8) ? cells(p,*len) : 0;
}
static int overlap(U64 a,U64 end,U64 lo,U64 hi)
{
    return a<hi && lo<end;
}
static U32 conflicts(U64 a,U64 len,U64 image)
{
    U64 end=a+len;
    if (end<=a) return 128;
    return overlap(a,end,image,image+0x600000)
        | (overlap(a,end,0x82000000,0x82200000)<<1)
        | (overlap(a,end,0x82200000,0x83a00000)<<2)
        | (overlap(a,end,0xa0000000,0xa1800000)<<3)
        | (overlap(a,end,0x91700000,0x91d00000)<<4)
        | (overlap(a,end,0xb1c00000,0xb3fff000)<<5)
        | (overlap(a,end,0x178c00000,0x180000000)<<6);
}
void report(const void *dt, U64 image, U64 el, U64 sctlr)
{
    int l, m;
    if (fdt_magic(dt)!=FDT_MAGIC || fdt_totalsize(dt)<40 || fdt_totalsize(dt)>0x200000 ||
        fdt_check_header(dt) || fdt_address_cells(dt,0)!=2 || fdt_size_cells(dt,0)!=2)
        return;
    int res=fdt_path_offset(dt,"/reserved-memory");
    if (res<0 || fdt_address_cells(dt,res)!=2 || fdt_size_cells(dt,res)!=2) return;
    int child, screen=0;
    U32 mask=0, fixed=0, dyn=0;
    fdt_for_each_subnode(child,dt,res) {
        const Byte *p=fdt_getprop(dt,child,"reg",&l);
        if (!p) { ++dyn; continue; }
        if (l<=0 || l%16) return;
        for (int j=0;j<l;j+=16) {
            U64 a=cells(p+j,8), n=cells(p+j+8,8);
            if (!n || a+n<=a) return;
            if (a==FB && n==0x23ff000) ++screen;
            else if (overlap(a,a+n,FIRST,LAST)) return;
            mask|=conflicts(a,n,image);
            ++fixed;
        }
    }
    if (child!=-FDT_ERR_NOTFOUND || screen!=1) return;
    int count=fdt_num_mem_rsv(dt);
    if (count<0 || count>128) return;
    for (int j=0;j<count;j++) {
        U64 a,n;
        if (fdt_get_mem_rsv(dt,j,&a,&n) || a+n<=a || overlap(a,a+n,FIRST,LAST)) return;
        mask|=conflicts(a,n,image);
    }
    int chosen=fdt_path_offset(dt,"/chosen");
    U64 start=0,end=0;
    l=m=0;
    if (chosen>=0) {
        start=field(dt,chosen,"linux,initrd-start",&l);
        end=field(dt,chosen,"linux,initrd-end",&m);
        if (start && end>start && overlap(start,end,FIRST,LAST)) return;
    }
    int valid=(l==4 || l==8) && l==m && (start==0x82200000 || start==0xa0000000)
        && end==start+0x1800000;
    const Byte *msm=fdt_getprop(dt,0,"qcom,msm-id",&l);
    const Byte *bd=fdt_getprop(dt,0,"qcom,board-id",&m);
    if (!msm || l!=8 || !bd || m!=8 || cells(msm,4)!=0xf6 || cells(bd,4)!=8) return;
    const Byte *pm=fdt_getprop(dt,0,"qcom,pmic-id",&l);
    int memory=fdt_path_offset(dt,"/memory");
    const Byte *reg=memory<0 ? NULL : fdt_getprop(dt,memory,"reg",&m);
    unsigned banks=reg && m>0 && !(m%16) ? (unsigned)m/16 : 0;
    for (int row=0;row<8;row++)
        text(row,"                                                            ",0,0,0);
    text(0," L006 RAM  BASE ",image,8,0);
    text(0,"EL ",el>>2,1,26);
    text(0,"SCTLR ",sctlr,8,32);
    text(0,"HOLD",0,0,49);
    text(1," FDT ",(U64)dt,8,0);
    text(1,"SIZE ",fdt_totalsize(dt),8,15);
    text(1,"MSM ",cells(msm,8),16,30);
    text(2," BOARD ",cells(bd,8),16,0);
    if (pm && l==16) text(2,"PMIC ",cells(pm,8),16,25);
    text(3," RD ",start,16,0);
    text(3,"END ",end,16,22);
    text(3,"BANKS ",banks,4,44);
    for (unsigned j=0;j<2 && j<banks;j++) {
        text(4+j,j?" MEM1 ":" MEM0 ",cells(reg+16*j,8),16,0);
        text(4+j,"SIZE ",cells(reg+16*j+8,8),16,24);
    }
    text(6," REG ",fixed,4,0);
    text(6,"DYNAMIC ",dyn,4,11);
    text(6,"RSV ",count,4,25);
    text(6,"MASK ",mask,2,35);
    text(6,"SPLASH OK",0,0,44);
    text(7," FDT CRC ",crc32(dt,fdt_totalsize(dt)),8,0);
    if (valid) {
        text(7,"FAT WAIT",0,0,19);
        __asm__ volatile("dsb sy" ::: "memory");
        U32 disk=crc32((const Byte *)start,0x1800000);
        text(7,"FAT CRC ",disk,8,19);
        text(7,disk==0x2a3e810b ? "MATCH" : "MISMATCH",0,0,37);
    } else {
        text(7,"FAT SKIP",0,0,19);
    }
    text(7,"STOP",0,0,50);
}

// Freestanding string operations for the pinned read-only libfdt subset.
size_t strlen(const char *s) { size_t n=0; while(s[n]) n++; return n; }
size_t strnlen(const char *s,size_t max) { size_t n=0; while(n<max && s[n]) n++; return n; }
void *memchr(const void *v,int c,size_t n) {
    const Byte *s=v;
    while(n--) { if (*s==(Byte)c) return (void *)s; s++; }
    return NULL;
}
int memcmp(const void *v,const void *w,size_t n) {
    const Byte *a=v,*b=w;
    while(n--) { if (*a!=*b) return *a-*b; a++; b++; }
    return 0;
}
char *strchr(const char *s,int c) {
    do { if (*s==(char)c) return (char *)s; } while (*s++);
    return NULL;
}
char *strrchr(const char *s,int c) {
    const char *match=NULL;
    do { if (*s==(char)c) match=s; } while (*s++);
    return (char *)match;
}
