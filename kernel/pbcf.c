/* CF card (PC Card ATA) in a TREX socket as disk /dev/disk/pbcf/0/raw: polled, no card interrupt.
   Power-up sequence as proven on the real machine (this project's NetBSD driver trex.c). */
#include "be.h"
#define TC(r) IO[0x1c000+0x10*k+(r)]
extern volatile int trex_armed;
int cf_socket=-1; static u32 sectors; static int lock,probed; static volatile u8 *attr,*io;
static u8 model[41];
volatile struct { u32 count,errors,since,lba,st; } cfz;   /* diagnostics: since = time base at start of the current access, 0 = idle */
static void w(int r,u8 v){ io[r]=v; eieio(); }
static u8 l(int r){ u8 v=io[r]; eieio(); return v; }
static int ready(int drq){                          /* waits for !BSY and DRDY or DRQ; -1 on error or after 10 s */
	u64 t0=ktime(); u32 n=0; u8 s;
	for(;;){
		s=l(7);
		if(!(s&0x80)){ if(s&0x21) return -1; if(drq?s&8:(s&0x48)==0x40) return 0; }
		if(++n>400){ u32 t=(u32)(ktime()-t0); if(t>10000000) return -1; if(t>1500) delay_us(500); }
	}
}
static int command(u32 lba,int n,u8 c){
	w(6,0xe0|(lba>>24&15)); if(ready(0)){ l(1); if(l(7)&0x80) return -1; }
	w(2,n); w(3,lba); w(4,lba>>8); w(5,lba>>16); w(7,c); l(0xe); return 0;
}
static int transfer(u32 lba,u8 *b,u32 n,int writing){  /* n sectors, b even and locked */
	u32 i,j,m; int v,e=0;
	kn(K_acquire_sem,lock); { u32 z; __asm volatile("mftb %0":"=r"(z)); cfz.since=z|1; } cfz.count++;
	for(;n&&!e;n-=m,lba+=m){ cfz.lba=lba;
		m=n>64?64:n;
		for(v=0;v<3;v++){                             /* on errors retry the chunk up to three times */
			u16 *p=(u16 *)b;
			e=-1; if(command(lba,m,writing?0x30:0x20)) continue;
			for(i=0;i<m;i++){
				if(ready(1)) break;
				if(writing) for(j=0;j<256;j++){ *(volatile u16 *)io=*p++; eieio(); }
				else for(j=0;j<256;j++){ *p++=*(volatile u16 *)io; eieio(); }
			}
			if(i==m&&(!writing||!ready(0))){ e=0; b=(u8 *)p; break; }
			cfz.errors++; cfz.st=l(7)<<8|l(1);
			kprint("pbcf: %s sector %d: status %x error %x\n",writing?"Write":"Read",lba+i,l(7),l(1));
			w(0xe,6); delay_us(1000); w(0xe,2); delay_us(5000); ready(0);
		}
	}
	cfz.since=0; kn(K_release_sem_etc,lock,1,NO_RESCHED);
	return e?0x80000000|1:0;                          /* negative = error */
}
static int card_on(void){
	int k,i,n,cor; u8 *id;
	trex_armed=1; eieio(); { u32 h; __asm volatile("mfspr %0,1008":"=r"(h)); kprint("pbcf: HID0 %08x\n",h); }
	for(k=0;k<2;k++){
		if(TC(5)&0x0c) continue;
		if(kn(K_map_physical_memory,"pbcf_attr",0x80000000u+k*0x08000000u,0x1000,4,3,&attr)<0||
		   kn(K_map_physical_memory,"pbcf_io",0x84000000u+k*0x08000000u,0x1000,4,3,&io)<0) return -1;
		io+=0x300;
		if(!((TC(2)&2)&&(TC(5)&3)==3)){
			TC(1)=0x19; eieio(); delay_us(1000); TC(2)=2; eieio();
			for(i=0;i<200&&(TC(5)&3)!=3;i++) delay_us(10000);
			if((TC(5)&3)!=3){ kprint("pbcf: socket %d not ready (%x)\n",k,TC(5)); continue; }
			delay_us(100000); TC(1)=0x19; TC(7)=0xff; TC(3)=0xff; TC(4)=0xff; TC(5)=0xff; eieio(); delay_us(300000);
		}
		TC(1)=0x39; eieio();                          /* attribute memory: read the CIS */
		{ int kind=0; cor=0;
		for(i=0,n=0;n<64&&i<0x3f0;n++){
			u8 t=attr[i],len=attr[i+2];
			if(t==0xff) break;
			if(t==0){ i+=2; continue; }
			if(t==0x21) kind=attr[i+4];
			if(t==0x1a){ int q,z=(attr[i+4]&3)+1; for(q=0;q<z;q++) cor|=attr[i+8+2*q]<<(8*q); }
			i+=4+2*len;
		}
		if(kind!=4||!cor||cor>0xffe){ TC(1)=0x19; eieio(); kprint("pbcf: socket %d holds no CF card (type %x, %x)\n",k,kind,cor); continue; } }
		attr[cor]=0x41; eieio(); delay_us(20000);     /* index 1: I/O mode, 16 registers from 0x300 */
		TC(1)=0x19; eieio();                          /* attribute bit off, otherwise I/O does not reach the card */
		w(0xe,2); w(6,0xe0); delay_us(1000);
		if(ready(0)){ kprint("pbcf: card does not respond (status %x)\n",l(7)); continue; }
		w(7,0xec); l(0xe);
		if(ready(1)){ kprint("pbcf: IDENTIFY failed (status %x)\n",l(7)); continue; }
		id=(u8 *)kn(K_malloc,512); if(!id) return -1;
		for(i=0;i<256;i++){ ((u16 *)id)[i]=*(volatile u16 *)io; eieio(); }
		sectors=id[120]|id[121]<<8|id[122]<<16|(u32)id[123]<<24;
		for(i=0;i<40;i++) model[i]=id[54+(i^1)];
		for(i=40;i&&model[i-1]<=' ';i--) model[i-1]=0;
		lock=kn(K_create_sem,1,"pbcf"); kn(K_set_sem_owner,lock,2); cf_socket=k;
		kprint("pbcf: %s in socket %d, %d sectors\n",model,k,sectors);
		return 0;
	}
	kprint("pbcf: no CF card\n"); return -1;
}
static int rw(u32 h,u32 lo,u8 *b,u32 *cnt,int writing){
	u32 lba=h<<23|lo>>9,v=lo&511,left=*cnt,n,ok=0,i; int e=0; u16 bounce[256];
	*cnt=0;
	if(h>>9||lba>=sectors) return 0;
	if(left>(u64)(sectors-lba)*512-v) left=(sectors-lba)*512-v;
	while(left&&!e){
		if(v||left<512||((u32)b&1)){                  /* partial sector or odd address: go through a bounce buffer */
			n=512-v; if(n>left) n=left;
			if(!writing||n<512) e=transfer(lba,(u8 *)bounce,1,0);
			if(!e){ if(writing){ for(i=0;i<n;i++) ((u8 *)bounce)[v+i]=b[i]; e=transfer(lba,(u8 *)bounce,1,1); }
				else for(i=0;i<n;i++) b[i]=((u8 *)bounce)[v+i]; }
			v=0; if(!e) lba++;
		} else {
			n=left&~511; if(n>32768) n=32768;
			e=kn(K_lock_memory,b,n,writing?0:2); if(e<0) break;
			e=transfer(lba,b,n>>9,writing); kn(K_unlock_memory,b,n,writing?0:2);
			if(!e) lba+=n>>9;
		}
		if(!e){ b+=n; left-=n; ok+=n; }
	}
	*cnt=ok; return e<0?e:0;
}
static int c_open(const char *n,u32 f,void **c){ *c=0; return cf_socket<0?-1:0; }
static int c_null(void *c){ return 0; }
static int c_read(void *c,u32 h,u32 lo,u8 *b,u32 *n){ return rw(h,lo,b,n,0); }
static int c_write(void *c,u32 h,u32 lo,u8 *b,u32 *n){ return rw(h,lo,b,n,1); }
static int c_control(void *c,u32 op,u32 *d,u32 len){
	switch(op){
	case 1: d[0]=sectors<<9; return 0;
	case 7: d[0]=512; d[1]=sectors; d[2]=1; d[3]=1; ((u8 *)d)[16]=0; ((u8 *)d)[17]=0; ((u8 *)d)[18]=0; ((u8 *)d)[19]=0; return 0;
	case 15: d[0]=0; return 0;
	case 20: return 0;                                /* the card writes immediately, no cache */
	}
	return -1;
}
static const TV tv[]={T(c_open),T(c_null),T(c_null),T(c_control),T(c_read),T(c_write)};
static const void *const hooks[]={&tv[0],&tv[1],&tv[2],&tv[3],&tv[4],&tv[5],0,0,0,0};
static const char *const names[]={"disk/pbcf/0/raw",0},*const empty[]={0};
static const char *const *c_publish(void){ if(!probed){ probed=1; card_on(); } return cf_socket<0?empty:names; }
static const void *c_find(const char *n){ return hooks; }
static int c_init(void){ return 0; }
static const TV dv[]={T(c_publish),T(c_find),T(c_init)};
const DRIVER cf_driver={"pbcf",2,0,&dv[0],&dv[1],&dv[2],0};
