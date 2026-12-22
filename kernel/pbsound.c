/* Sound: Singer/EASC of the PowerBook 1400 as /dev/audio/old/sound (old BeOS sound protocol), 44.1 kHz stereo, playback only */
#include "be.h"
#define A(r) IO[0x14000+(r)]
#define FRAMES 32768                                 /* ring size in stereo frames, power of two */
#define NDONE 32
static u8 *ring; static volatile u32 wr,rd;      /* running frame numbers */
static volatile u32 done[NDONE]; static volatile u32 fr,fw;
static volatile int running,silent; static u32 last_fill;   /* time of the last refill */ static int done_sem,lock,opened; static u32 gain[2];
static u32 par[13];                                  /* struct sound_setup, 52 bytes */
static void volume(void){
	static const u16 g[4]={256,215,181,152}; int k;
	for(k=0;k<2;k++){ u8 *c=(u8 *)par+16*k; gain[k]=c[13]?0:g[c[12]&3]>>((c[12]&63)>>2); }
}
/* Tunables, changeable at run time with echo "k NO VALUE" > /dev/audio/old/sound; read measurements with cat */
static u32 tune[8]={512,9999,6000,12000,1,CLOCKMODE,SOUNDMODE,0};            /* 0 minimum frames per interrupt, 1 from where on "full" is checked (9999 = never: on the real chip status bit 02 is always set), 2 prebuffer after running dry, 3 lead of the completion report, 4 22 kHz sample rate converter, 5 old clock, 6 sound (0 mute, chip untouched; 1 on; 2 on once AUTOTIME s have passed: with sound during startup the real machine froze, cause unknown), 7 storm test */
static struct { u32 padded,real,full,empty,waiting,hist[8]; } meas; static volatile int waiting; static u32 wait_since;
volatile int sound_brake; volatile u32 audio_only,rescue[8]; int sound_playing(void){ return running; }
static void fill(int n){
	u32 r=rd,w=wr; int i; u32 z=0; if(waiting) w=r;
	for(i=0;i<n;i++){
		u8 a=0x80,b=0x80;
		if(r!=w){ u8 *p=ring+2*(r&(FRAMES-1)); a=p[0]; b=p[1]; r++; z++; }
		A(0)=a; A(0x400)=b;
		if((u32)i>=tune[1]){ eieio(); if(A(0x804)&0x0a){ i++; meas.full++; break; } }  /* from here on bit 1 (left) and 3 (right) mean "full", not "empty" */
	}
	eieio(); rd=r; meas.real+=z; meas.padded+=i-z; last_fill=(u32)ktime();
}
static struct { u32 irq,empty,gap,next_log; } irqstat;      /* measurement for the system log: calls, underruns, largest gap in us */
#define LEVEL 5                                     /* 0-7 as in NetBSD (default 180>>5); 7 may overdrive the speaker */
static void halt(void){ A(0xf09)=1; A(0xf29)=1; A(0x801)=0; eieio(); IO[VIA2_IER]=0x10; eieio(); running=0; }
void sound_kill(void){ tune[6]=0; tune[7]=0; halt(); }
static void start(void){
	A(0xf09)=1; A(0xf29)=1; A(0x801)=0; A(0x802)=2; A(0x80f)=0; A(0x80a)=0; A(0x803)=2;
	A(0xf08)=0; A(0xf28)=0;                          /* without conversion: 44100 Hz */
	A(0xf06)=LEVEL; A(0xf07)=LEVEL; A(0xf26)=LEVEL; A(0xf27)=LEVEL; A(0x806)=LEVEL<<2|LEVEL<<5; eieio();
	if(tune[4]){ A(0xf04)=A(0xf24)=0x7f; A(0xf05)=A(0xf25)=0xff; A(0xf08)=A(0xf28)=0x80; }
	A(0x801)=1; eieio(); waiting=1; wait_since=(u32)ktime(); fill(1024); (void)A(0x804);
	irqstat.irq=irqstat.empty=irqstat.gap=0; 
	silent=0; running=1; IO[VIA2_IER]=0x90; eieio(); A(0xf29)=0; eieio();
}
int sound_irq(void){                                   /* FIFO B half empty */
	int n=0; u8 st;
	if(tune[7]) return 0;
	if(!running||!((st=A(0x804))&4)) return 0;
	irqstat.irq++; if(st&8&&rd!=wr) irqstat.empty++;
	A(0xf29)=1; eieio();
	{ u32 q=((u32)ktime()-last_fill)/2000; meas.hist[q>7?7:q]++; }
	/* Prebuffer: after running dry, only continue once enough is queued or nothing more arrives; that way a delay costs just one gap */
	if(waiting&&(wr-rd>=tune[2]||(u32)ktime()-wait_since>150000)) waiting=0;
	if(rd==wr){ if(!waiting){ waiting=1; meas.empty++; wait_since=(u32)ktime(); } if(++silent>16){ waiting=0; halt(); return 1; } } else silent=0;
	/* If the interrupt is late, more than half is empty: fill until "full", at most as much as can have been played since last time */
	{ u32 t=(u32)ktime()-last_fill; if(!silent&&t>irqstat.gap) irqstat.gap=t; int m=t>46000?1024:t*441/20000+8; fill(m<(int)tune[0]?(int)tune[0]:m); }
	(void)A(0x804);
	while(fr!=fw&&(int)(rd+tune[3]-done[fr%NDONE])>=0){ fr++; n++; }
	if(n&&done_sem>0) kn(K_release_sem_etc,done_sem,n,NO_RESCHED);
	A(0xf29)=0; eieio();
	return 1;
}
/* The real Singer (version bb) always plays at 22050 Hz, measured: 1024 samples in 46.4 ms, with and without the rate converter. MAME plays
   44100 Hz without it; with tune[4]=1 (like NetBSD) both agree. BeOS delivers 44100 Hz, so average two frames each */
