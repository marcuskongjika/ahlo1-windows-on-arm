/* SPDX-License-Identifier: MIT - messages between Windows' Wi-Fi service and the driver, see msg.cpp */
#pragma once
#include "drv.h"
#ifdef __cplusplus
extern "C" {
#endif
/* from Windows. n counts the 16 byte header too. 0 = good */
int msg_scan(const UCHAR *m, ULONG n, ULONG ver, struct sta_req *q);
int msg_join(const UCHAR *m, ULONG n, ULONG ver, struct sta_req *q);
int msg_radio(const UCHAR *m, ULONG n, ULONG ver, struct sta_req *q);
int msg_keys(UCHAR *m, ULONG n, ULONG ver, struct sta_req *q, int max);	/* how many, pair key first. -1 = bad, -2 = a kind we cannot do. Wipes the message */
/* to Windows. 0 = good, then give it back with msg_free */
int msg_done(USHORT id, USHORT port, ULONG transaction, ULONG ver, UCHAR **m, ULONG *n);
int msg_bss(const struct sta_bss *b, USHORT port, ULONG ver, UCHAR **m, ULONG *n);
int msg_joined(const struct sta_join *j, int cancelled, USHORT port, ULONG ver, UCHAR **m, ULONG *n);
int msg_link(const struct sta_join *j, const UCHAR mac[6], USHORT port, ULONG ver, UCHAR **m, ULONG *n);
int msg_lost(const UCHAR bssid[6], int why, USHORT port, ULONG ver, UCHAR **m, ULONG *n);
int msg_radio_state(int hard, int soft, ULONG ver, UCHAR **m, ULONG *n);
int msg_statistics(const UCHAR bssid[6], int chan, int kind, ULONG tx, ULONG rx, ULONG failed, ULONG ver, UCHAR **m, ULONG *n);
int msg_power_save(ULONG ver, UCHAR **m, ULONG *n);
void msg_free(UCHAR *m);
#ifdef __cplusplus
}
#endif
