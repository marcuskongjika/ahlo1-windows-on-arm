/* SPDX-License-Identifier: MPL-2.0 - between the sound card part (Microsoft's sample) and the speaker part */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
NTSTATUS SndStart(void);			/* PASSIVE. Fails when the UEFI did not start the audio processor */
void SndStop(void);				/* PASSIVE. Amplifier off, thread gone */
void SndPlay(int on);				/* any level up to DISPATCH */
void SndPush(const UCHAR *pcm, ULONG bytes);	/* 48 kHz, 16 bit, left and right. Up to DISPATCH */
void SndPower(int on);
int SndSlew(void);				/* how much faster the stream should run, in millionths */
#ifdef __cplusplus
}
#endif
