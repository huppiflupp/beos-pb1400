/* Network: 3Com 3C574-TX or NE2000 PC Card in TREX socket 0 or 1; presents itself as "etherpci" (same protocol, uses the stock net_server add-on) */
#include "be.h"
#ifndef DIAG
#define DIAG 0
#endif
#define TR(r) IO[0x1c000+0x10*socket+(r)]
volatile int trex_armed; extern int cf_socket; static int socket=-1,ready,opened,nonblock,lock; static volatile int isem,osem,overrun; static volatile u8 *attr,*io; static u8 mac[6]; static u8 next_page;
static u32 zi,zr,zt;
static int el;                                       /* 1 = 3C574 */
static void el_chip(int phy),el_link(void); static int el_fetch(u8 *b,u32 max),el_send(const u8 *b,u32 n),el_irq(void),el_start(void);
#define R(r) io[r]
#define DATA (*(volatile u16 *)(io+0x10))
#define TX0 0x40
#define RX0 0x46
#define RX1 0x80
static void w(int r,u8 v){ R(r)=v; eieio(); }
static u8 l(int r){ u8 v=R(r); eieio(); return v; }
static void dma(int cmd,u32 a,u32 n){ w(0,0x22); w(7,0x40); w(10,n); w(11,n>>8); w(8,a); w(9,a>>8); w(0,cmd); }
static void dma_end(void){ int i; for(i=0;i<10000&&!(l(7)&0x40);i++); w(7,0x40); }
static void read_mem(u32 a,u8 *d,u32 n){ u32 i; dma(0x0a,a,(n+1)&~1); for(i=0;i<n;i+=2){ u16 v=DATA; eieio(); d[i]=v>>8; if(i+1<n) d[i+1]=v; } dma_end(); }
static void write_mem(u32 a,const u8 *s,u32 n,u32 full){ u32 i; dma(0x12,a,full); for(i=0;i<full;i+=2){ DATA=(i<n?s[i]<<8:0)|(i+1<n?s[i+1]:0); eieio(); } dma_end(); }
static void chip_init(void){                              /* initialise and enable reception */
	int i; u32 m; if(el){ el_chip(0); return; } m=irq_off();
	w(0,0x21); w(14,0x49); w(10,0); w(11,0); w(12,0x20); w(13,0x02); w(4,TX0); w(1,RX0); w(3,RX0); w(2,RX1); w(7,0xff); w(15,0x1f);
	w(0,0x61); for(i=0;i<6;i++) w(1+i,mac[i]); for(i=0;i<8;i++) w(8+i,0xff); w(7,RX0+1);
	w(0,0x22); w(13,0); w(12,0x0c); next_page=RX0+1; overrun=0;
	irq_restore(m);
}
static int card_on(void){
	u32 i,k,n,cor=0,vendor=0,prod=0,index=0; u8 cfg=0x19,prom[32];
	trex_armed=1; eieio();                             /* from the first register access on, TREX reports "card changed" */
	for(socket=0;socket<2;socket++) if(socket!=cf_socket&&!(TR(5)&0x0c)) break;
	if(socket>1){ socket=-1; kprint("pbnet: no card\n"); return -1; }
	if(kn(K_map_physical_memory,"pbnet_attr",0x80000000u+socket*0x08000000u,0x12000,4,3,&attr)<0||
	   kn(K_map_physical_memory,"pbnet_io",0x84000000u+socket*0x08000000u,0x1000,4,3,&io)<0){ socket=-1; return -1; }
	io+=0x300;
	TR(1)=cfg; eieio(); delay_us(1000); TR(2)=2; eieio();
	for(i=0;i<200&&(TR(5)&3)!=3;i++) delay_us(10000);
	if((TR(5)&3)!=3){ kprint("pbnet: card not ready (%x)\n",TR(5)); goto fail; }
	delay_us(100000); TR(1)=cfg; TR(7)=0xff; TR(3)=0xff; TR(4)=0xff; TR(5)=0xff; eieio(); delay_us(300000);
	TR(1)=cfg|0x20; eieio();
	for(i=0,k=0;k<64&&i<0x3f0;k++){                  /* CIS: find the configuration register (tuple 0x1a) */
		u8 t=attr[i]; n=attr[i+2];
		if(t==0xff) break;
		if(t==0){ i+=2; continue; }
		if(t==0x20){ vendor=attr[i+4]|attr[i+6]<<8; prod=attr[i+8]|attr[i+10]<<8; }
		if(t==0x1b&&!index) index=attr[i+4]&0x3f;
		if(t==0x1a){ int q,z=(attr[i+4]&3)+1; for(q=0;q<z;q++) cor|=attr[i+8+2*q]<<(8*q); }
		i+=4+2*n;
	}
	el=vendor==0x101&&prod==0x574;                     /* its configuration register is at 0x10000 */
	if(!cor||cor>0x11ffe){ kprint("pbnet: no configuration register in the CIS (%x)\n",cor); goto fail; }
	attr[cor]=0x40|(el?index:0x20); eieio(); delay_us(20000);   /* level interrupt and index */
	TR(1)=cfg; eieio();
	if(el){ if(el_start()) goto fail; goto ready_out; }
	w(0x1f,l(0x1f)); delay_us(5000); w(0,0x21); w(14,0x49); w(12,0x20); w(13,2); w(15,0); w(7,0xff);
	read_mem(0,prom,32); for(i=0;i<6;i++) mac[i]=prom[2*i];
	if(prom[28]!=0x57||prom[30]!=0x57){ kprint("pbnet: not an NE2000 (%x %x)\n",prom[28],prom[30]); goto fail; }
	kprint("pbnet: NE2000 in socket %d, MAC %02x:%02x:%02x:xx\n",socket,mac[0],mac[1],mac[2]);
ready_out:	ready=1; TR(9)=0; TR(7)=0; TR(1)=cfg|4; eieio(); if(!TEST_NOIRQ) IO[VIA2_IER]=0x82; eieio();
	return 0;
fail:	TR(2)=0; TR(9)=0; eieio(); socket=-1; return -1;
}
int net_irq(void){
	u8 s,i,seen=0; int k;
	if(!trex_armed) return 0;
	for(k=0;k<2;k++){ volatile u8 *t=&IO[0x1c000+0x10*k]; s=t[9]; t[9]=0; t[7]=0; eieio(); if(s&4){ t[3]=0xff; t[5]=0xff; eieio(); } if(s&0x54) seen|=k==socket?s:4; }
	if(el&&ready) return el_irq()||seen;             /* like NetBSD: ask the card itself on every interrupt */
	if(!seen) return 0;
	if(!ready||!(seen&0x50)) return 1;
	while((i=l(7)&0x1f)){                             /* page 0 is always selected here: page 1 only with interrupts disabled */
		w(7,i); zi++;
		if(i&0x10) overrun=1;
		if((i&0x15)&&isem>0) kn(K_release_sem_etc,isem,1,NO_RESCHED);
		if((i&0x0a)&&osem>0) kn(K_release_sem_etc,osem,1,NO_RESCHED);
	}
	return 1;
}
static int more(void){ u32 m=irq_off(); u8 c; w(0,0x62); c=l(7); w(0,0x22); irq_restore(m); return c!=next_page; }
static int fetch(u8 *b,u32 max){
	u8 k[4]; u32 n=0,a,left; int z;
	if(el) return el_fetch(b,max);
	kn(K_acquire_sem,lock);
	if(overrun){ kprint("pbnet: receive ring full, restarted\n"); chip_init(); }
	else if(more()){
		read_mem(next_page<<8,k,4); n=(k[2]|k[3]<<8)-4;
		if(!(k[0]&1)||k[1]<RX0||k[1]>=RX1||n<14||n>1514){ kprint("pbnet: header %x %x %x\n",k[0],k[1],n); chip_init(); n=0; }
		else {
			if(n>max) n=max;
			a=(next_page<<8)+4; left=(RX1<<8)-a;
			if(n>left){ read_mem(a,b,left); read_mem(RX0<<8,b+left,n-left); } else read_mem(a,b,n);
			next_page=k[1]; w(3,next_page==RX0?RX1-1:next_page-1); if(DIAG&&zr<4) kprint("pbnet: RX %d bytes, %08x %08x %08x irq %d\n",n,((u32*)b)[0],((u32*)b)[1],((u32*)b)[2],zi); zr++;
		}
		z=0; kn(K_get_sem_count,isem,&z); if(z<=0&&more()) kn(K_release_sem_etc,isem,1,NO_RESCHED);
	}
	kn(K_release_sem_etc,lock,1,NO_RESCHED);
	return n;
}
static void el_off(void);
static int n_open(const char *n,u32 f,void **c){
	*c=0; if(opened) return -1;
	if(!ready&&card_on()) return -1;
	if(!lock){ lock=kn(K_create_sem,1,"pbnet"); kn(K_set_sem_owner,lock,2); }
	isem=kn(K_create_sem,0,"pbnet rx"); osem=kn(K_create_sem,1,"pbnet tx"); kn(K_set_sem_owner,isem,2); kn(K_set_sem_owner,osem,2);
	nonblock=0; opened=1; if(el) el_chip(1); else chip_init(); return 0;
}
static int n_close(void *c){ int a=isem,b=osem; opened=0; if(el) el_off(); else { w(15,0); w(0,0x21); } isem=osem=0; kn(K_delete_sem,a); kn(K_delete_sem,b); return 0; }
static int n_free(void *c){ return 0; }
static int n_control(void *c,u32 op,u8 *d,u32 len){
	int i;
	switch(op){
	case 9999: for(i=0;i<6;i++) d[i]=mac[i]; return 0;
	case 10000: return 0;
	case 10001: nonblock=*(int *)d; return 0;
	case 10002: case 10003: return 0;                 /* the multicast filter is wide open */
	case 10005: *(u32 *)d=1514; return 0;
	}
	return -1;
}
static int n_read(void *c,u32 h,u32 lo,u8 *b,u32 *n){
	int e,r;
	for(;;){
		if(!opened) return -1;
		if(!nonblock){                                /* 3C574: check link and packets at least every 2 s */
			e=kn(K_acquire_sem_etc,isem,1,INTERRUPTIBLE|(el?TIMEOUT:0),0,2000000);
			if(e<0&&!(el&&(u32)e==0x80000009u)){ *n=0; return e; }
		}
		r=fetch(b,*n);
		if(r||nonblock){ *n=r; return 0; }
	}
}
static int n_write(void *c,u32 h,u32 lo,const u8 *b,u32 *n){
	u32 v=(*n+1)&~1,z; int e;
	if(*n>1514||!opened) return -1;
	if(el) return el_send(b,*n);
	e=kn(K_acquire_sem_etc,osem,1,TIMEOUT,0,1000000);
	if(e<0){ if(!opened) return e; kprint("pbnet: transmit stuck, restarted\n"); kn(K_acquire_sem,lock); chip_init(); kn(K_release_sem_etc,lock,1,0); }
	if(v<60) v=60; z=*n<60?60:*n;
	kn(K_acquire_sem,lock); write_mem(TX0<<8,b,*n,v); w(5,z); w(6,z>>8); w(0,0x26); if(DIAG&&zt<4) kprint("pbnet: TX %d bytes, %08x %08x %08x irq %d\n",*n,((u32*)b)[0],((u32*)b)[1],((u32*)b)[2],zi); zt++; kn(K_release_sem_etc,lock,1,NO_RESCHED);
	return 0;
}
static const TV tv[]={T(n_open),T(n_close),T(n_free),T(n_control),T(n_read),T(n_write)};
static const void *const hooks[]={&tv[0],&tv[1],&tv[2],&tv[3],&tv[4],&tv[5],0,0,0,0};
static const char *const names[]={"net/etherpci/0",0};
static const char *const *n_publish(void){ return names; }
static const void *n_find(const char *n){ return hooks; }
static int n_init(void){ return 0; }
static const TV dv[]={T(n_publish),T(n_find),T(n_init)};
const DRIVER net_driver={"pbnet",2,0,&dv[0],&dv[1],&dv[2],0};
extern const DRIVER sound_driver,cf_driver;
__attribute__((section(".head"),used)) const void *const driver_list[]={&cf_driver,&sound_driver,&net_driver,0};

