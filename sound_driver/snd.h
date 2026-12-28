/* SPDX-License-Identifier: MPL-2.0 */
/* Ahlo 1 speaker: talks to the running audio processor, opens the playback chain, switches the amplifier, keeps the sound flowing.
 * The same file runs in the PC test, in the UEFI and in the Windows driver. One thread only. */
#ifndef SND_H
#define SND_H
#include <stdint.h>
#include <stddef.h>

/* reserved memory behind the page of the Wi-Fi driver, without cache */
#define SND_BASE	0x84A40000u	/* wall tables at +0, +1000, +2000 */
#define SND_SIZE	0x00040000u
#define SND_PAGE	0x84A43000u	/* left by UEFI */
#define SND_DATA	0x84A50000u	/* the only memory the audio processor may read: 64 KB */
#define SND_DATA_SIZE	0x00010000u
#define SND_META	0x84A60000u	/* only during the start */
#define SND_ENTRY	101		/* of the memory wall */
#define SND_BANK	71
#define SND_STREAM	0x1001u
#define SND_MAGIC0	0x4F4C4841u
#define SND_MAGIC1	0x31444E53u
#define SND_EXITED	0x54495845u
#define SND_VERSION	2u		/* 1 = the first Windows driver, which must not take this one over */
enum { S_MAGIC0, S_MAGIC1, S_VERSION, S_START_LO, S_START_HI, S_SLAVE, S_SUM, S_USED, S_EXIT, S_EXIT_VOTES, S_EXIT_SLAVE, S_EXIT_SMR, S_EXIT_S2CR, S_EXIT_SCTLR, S_EXIT_FSR, S_WORDS };

/* what the surroundings provide */
uint32_t os_rd(uint64_t pa);
void os_wr(uint64_t pa, uint32_t v);
void os_dsb(void);
uint64_t os_us(void);
void os_delay(uint32_t us);		/* exact, a few us */
void os_pause(uint32_t us);		/* may sleep */
void os_log(const char *f, ...);	/* %d %u %x %s only */
void os_step(const char *next);		/* log and save */
int  os_stop(void);
int  os_want(void);			/* is somebody playing? -1 = switch off right now */
uint32_t os_pull(int16_t *lr, uint32_t frames);	/* 48 kHz, left and right; returns how many it had */
void os_idle(int moved, int playing);	/* end of every round: a short sleep if nothing moved */

struct snd_state { uint32_t open, playing, starts, faults, sent, done, bad, dry; };
extern struct snd_state snd;
const char *snd_run(void);		/* NULL = stopped because os_stop said so. Everything is off afterwards */
#endif