static int play(const short *s,u32 bytes){
	u32 n=bytes/8,i,m,w;
	while(n){
		u32 k=n>1024?1024:n;
		for(i=0;FRAMES-(wr-rd)<k;i++){ if(i>1000) return -1; delay_us(3000); }
		for(w=wr,i=0;i<k;i++,w++,s+=4){
			int l=(s[0]+s[2])>>1,r_avg=(s[1]+s[3])>>1;
			u8 *p=ring+2*(w&(FRAMES-1));
			p[0]=((l*(int)gain[0]+0x8000)>>16)>127?255:((l*(int)gain[0]+0x8000)>>16)+128;
			p[1]=((r_avg*(int)gain[1]+0x8000)>>16)>127?255:((r_avg*(int)gain[1]+0x8000)>>16)+128;
		}
		m=irq_off(); wr=w; if(!running&&(wr-rd>=1024||n==k)) start(); irq_restore(m);
		n-=k;
	}
	return 0;
}
static int buffer(u32 *h,u32 bytes){                 /* 32-byte header: number, count, time, length, -, sample clock */
	u64 t=ktime(),c; u32 m,ok; int e,n=0;
	if(bytes<32) return -1;
	/* The audio chain runs at priority 120. If it cannot keep up, nothing else would get CPU time (mouse, network stall) */
	if(audio_only>1666000&&!NO_BRAKE){ sound_brake++; delay_us(60000); t=ktime(); }
	kn(K_acquire_sem,lock);
	/* Sample clock: tune[5]=1 from the amount delivered (throttles itself under overload), 0 real elapsed time (froze twice at startup on the
	   real machine), 2 like 1 but slowly catches up (1/16) */
	{ static u64 sclock,first; static u32 old=9,left; u32 q=(bytes-32)/4*10000+left,d;      /* frames*10000/441 = us, carry the remainder; no 64-bit division */
	  if(!first) first=t; if(tune[5]==3&&t-first>AUTOTIME*1000000u) tune[5]=0;      /* 3: during startup like 1, then 0 */
	  if(tune[5]!=old){ old=tune[5]; sclock=t; left=0; q=(bytes-32)/4*10000; }
	  c=old?sclock:t; left=q%441; q/=441; d=t>sclock?(t-sclock>1000000?1000000:(u32)(t-sclock)):0; if(old==2) q+=d<q/16?d:q/16; sclock+=q; }
	h[2]=t>>32; h[3]=t; h[6]=c>>32; h[7]=c;
#if TEST_LOAD
	{ u32 a=(u32)t,b=(bytes-32)/4*10000/441*TEST_LOAD/100; while((u32)ktime()-a<b); }
#endif
	{ static u64 first_buf; if(!first_buf) first_buf=t; if(tune[6]==2&&t-first_buf>AUTOTIME*1000000u) tune[6]=1; }
	if(tune[6]!=1){                                  /* muted: just wait as long as the buffer would take */
		m=irq_off(); if(running) halt(); n=fw-fr+1; fr=fw; wr=rd; irq_restore(m);
		delay_us((bytes-32)/4*10000/441); if(done_sem>0) kn(K_release_sem_etc,done_sem,n,0);
		kn(K_release_sem_etc,lock,1,0); return 0;
	}
	e=play((const short *)(h+8),bytes-32);
	if((int)(wr-irqstat.next_log)>=0){ irqstat.next_log=wr+(wr<220500?44100:220500);      /* every 2 s at first, then every 10 s; from the interrupt it would not reach the log */
		kprint("pbsound: %d interrupts, %d dropouts, gap up to %d us\n",irqstat.irq,irqstat.empty,irqstat.gap); }
	m=irq_off(); ok=fw-fr<NDONE; if(ok){ done[fw%NDONE]=wr; fw++; if(!running) start(); if(wr-rd<=tune[3]){ n=fw-fr; fr=fw; } } irq_restore(m);
	if(n&&done_sem>0) kn(K_release_sem_etc,done_sem,n,NO_RESCHED);
	kn(K_release_sem_etc,lock,1,0);
	return e;
}
static int t_open(const char *n,u32 f,void **c){
	if(!ring){ ring=(u8 *)kn(K_malloc,2*FRAMES); if(!ring) return -1; }
	if(!lock){ lock=kn(K_create_sem,1,"pbsound"); kn(K_set_sem_owner,lock,2); }
	*c=0; if(!opened++){ done_sem=0; } return 0;
}
static int t_close(void *c){ if(--opened==0) done_sem=0; return 0; }
static int t_free(void *c){ return 0; }
static int t_control(void *c,u32 op,u32 *d,u32 l){
	int i;
	switch(op){
	case 9999: for(i=0;i<13;i++) d[i]=par[i]; return 0;
	case 10000: for(i=0;i<13;i++) par[i]=d[i]; par[8]=11; par[9]=par[10]=13; volume(); return 0;     /* stays 44.1 kHz, 16-bit big-endian stereo */
	case 10001: done_sem=*(int *)d; return done_sem<0?-1:0;
	case 10002: case 10005: case 10006: case 10009: return 0;
	case 10007: return buffer(d,d[4]);
	}
	return -1;
}
static char *txt; static int tl;                     /* 4 KB */
static void tx(const char *a){ while(*a&&tl<4000) txt[tl++]=*a++; }
static void tn(u32 v){ char b[12]; int i=11; b[11]=0; do b[--i]='0'+v%10; while(v/=10); tx(b+i); tx(" "); }
static void th8(u8 v){ static const char h[]="0123456789abcdef"; char b[4]={h[v>>4],h[v&15],' ',0}; tx(b); }
/* Measure the idle chip: status changes while filling (at which sample) and while draining (after how many us); at most 80 ms without interrupts */
static void measure(int src,int amount){
	u32 m,t0,i,l,k=0; u8 a,b; static struct { u32 w; u8 s; } e[24]; u32 kf;
	m=irq_off(); A(0xf09)=1; A(0xf29)=1; A(0x801)=0; A(0x802)=2; A(0x80f)=0; A(0x80a)=0; A(0x803)=2;
	if(src){ A(0xf04)=A(0xf24)=0x7f; A(0xf05)=A(0xf25)=0xff; A(0xf08)=A(0xf28)=0x80; } else A(0xf08)=A(0xf28)=0;
	eieio(); A(0x801)=1; eieio(); a=A(0x804); e[k].w=0; e[k++].s=a;
	for(i=1;i<=(u32)amount;i++){ A(0)=0x80; A(0x400)=0x80; eieio(); b=A(0x804); if(b!=a&&k<12){ e[k].w=i; e[k++].s=b; a=b; } }
	kf=k; t0=(u32)ktime(); do { l=(u32)ktime()-t0; b=A(0x804); if(b!=a&&k<24){ e[k].w=l; e[k++].s=b; a=b; } } while(l<80000);
	A(0x801)=0; eieio(); if(running) start(); irq_restore(m);
	tx(src?"SRC on, ":"SRC off, "); tn(amount); tx("samples\n fill:"); for(i=0;i<k;i++){ if(i==kf) tx("\n drain us:"); tx(" "); tn(e[i].w); th8(e[i].s); } tx("\n");
}
static int t_read(void *c,u32 h,u32 lo,void *b,u32 *l){
	int i; u32 n;
	if(!txt&&!(txt=(char *)kn(K_malloc,4096))) return -1;
	if(!lo){ if(txt[0]!='S'||!tl) tl=0;
		tx("Values: "); for(i=0;i<8;i++) tn(tune[i]); tx("\nreal padded full empty: "); tn(meas.real); tn(meas.padded); tn(meas.full); tn(meas.empty);
		tx("\ngaps per 2 ms: "); for(i=0;i<8;i++){ tn(meas.hist[i]); } tx("\nrunning irq ring: "); tn(running); tn(irqstat.irq); tn(wr-rd); tx("\nbrake: "); tn(sound_brake); tx("rescue: "); tn(rescue[0]); tn(rescue[1]); tn(rescue[2]); tx((const char *)&rescue[3]); { extern volatile u32 storm[8]; tx("\nstorm: "); tn(storm[0]); for(i=1;i<8;i++){ th8(storm[i]>>8); th8(storm[i]); } } tx("\n"); }
	n=lo<(u32)tl?tl-lo:0; if(n>*l) n=*l; for(i=0;i<(int)n;i++) ((char *)b)[i]=txt[lo+i]; *l=n; if(!n) tl=0; return 0;
}
static int number(const char **p,const char *e){ int v=0; while(*p<e&&**p==' ')(*p)++; while(*p<e&&**p>='0'&&**p<='9') v=v*10+*(*p)++-'0'; return v; }
static u32 hex(const char **p,const char *e){ u32 v=0; while(*p<e&&**p==' ')(*p)++; for(;*p<e&&**p!=' ';(*p)++){ char c=**p; v=v<<4|((c>='a'?c-'a'+10:c-'0')&15); } return v; }
static int t_write(void *c,u32 h,u32 lo,void *b,u32 *l){
	static char line[40]; static u32 line_n; const char *p=line,*e; int a,v,i; u32 k;
	if(*l>=32) return buffer(b,*l);
	for(k=0;k<*l;k++){ char ch=((char *)b)[k]; if(ch=='\n') break; if(line_n<39) line[line_n++]=ch; }          /* the shell writes in pieces: collect until end of line */
	if(k==*l) return 0;
	e=line+line_n; k=line_n; line_n=0; if(!k) return 0;
	if(!txt&&!(txt=(char *)kn(K_malloc,4096))) return -1;
	if(*p=='t'){ p++; a=number(&p,e); v=number(&p,e); tl=0; measure(a,v>1500?1500:v); return 0; }   /* t SRC COUNT */
	if(*p=='0'&&k==1){ for(i=0;i<8;i++) meas.hist[i]=0; meas.real=meas.padded=meas.full=meas.empty=0; return 0; }                /* 0 = clear counters */
	/* r ADDR COUNT: read bytes from IO+ADDR; w ADDR VALUE: write (all hexadecimal), result with cat */
	if(*p=='r'||*p=='w'){ char o=*p++; u32 ad=hex(&p,e),n=hex(&p,e); if(ad>=0x40000) return -1; if(o=='w'){ IO[ad]=n; eieio(); return 0; }
		tl=0; tx("S "); for(k=0;k<n&&k<256;k++){ if(k&&!(k&15)) tx("\n  "); th8(IO[ad+k]); eieio(); } tx("\n"); return 0; }
	if(*p=='k'){ p++; a=number(&p,e); v=number(&p,e); if(a<8) tune[a]=v; } return 0;                                        /* k NO VALUE */
}
static const TV tv[]={T(t_open),T(t_close),T(t_free),T(t_control),T(t_read),T(t_write)};
static const void *const hooks[]={&tv[0],&tv[1],&tv[2],&tv[3],&tv[4],&tv[5],0,0,0,0};
static const char *const names[]={"audio/old/sound",0};
static const char *const *t_publish(void){ return names; }
static const void *t_find(const char *n){ return hooks; }
static int t_init(void){ halt(); par[8]=11; par[9]=par[10]=13; volume(); kprint("pbsound: Singer/EASC, version %x\n",A(0x800)); return 0; }
static const TV dv[]={T(t_publish),T(t_find),T(t_init)};
const DRIVER sound_driver={"pbsound",2,0,&dv[0],&dv[1],&dv[2],0};