/* ---- 3Com 3C574-TX (RoadRunner). Register knowledge from the BSD driver elink3 (NetBSD); window 1 is the operating state and is only
   left while holding `lock`. The interrupt only touches status and commands (the same in every window). */
volatile struct { u32 irq,wdog,rx,tx,errors,bmsr; } nz;
static volatile int armed; static int phy=-1; static u32 checked;
#define E16(r) (*(volatile u16 *)(io+(r)))
static u16 er(int r){ u16 v=E16(r); eieio(); return v>>8|v<<8; }
static void ew(int r,u16 v){ E16(r)=v>>8|v<<8; eieio(); }
static void cmd_out(int c,int a){ ew(14,c<<11|a); }
static void settle(void){ int i; for(i=0;i<100000&&(er(14)&0x1000);i++); }
static void window(int n){ cmd_out(1,n); }
static void reset(void){ cmd_out(5,0); settle(); cmd_out(11,0); settle(); }
static u32 now(void){ u32 t; __asm volatile("mftb %0":"=r"(t)); return t; }       /* about 8.3 MHz */
static void mbit(u16 v){ int i; ew(8,v); for(i=0;i<2;i++) er(8); ew(8,v|1); for(i=0;i<2;i++) er(8); ew(8,v); }
static void mbits(u32 d,int n){ while(n--) mbit(4|(d>>n&1)<<1); }
static int mii_read(int p,int r){                     /* -1 = no PHY */
	int i,f; u16 v=0;
	window(4); mbits(~0u,32); mbits(0x6<<10|p<<5|r,14);
	mbit(0); f=er(8)&2; mbit(0);
	for(i=0;i<16;i++){ v=v<<1|(er(8)>>1&1); mbit(0); }
	ew(8,4); window(1); return f?-1:v;
}
static void mii_write(int p,int r,u16 v){ window(4); mbits(~0u,32); mbits(0x5<<10|p<<5|r,14); mbits(2,2); mbits(v,16); ew(8,4); window(1); }
static int full(void){ return !(er(0x18)&0x8000); }   /* complete packet at the top of the receive buffer */
static void arm(void){ u32 m=irq_off(); armed=1; cmd_out(14,0x12); irq_restore(m); }
static int el_irq(void){
	u16 s;
	s=er(14); if(s==0xffff) return 0;                 /* card gone */
	if(!armed||!(s&0x12)){ if(s&1){ cmd_out(14,0); cmd_out(13,1); if(armed) cmd_out(14,0x12); } return s&1; }   /* never leave unacknowledged: permanent interrupt */
	armed=0; cmd_out(14,0); cmd_out(13,1); nz.irq++;           /* "packet available" cannot be acknowledged: mask it until el_fetch has drained the buffer */
	if(s&2) nz.errors++;
	if(isem>0) kn(K_release_sem_etc,isem,1,NO_RESCHED);
	return 1;
}
void net_watchdog(void){                             /* from the timer: catches a lost edge on the shared interrupt */
	static u32 l; u32 t=now();
	if(!el||!ready||!opened||t-l<133000) return;
	l=t; if(el_irq()) nz.wdog++;
}
static void el_chip(int withphy){
	int i; u16 c;
	armed=0; cmd_out(14,0); window(1); ew(0x1c,0); ew(0x16,0);
	cmd_out(3,0); cmd_out(10,0); cmd_out(0x17,0); reset(); cmd_out(13,0xff);
	window(0); ew(4,0); ew(4,1); ew(8,0x3f00);
	window(2); for(i=0;i<6;i+=2){ ew(i,mac[i]|mac[i+1]<<8); ew(6+i,0); }
	reset();
	window(1); for(i=0;i<31&&(er(0x1a)&0x8000);i++) ew(0x1a,0);
	cmd_out(0x12,2047);
	ew(0x16,0x800); c=er(0)&~0x30; ew(0,c); ew(0x1c,0); ew(0x16,0);
	if(withphy){
		window(3); ew(8,0x8040); delay_us(2000); ew(8,0xc040); reset(); delay_us(2000); ew(8,0x8040); delay_us(2000);
		window(4); ew(10,0); cmd_out(0x17,0); delay_us(2000);
		window(3); c=er(0); i=er(2); ew(0,c); ew(2,(i&~0x70)|0x60); window(1);
		for(phy=0;phy<32;phy++){ i=mii_read(phy,1); if(i>0&&i!=0xffff) break; }
		if(phy>31){ phy=-1; kprint("pbnet: no PHY found\n"); }
		else { kprint("pbnet: PHY %d, status %x\n",phy,i); mii_write(phy,0,0x1200); }   /* also lifts the isolation at address 0 */
		nz.bmsr=0;
	}
	cmd_out(15,0x16); cmd_out(0x10,7); cmd_out(4,0); cmd_out(9,0); overrun=0; arm();
}
static void el_off(void){ kn(K_acquire_sem,lock); armed=0; cmd_out(14,0); cmd_out(3,0); cmd_out(10,0); kn(K_release_sem_etc,lock,1,0); }
static void el_link(void){                      /* while holding `lock`: track link and full/half duplex */
	int s,g; u16 m;
	checked=now(); if(phy<0) return;
	mii_read(phy,1); s=mii_read(phy,1); if(s<0) return;
	if((s&0x24)!=(nz.bmsr&0x24)){
		g=(s&0x24)==0x24?mii_read(phy,4)&mii_read(phy,5):0;
		window(3); m=er(6)&~0x20; if(g&0x100||(!(g&0x80)&&g&0x40)) m|=0x20; ew(6,m); window(1);
		kprint("pbnet: link %s (%x, %x)%s\n",s&4?"up":"down",s,g,m&0x20?" full duplex":"");
	}
	nz.bmsr=s;
	window(4); s=er(4); window(1); if(s&0x2000){ nz.errors++; el_chip(0); }      /* receive buffer out of order */
}
static int el_fetch(u8 *b,u32 max){
	u32 n=0,i; u16 s; int z;
	kn(K_acquire_sem,lock);
	if(!opened){ kn(K_release_sem_etc,lock,1,NO_RESCHED); return 0; }
	if(now()-checked>16000000) el_link();
	s=er(0x18);
	if(!(s&0x8000)){
		if(s&0x4000) nz.errors++;
		else {
			n=s&0x7ff; if(n>max) n=max;
			for(i=0;i+1<n;i+=2){ *(u16 *)(b+i)=E16(0x10); eieio(); }
			if(n&1) b[n-1]=l(0x10);
			nz.rx++;
		}
		cmd_out(8,0); settle();
	}
	if(!full()) arm();
	if(full()){ z=0; kn(K_get_sem_count,isem,&z); if(z<=0) kn(K_release_sem_etc,isem,1,NO_RESCHED); }
	kn(K_release_sem_etc,lock,1,NO_RESCHED);
	return n;
}
static int el_send(const u8 *b,u32 n){
	u32 z=n<60?60:n,i,v=(z+3)&~3; u16 s; int t;
	kn(K_acquire_sem,lock);
	for(i=0;i<32&&((s=er(0x1a))&0x8000);i++){          /* collect errors of earlier packets, re-enable the transmitter */
		ew(0x1a,0); nz.errors++; if(s&0x3000){ cmd_out(11,0); settle(); cmd_out(0x12,2047); } cmd_out(9,0);
	}
	for(t=0;er(12)<v+8;t++){ if(t>200){ nz.errors++; kprint("pbnet: transmit stuck, restarted\n"); el_chip(0); break; } delay_us(1000); }
	cmd_out(0x13,n/4+20);
	ew(0x10,z); ew(0x10,0xffff);
	for(i=0;i+1<n;i+=2){ E16(0x10)=*(const u16 *)(b+i); eieio(); }
	if(n&1){ E16(0x10)=b[n-1]<<8; eieio(); i+=2; }
	for(;i<v;i+=2){ E16(0x10)=0; eieio(); }
	nz.tx++; kn(K_release_sem_etc,lock,1,NO_RESCHED);
	return 0;
}
static int el_start(void){                            /* does the card answer? read the MAC address */
	int i; u16 a;
	window(4); i=er(14)>>13; window(0); a=er(0);
	if(i!=4||er(14)>>13||a!=0x6d50){ kprint("pbnet: 3C574 does not respond (window %d, ID %x)\n",i,a); return -1; }
	for(i=0;i<3;i++){ ew(10,0x200|i); delay_us(2000); a=er(12); mac[2*i]=a>>8; mac[2*i+1]=a; }
	if((mac[0]&1)||!(mac[0]|mac[1]|mac[2])){ kprint("pbnet: 3C574 without a valid MAC address\n"); return -1; }
	kprint("pbnet: 3C574-TX in socket %d, MAC %02x:%02x:%02x:xx\n",socket,mac[0],mac[1],mac[2]);
	window(1); cmd_out(14,0); cmd_out(15,0); cmd_out(13,0xff); return 0;   /* acknowledge a pending event before TREX lets it through */
}
