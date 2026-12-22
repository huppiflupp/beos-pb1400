/*
 * PMU of the PowerBook 1400 in place of the CUDA chip: keyboard, mouse, clock, power off.
 * Shift register in VIA1, handshake on pseudo-VIA2 port B (PB1 = acknowledge, PB2 = request, both active low).
 * pmu_irq() collects ADB packets and passes them straight to the BeOS kernel's handlers.
*/
typedef unsigned char u8; typedef unsigned int u32;
extern volatile u32 MAC_IO; extern char MOUSE_HANDLER[], KEY_HANDLER[]; extern volatile u8 ADB_MICE[];
int kcall3(void *,int,void *,int);
#define IO ((volatile u8 *)MAC_IO)
#define V1(r) IO[(r)*0x200]
#define PB  IO[0x2000]
#define DDR IO[0x2400]
#define SR 10
#define ACR 11
#define IFR 13
#define IER 14
#define CB1 0x10
#define eieio() __asm volatile("eieio")
#define THR_NAME 0x3c8                              /* kernel R5.0.3: name in the thread record (find_thread) */
#define PG_FREE 0x1b76f0
#define USED_SWAP 0x1b7710

static u32 tb(void){ u32 t; __asm volatile("mftb %0":"=r"(t)); return t; }
static u32 irq_off(void){ u32 m; __asm volatile("mfmsr %0":"=r"(m)); __asm volatile("mtmsr %0; isync"::"r"(m&~0x8000)); return m; }
static void irq_restore(u32 m){ __asm volatile("mtmsr %0; isync"::"r"(m)); }

static int wait_ack(int active){                      /* at most 50 ms (time base 8.33 MHz) */
	u32 t0=tb();
	while(((PB&2)==0)!=active) if(tb()-t0>416000) return -1;
	return 0;
}
static int strobe(void){
	int e;
	PB=PB&~4; eieio(); e=wait_ack(1);
	PB=PB|4; eieio();
	return e?e:wait_ack(0);
}
static int put(u8 b){ V1(ACR)=V1(ACR)|0x1c; eieio(); V1(SR)=b; eieio(); return strobe(); }
static int get(u8 *b){
	int e;
	V1(ACR)=(V1(ACR)&~0x10)|0x0c; eieio(); (void)V1(SR); eieio();
	e=strobe(); *b=V1(SR); eieio(); return e;
}
/* ls: send the length; rn: 0 no reply, >0 fixed count, <0 length byte first. Result: number of reply bytes or -1 */
struct stats { u32 irq,wdog,errors,adb,ticks,last,quiet,shown,cnt; u8 r[8]; };      /* counters for the watchdog and the diagnostic line */
#define Z ((volatile struct stats *)(CONS_STATE+0x700))
static int pmu(int cmd,int ls,int n,const u8 *d,int rn,u8 *r){
	int i,e=-1; u32 m=irq_off(); u8 l;
	V1(IER)=CB1; eieio();
	if(wait_ack(0)||put(cmd)||(ls&&put(n))) goto done;
	for(i=0;i<n;i++) if(put(d[i])) goto done;
	if(rn<0){ if(get(&l)) goto done; rn=l; }
	for(i=0;i<rn;i++){ if(get(&l)) goto done; if(i<16) r[i]=l; }
	e=rn>16?16:rn;
done:	if(!TEST_NOIRQ) V1(IER)=0x80|CB1;
	eieio();
	irq_restore(m);
	if(e<0) Z->errors++;
	return e;
}
int pmu_start(void){                              /* in place of cudaprobe */
	static const u8 mask[1]={0x50}, poll[4]={0,0x86,0,0x0c};   /* ADB + environment; poll devices 2 and 3 */
	u8 r[16]; int i;
	PB=PB|4; eieio(); DDR=DDR|4; eieio();
	V1(IER)=0x7f; eieio();
	IO[0x2a003]=0x80; eieio();                      /* Whitney ICR: mask level 0 and acknowledge old events, like NetBSD at startup */
	pmu(0x70,0,1,mask,0,r);
	pmu(0x20,1,4,poll,0,r);
	for(i=0;i<4;i++) if(pmu(0x78,0,0,0,-1,r)<1||!r[0]) break;     /* discard old events */
	return 1;
}
#define ctrl  (*(u8 *)(CONS_STATE+0x7f0))             /* no .bss in the image, hence a fixed (zeroed) location */
#define click (*(u8 *)(CONS_STATE+0x7f1))             /* 0 up, 1 left pressed, 2 right pressed */
/* one-button mouse: Ctrl+click = right button; decided on press, valid until release */
static void one_button(u8 *d){
	if(d[0]&0x80){ click=0; return; }
	if(!click) click=ctrl?2:1;
	if(click==2){ d[0]|=0x80; d[1]&=0x7f; }
}
static void note_ctrl(const u8 *d,int n){
	int i; for(i=0;i<n;i++) if((d[i]&0x7f)==0x36) ctrl=!(d[i]&0x80);
}
static void collect(void){
	u8 r[16]; int n,i,j;
	for(i=0;i<8;i++){
		V1(IFR)=CB1; eieio();
		n=pmu(0x78,0,0,0,-1,r);
		if(n<1||!r[0]) break;
		for(j=0;j<4;j++) Z->r[j]=j<n?r[j]:0;
		if((r[0]&0x10)&&n>2) Z->adb++;
		if((r[0]&0x10)&&n>2){                      /* {cause, ADB command, data...} */
			int g=r[1]>>4;
			if(g==3){ ADB_MICE[g*10+3]=2;     /* number of buttons; otherwise do_mouse_read masks all buttons away */
				one_button(r+2); kcall3(MOUSE_HANDLER,g,r+2,n-2);
			} else if(g==2){ note_ctrl(r+2,n-2); kcall3(KEY_HANDLER,g,r+2,n-2); }
		}
	}
}
int pmu_irq(void){
	if(!(V1(IFR)&CB1)) return 0;
	Z->irq++; Z->quiet=0; collect(); return 1;
}
/* Watchdog, from the timer interrupt (EE off): the PMU reports an event with a single edge and then stays silent until 0x78. If that edge
   is lost (proven on the real machine under NetBSD), mouse and keyboard would be dead. Check every 16 ms, ask anyway after 0.5 s of silence. */
