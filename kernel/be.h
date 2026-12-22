/* Glue between our C code (SysV ABI) and the BeOS kernel (PEF ABI) */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
extern volatile u32 MAC_IO;
#define IO ((volatile u8 *)MAC_IO)
#define eieio() __asm volatile("eieio")
int kn(void *fn,...);                               /* start.S: up to 7 arguments */
#define K(n) extern char K_##n[]
K(dprintf);K(create_sem);K(delete_sem);K(set_sem_owner);K(acquire_sem);K(acquire_sem_etc);K(release_sem_etc);K(get_sem_count);
K(malloc);K(lock_memory);K(unlock_memory);K(map_physical_memory);K(snooze);K(system_time);
#define kprint(...) kn(K_dprintf,__VA_ARGS__)
#define delay_us(t) kn(K_snooze,0,(t))              /* bigtime_t = two registers */
u64 ktime(void);
static inline u32 irq_off(void){ u32 m; __asm volatile("mfmsr %0":"=r"(m)); __asm volatile("mtmsr %0; isync"::"r"(m&~0x8000)); return m; }
static inline void irq_restore(u32 m){ __asm volatile("mtmsr %0; isync"::"r"(m)); }
typedef struct { void *f; u32 toc; } TV;             /* function pointer in PEF format */
#define T(f) {(void *)(f),0x198000}
typedef struct { const char *name; u32 api; const TV *init_hw,*publish,*find,*init,*uninit; } DRIVER;
#define VIA2_IER 0x3c00
#define NO_RESCHED 2                               /* B_DO_NOT_RESCHEDULE */
#define INTERRUPTIBLE 1
#define TIMEOUT 8
