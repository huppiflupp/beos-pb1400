/* Interrupt dispatch for the PB1400 (Whitney/M2) in place of Grand Central. BeOS numbers: 13 = internal IDE (Baboon). */
typedef unsigned char u8; typedef unsigned int u32;
extern volatile u32 MAC_IO; extern char GEN_IRQ[];
int kcall2(void *,void *,int);
#define IO ((volatile u8 *)MAC_IO)
#define VIA2_IFR 0x3a00
#define VIA2_IER 0x3c00
#define ICR 0x2a003
#define BABOON 0x1a0d9
#define eieio() __asm volatile("eieio")
int pmu_irq(void); void pmu_watchdog(void); void net_watchdog(void); int sound_irq(void); int net_irq(void);
#define SLOTS 0x3e00                                    /* slot lines as levels, 0 = request: bit 0 TREX, bit 3 Baboon */
/* TREX and Baboon share the summary line CA1, which only latches edges: while one holds it, the other stays silent. So, like
   NetBSD (pic_m2.c, wdc_pb.c), serve all sources by level until the line is free. An IDE INTRQ that no driver collects is cleared by
   reading the ATA status (internal bus bit 1, expansion bay bit 0). */
static int slots(void *frame){
	int e=net_irq(); u8 b=IO[BABOON]&3;
	if(b&2){ e=1; kcall2(GEN_IRQ,frame,13); if(IO[BABOON]&2){ (void)IO[0x1a01c]; eieio(); } }
	if(b&1){ e=1; (void)IO[0x1a09c]; eieio(); }
	return e;
}
/* Storm: if a source holds its line and nobody serves it, the timer never gets through again and everything stops. Detect this, record the
   state, turn the sound off */
volatile u32 storm[8]; static volatile u32 last_tick,irq_run; void sound_kill(void); void status_line(const char *,int);
static void storm_check(void){
	u32 t,i,k=0; char b[100]; static const char hx[]="0123456789abcdef";
	irq_run=0; __asm volatile("mftb %0":"=r"(t)); if(t-last_tick<2000000) return;
	storm[0]++; storm[1]=IO[VIA2_IFR]; storm[2]=IO[VIA2_IER]; storm[3]=IO[ICR]; storm[4]=IO[SLOTS]; storm[5]=IO[0x14804]; storm[6]=IO[0x1c00]<<8|IO[0x1a00]; storm[7]=IO[BABOON];
	if(IO[VIA2_IFR]&IO[VIA2_IER]&0x10) sound_kill();
	for(i=0;i<8;i++){ int j; b[k++]="SFEIATVB"[i]; for(j=12;j>=0;j-=4) b[k++]=hx[storm[i]>>j&15]; b[k++]=' '; } b[k]=0; status_line(b,6); last_tick=t;
}
int pb_irq(void *frame){
	int n,e;
	if(STORMGUARD&&++irq_run>2000) storm_check();
	for(n=0;n<8;n++){
		IO[VIA2_IFR]=0x02; eieio(); IO[ICR]=0x80; eieio();
		e=pmu_irq(); if(IO[VIA2_IFR]&0x10) e|=sound_irq();
		e|=slots(frame);
		if(!e)break;
	}
	return 0;
}
int pb_enable_irq(int i){ if(i==13&&!TEST_NOIRQ){ IO[VIA2_IER]=0x82; eieio(); } return 0; }
int pb_disable_irq(int i){ if(i==13){ IO[VIA2_IER]=0x02; eieio(); } return 0; }
extern char KDEBUG[]; 
void pbdebug(void){
	volatile u32 *once_flag=(volatile u32 *)(CONS_STATE+0x40); u32 t;
	extern const u32 debug_limit;
	__asm volatile("mftb %0":"=r"(t)); last_tick=t; irq_run=0;
	pmu_watchdog(); net_watchdog();
	{ static u32 l; u32 z; __asm volatile("mftb %0":"=r"(z));     /* every 16 ms: if a level is stuck in the Whitney, no lower level gets through either */
	  if(z-l>133000){ int n; l=z;
		for(n=0;n<8&&(IO[SLOTS]&0x09)!=0x09;n++) slots(0);   /* line is stuck: serve until it is free */
		if(IO[VIA2_IFR]&IO[VIA2_IER]&0x02){ IO[VIA2_IER]=0x02; eieio(); IO[VIA2_IER]=0x82; eieio(); } } }   /* do not clear the flag, only give the Whitney a new edge */
	__asm volatile("mftb %0":"=r"(t));
	if(debug_limit&&!*once_flag&&t>debug_limit){ *once_flag=1; kcall2(KDEBUG,0,0); }
}