void status_line(const char *,int);
void pmu_watchdog(void){
	static int starving; u32 t=tb();
	Z->ticks++;
	if(t-Z->last<133000) return;
	Z->last=t;
	if(V1(IFR)&CB1){ Z->wdog++; Z->quiet=0; collect(); }
	else if(++Z->quiet>=30){ Z->quiet=0; collect(); }
	{ static u32 since_t,seen; u32 *th; extern volatile u32 audio_only,rescue[8]; extern char K_set_thread_priority[]; int kn(void *,...);
	  __asm volatile("mfspr %0,1010":"=r"(th));
	  /* If only audio priority runs for long (110 and up, normally 120; input and screen are at 100-103; thread record +0x2c according to set_thread_priority), mouse and network stall. pbsound.c goes to
	     sleep after 0.2 s; if BeOS's own audio chain hangs, put the running thread at priority 10 here after 1.5 s. Independent of the sound driver */
	  if(th[0x2c/4]<110||!seen) since_t=t; seen=1; audio_only=t-since_t;
	  if(audio_only>12500000){ int i; rescue[0]++; rescue[1]=th[0]; rescue[2]=th[0x2c/4]; for(i=0;i<4;i++) rescue[3+i]=((u32 *)((char *)th+THR_NAME))[i];
		if(!NO_RESCUE) kn(K_set_thread_priority,th[0],10); since_t=t; starving=20; } }
	if((PMUDIAG||starving)&&t-Z->shown>4000000){
		if(starving) starving--;
		static const char hx[]="0123456789abcdef"; char b[110]; int k=0,i,j; u32 v[8]; extern volatile u32 nz[6];
		Z->shown=t; v[0]=Z->irq; v[1]=Z->wdog; v[2]=Z->errors; v[3]=Z->adb; v[4]=Z->ticks; v[5]=*(volatile u32 *)Z->r; v[6]=V1(IFR)<<24|V1(IER)<<16|V1(ACR)<<8|PB; v[7]=0;
		for(i=0;i<7;i++){ b[k++]="iwfatrv"[i]; for(j=i<5?12:28;j>=0;j-=4) b[k++]=hx[v[i]>>j&15]; b[k++]=' '; }
		b[k++]='|'; for(i=0;i<6;i++){ b[k++]=' '; b[k++]="NWRTFL"[i]; for(j=12;j>=0;j-=4) b[k++]=hx[nz[i]>>j&15]; }
		b[k]=0; status_line(b,0);
		{ extern volatile u32 cfz[5]; volatile u8 *x=&IO[0x1c000]; u32 *th; int q; const char *nm;
		  __asm volatile("mfspr %0,1010":"=r"(th));
		  v[0]=cfz[0]; v[1]=cfz[1]; v[2]=cfz[2]?(t-cfz[2])/8333:0; v[3]=cfz[4]; v[4]=IO[0x2a003]<<8|IO[0x3a00]; v[5]=IO[0x3e00]<<8|IO[0x3c00];
		  v[6]=x[9]<<8|x[0x19]; v[7]=x[5]<<8|x[0x15]; 
		  for(k=0,i=0;i<8;i++){ b[k++]="CEDSIHQK"[i]; for(j=12;j>=0;j-=4) b[k++]=hx[v[i]>>j&15]; b[k++]=' '; }
		  v[0]=x[1]<<8|x[0x11]; v[1]=*(volatile u32 *)PG_FREE; v[2]=((volatile u32 *)USED_SWAP)[1]>>12; v[3]=th[0];
		  for(i=0;i<4;i++){ b[k++]="cFUP"[i]; for(j=12;j>=0;j-=4) b[k++]=hx[v[i]>>j&15]; b[k++]=' '; }
		  nm=(const char *)th+THR_NAME; for(q=0;q<16&&nm[q]>=32&&nm[q]<127;q++) b[k++]=nm[q]; while(k<98) b[k++]=' ';
		  b[k]=0; status_line(b,1);
		  for(i=0;i<3;i++){ volatile u8 *m=(volatile u8 *)(CONS_STATE+0x800)+100*(((*(volatile u32 *)(CONS_STATE+0x7f4)>>8)+1+i)%3);
			for(k=0;k<98;k++) b[k]=m[k]>=32?m[k]:' '; b[98]=0; status_line(b,4-i); }
		}
	}
}
u32 pmu_time(void){ u8 r[16]; return pmu(0x38,0,0,0,4,r)==4?*(u32 *)r:0; }
int pmu_set_time(u32 t){ u8 r[16]; return pmu(0x30,0,4,(u8 *)&t,0,r)<0?-1:0; }
int pmu_power_off(void){ u8 r[16]; return pmu(0x7e,0,4,(const u8 *)"MATT",1,r)<0?-1:0; }
int pmu_restart(void){ u8 r[16]; return pmu(0xd0,0,0,0,0,r)<0?-1:0; }
