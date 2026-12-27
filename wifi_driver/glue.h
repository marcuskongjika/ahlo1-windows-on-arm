/* SPDX-License-Identifier: MPL-2.0 - between ahlowlan.c (card, queues, thread) and cx.cpp (Windows' Wi-Fi service) */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
NTSTATUS CxInitConfig(PWDFDEVICE_INIT di);
NTSTATUS CxInitialize(WDFDEVICE dev);		/* directly after WdfDeviceCreate */
NTSTATUS CxCapabilities(WDFDEVICE dev);
void CxPump(void);				/* driver thread only: takes what Windows sent */
void CxEnd(int final);				/* driver thread only: 0 = the radio is gone, 1 = the thread ends now */
NTSTATUS GlueAdapter(NETADAPTER_INIT *ai, NETADAPTER *ad);
NTSTATUS GlueStart(NETADAPTER ad);
void GlueWake(void);
void GlueLink(int up, const UCHAR bssid[6], ULONG kbps);
const UCHAR *GlueMac(void);
int GlueStopping(void);			/* 1 = Windows takes the card down: nothing unasked may be sent any more */
NTSTATUS Failed(const char *where, NTSTATUS s);
#ifdef __cplusplus
}
#endif
