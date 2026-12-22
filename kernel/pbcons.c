/* Screen console for the PB1400 (ECSC, 800x600x8, VRAM 0x60000000), hooked into scc_out_hw_dependent.
   Access through DBAT3 (only while the MMU is on, uncached). State lives in the data section (S). */
typedef unsigned char u8; typedef unsigned int u32;
#include "font.h"
#include "palette.h"
struct st { u32 x,y,init,pos,off; };
#define S ((volatile struct st *)CONS_STATE)
struct screen_info { u32 valid,w,h,stride,depth; };              /* from the boot menu (boot_infos), otherwise 800x600x8 */
#define B ((volatile struct screen_info *)(CONS_STATE+0x60))
#define R ((volatile u8 *)0x50f20000)
#define VRAM 0x60000000
static inline void sync(void){ __asm volatile("sync; isync"); }
/* runs first, MMU off: copies the screen data from the boot_infos (BootX handover) into the boot item boot_screen_v2.
   screen = {base,width,height,bytes/row,refresh rate,bits,...}; test=16: switch the screen to 16 bits ourselves for testing */
void early(u32 magic,volatile u32 *bi,volatile u32 *screen,u32 test){
	u32 w=800,h=600,z=800,t=8,i;
	if(magic==0x426f6f58&&bi[0]==5&&(bi[0x2c/4]==8||bi[0x2c/4]==16)&&bi[0x24/4]<=1024&&bi[0x28/4]<=768){
		w=bi[0x24/4]; h=bi[0x28/4]; t=bi[0x2c/4]; z=bi[0x34/4]; }
	if(test==16){ R[0x12]=4; __asm volatile("eieio"); t=16; z=2*w; }
	B->w=w; B->h=h; B->stride=z; B->depth=t; B->valid=1;
	screen[1]=w; screen[2]=h; screen[3]=z; ((volatile u8 *)screen)[23]=0;
	screen[5]=t==16?15:8;                         /* Mac: 5 bits per colour */
	for(i=0;i<64;i+=32) __asm volatile("dcbst 0,%0; dcbst 0,%1"::"r"((u32)B+i),"r"((u32)screen+i));
	sync();
}
/* progress block n = row<<8|number, as long as the text console has not printed anything yet (groups of five) */
void mark(u32 n){
	u32 msr,u,l,i,j,z=B->stride,p=B->depth==16?2:1,k=n&255;
	if(S->init||!B->valid) return;
	__asm volatile("mfmsr %0":"=r"(msr)); __asm volatile("mtmsr %0; isync"::"r"(msr&~0x8000));
	__asm volatile("mfspr %0,542; mfspr %1,543":"=r"(u),"=r"(l));
	__asm volatile("sync; mtspr 542,%0; mtspr 543,%1; isync"::"r"(0x6000003e|0x2),"r"(0x6000002a));
	if(!n) for(i=380*z;i<484*z;i+=4) *(volatile u32 *)(VRAM+i)=p==2?0xffffffff:0;
	for(j=0;j<16;j++) for(i=0;i<16*p;i+=4) *(volatile u32 *)(VRAM+(386+(n>>8)*24+j)*z+(16+k*24+k/5*16)*p+i)=p==2?0:0xffffffff;
	sync(); __asm volatile("mtspr 542,%0; mtspr 543,%1; isync"::"r"(u),"r"(l)); __asm volatile("mtmsr %0; isync"::"r"(msr));
}
static void glyph(u32 x,u32 y,int ch){
	u32 i,j,z=B->stride;
	for(i=0;i<16;i++){ u8 b=font[ch*16+i];
		if(B->depth==16){ volatile unsigned short *d=(volatile unsigned short *)(VRAM+(y*16+i)*z+x*16); for(j=0;j<8;j++,b<<=1) d[j]=(b&0x80)?0x6318:0; }
		else { volatile u32 *d=(volatile u32 *)(VRAM+(y*16+i)*z+x*8); u32 a; for(j=0;j<2;j++){ int q; a=0; for(q=0;q<4;q++,b<<=1) a=a<<8|((b&0x80)?0x3f:0); d[j]=a; } }
	}
}
/* the last kernel messages, for diagnostics on the desktop (3 lines of 98 characters) */
#define LOG ((volatile u8 *)(CONS_STATE+0x800))
#define LOGPOS (*(volatile u32 *)(CONS_STATE+0x7f4))      /* row<<8|column */
static void remember(int ch){
	u32 z=LOGPOS>>8,s=LOGPOS&255,i;
	if(ch=='\n'){ z=(z+1)%3; s=0; for(i=0;i<98;i++) LOG[z*100+i]=' '; }
	else if(ch>=32&&s<98) LOG[z*100+s++]=ch;
	LOGPOS=z<<8|s;
}
void pbcons(int ch){
	static const char until[]="Bootscript";	/* from here on the screen belongs to the app_server */
	u32 msr,u,l,i,cols,rows,n; volatile u32 *V=(volatile u32 *)VRAM; ch&=0xff;
	if(S->off==2){ remember(ch); return; }
	if(ch=='\n'&&S->off==1){ S->off=2; return; }
	if(ch==until[S->pos]){ if(!until[++S->pos]){ S->off=1; S->pos=0; } } else S->pos=(ch==until[0]);
	if(!B->valid){ B->w=800; B->h=600; B->stride=800; B->depth=8; B->valid=1; }
	cols=B->w/8; rows=B->h/16; n=4*B->stride;      /* n = words per text row */
	__asm volatile("mfmsr %0":"=r"(msr));
	__asm volatile("mtmsr %0; isync"::"r"(msr&~0x8000));
	__asm volatile("mfspr %0,542; mfspr %1,543":"=r"(u),"=r"(l));
	__asm volatile("sync; mtspr 542,%0; mtspr 543,%1; isync"::"r"(0x6000003e|0x2),"r"(0x6000002a));
	if(!S->init){ S->init=1; S->x=S->y=0;
		if(B->depth==8){ R[0x40]=0; sync(); for(i=0;i<768;i++){ R[0x42]=palette[i]; __asm volatile("eieio"); } }
		for(i=0;i<B->h*B->stride/4;i++)V[i]=0; }
	if(ch=='\r')S->x=0;
	else if(ch=='\n'){ S->x=0; S->y++; }
	else if(ch==8){ if(S->x)S->x--; }
	else if(ch>=32&&S->x>=cols){ S->x=0; S->y++; }
	if(S->y>=rows){
		for(i=0;i<(rows-1)*n;i++)V[i]=V[i+n];
		for(;i<rows*n;i++)V[i]=0;
		S->y=rows-1;
	}
	if(ch>=32){ glyph(S->x,S->y,ch); S->x++; }
	sync();
	__asm volatile("mtspr 542,%0; mtspr 543,%1; isync"::"r"(u),"r"(l));
	__asm volatile("mtmsr %0; isync"::"r"(msr));
}
/* diagnostic line at the bottom left, also on top of the desktop (interrupts are off) */
void status_line(const char *s,int up){
	u32 u,l,x=0; if(!B->valid||S->off!=2) return;
	__asm volatile("mfspr %0,542; mfspr %1,543":"=r"(u),"=r"(l));
	__asm volatile("sync; mtspr 542,%0; mtspr 543,%1; isync"::"r"(0x6000003e|0x2),"r"(0x6000002a));
	while(*s) glyph(x++,B->h/16-1-up,(u8)*s++);
	sync(); __asm volatile("mtspr 542,%0; mtspr 543,%1; isync"::"r"(u),"r"(l));
}
