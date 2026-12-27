/* SPDX-License-Identifier: MIT
 * Copyright (c) the authors of the x-Glass project (AppleCentauriWifi driver) for the way the messages are built and read;
 * changes for the Ahlo 1 port under the same license.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation
 * files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions: The above copyright notice and this permission notice
 * shall be included in all copies or substantial portions of the Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY
 * OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 * PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR
 * THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 * Every message is made and read by Microsoft's own library (WificxTLVGenParse.lib), nothing is encoded by hand. */
#include <ntddk.h>
#define NDIS_MINIPORT_DRIVER 1
#define NDIS680_MINIPORT 1
#define NDIS_WDM 1
#include <ndis.h>
#include <dot11wificxintf.h>
#include <dot11wificxtypes.hpp>
#include <TlvGeneratorParser.hpp>
#include "msg.h"

#define TAG 'sgmW'
#define HDR ((ULONG)sizeof(WDI_MESSAGE_HEADER))
#define BODY(m) ((m) + HDR)

/* the library gets its memory here */
void *__cdecl operator new(size_t n, ULONG_PTR) noexcept { return n && n <= 0x10000 ? ExAllocatePool2(POOL_FLAG_NON_PAGED, n, TAG) : nullptr; }
void __cdecl operator delete(void *p) noexcept { if (p) ExFreePoolWithTag(p, TAG); }
void __cdecl operator delete(void *p, size_t) noexcept { operator delete(p); }
void __cdecl operator delete[](void *p) noexcept { operator delete(p); }
void __cdecl operator delete[](void *p, size_t) noexcept { operator delete(p); }

template <class T, class E> static void lend(T &a, const E *p, ULONG n) { a.pElements = const_cast<E *>(p); a.ElementCount = n; a.MemoryInternallyAllocated = FALSE; }
template <class T> static void take(T &a) { a.pElements = nullptr; a.ElementCount = 0; }
static int size_bad(ULONG n, ULONG ver) { return n < HDR || n > 65536 || ver < WDI_VERSION_MIN_SUPPORTED || ver > WDI_VERSION_LATEST; }
static WDI_BAND_ID band(int chan) { return chan > 14 ? WDI_BAND_ID_5000 : WDI_BAND_ID_2400; }
static ULONG quality(int rssi) { return rssi <= -100 ? 0 : rssi >= -50 ? 100 : (ULONG)(2 * (rssi + 100)); }
static int same(const void *a, const void *b, ULONG n) { return RtlCompareMemory(a, b, n) == n; }

/* ---- from Windows ---- */
extern "C" int msg_scan(const UCHAR *m, ULONG n, ULONG ver, struct sta_req *q)
{
	if (size_bad(n, ver))
		return -1;
	WDI_SCAN_PARAMETERS p; TLV_CONTEXT c = { 0, ver };
	if (ParseWdiTaskScanToIhv(n - HDR, BODY(m), &c, &p) != NDIS_STATUS_SUCCESS)
		return -1;
	q->passive = p.ScanModeParameters.AllowedScanType == WDI_SCAN_TYPE_PASSIVE_ONLY;
	q->max_ms = p.DwellTime.MaximumScanTime;
	for (UINT32 i = 0; i < p.SSIDList.ElementCount && q->nname < RQ_NAMES; i++) {
		const auto &s = p.SSIDList.pElements[i];
		if (!s.ElementCount || s.ElementCount > 32)
			continue;
		q->name[q->nname].len = (UCHAR)s.ElementCount;
		RtlCopyMemory(q->name[q->nname++].name, s.pElements, s.ElementCount);
	}
	CleanupParsedWdiTaskScanToIhv(&p);
	return 0;
}
extern "C" int msg_join(const UCHAR *m, ULONG n, ULONG ver, struct sta_req *q)
{
	if (size_bad(n, ver))
		return -1;
	WDI_TASK_CONNECT_PARAMETERS p; TLV_CONTEXT x = { 0, ver };
	if (ParseWdiTaskConnectToIhv(n - HDR, BODY(m), &x, &p) != NDIS_STATUS_SUCCESS)
		return -1;
	const WDI_CONNECT_PARAMETERS_CONTAINER &c = p.ConnectParameters;
	bool psk = false, open = false, ccmp = false, none = false, group = false;
	if (c.SSIDList.ElementCount && c.SSIDList.pElements[0].ElementCount && c.SSIDList.pElements[0].ElementCount <= 32) {
		q->nname = 1;
		q->name[0].len = (UCHAR)c.SSIDList.pElements[0].ElementCount;
		RtlCopyMemory(q->name[0].name, c.SSIDList.pElements[0].pElements, q->name[0].len);
	}
	for (UINT32 i = 0; i < c.AuthenticationAlgorithms.ElementCount; i++) {
		psk |= c.AuthenticationAlgorithms.pElements[i] == WDI_AUTH_ALGO_RSNA_PSK;
		open |= c.AuthenticationAlgorithms.pElements[i] == WDI_AUTH_ALGO_80211_OPEN;
	}
	for (UINT32 i = 0; i < c.UnicastCipherAlgorithms.ElementCount; i++) {
		ccmp |= c.UnicastCipherAlgorithms.pElements[i] == WDI_CIPHER_ALGO_CCMP;
		none |= c.UnicastCipherAlgorithms.pElements[i] == WDI_CIPHER_ALGO_NONE;	/* WEP is "open" too, but has a cipher */
	}
	for (UINT32 i = 0; i < c.MulticastCipherAlgorithms.ElementCount; i++)
		group |= c.MulticastCipherAlgorithms.pElements[i] == WDI_CIPHER_ALGO_CCMP;
	q->open = !psk && open && none;
	for (UINT32 i = 0; i < p.PreferredBSSEntryList.ElementCount && q->nbss < RQ_BSS; i++) {
		const WDI_CONNECT_BSS_ENTRY_CONTAINER &e = p.PreferredBSSEntryList.pElements[i]; bool use = true;
		if (c.Optional.DisallowedBSSIDs_IsPresent)
			for (UINT32 k = 0; k < c.DisallowedBSSIDs.ElementCount; k++)
				if (same(c.DisallowedBSSIDs.pElements[k].Address, e.BSSID.Address, 6))
					use = false;
		if (c.Optional.AllowedBSSIDs_IsPresent && c.AllowedBSSIDs.ElementCount) {
			bool in = false;
			for (UINT32 k = 0; k < c.AllowedBSSIDs.ElementCount; k++)
				in |= same(c.AllowedBSSIDs.pElements[k].Address, e.BSSID.Address, 6) != 0;
			use &= in;
		}
		if (!use)
			continue;
		RtlCopyMemory(q->bssid[q->nbss], e.BSSID.Address, 6);
		q->chan[q->nbss++] = (UCHAR)e.ChannelInfo.ChannelNumber;
	}
	CleanupParsedWdiTaskConnectToIhv(&p);
	(void)group;
	return !q->nname ? -1 : q->open || (psk && ccmp) ? 0 : -2;
}
extern "C" int msg_radio(const UCHAR *m, ULONG n, ULONG ver, struct sta_req *q)
{
	if (size_bad(n, ver))
		return -1;
	WDI_SET_RADIO_STATE_PARAMETERS p; TLV_CONTEXT c = { 0, ver };
	if (ParseWdiTaskSetRadioStateToIhv(n - HDR, BODY(m), &c, &p) != NDIS_STATUS_SUCCESS)
		return -1;
	q->on = p.SoftwareRadioState != 0;
	CleanupParsedWdiTaskSetRadioStateToIhv(&p);
	return 0;
}
static void wipe_blob(WDI_PRIVATE_BYTE_BLOB &b) { if (b.pElements && b.ElementCount) RtlSecureZeroMemory(b.pElements, b.ElementCount); }
extern "C" int msg_keys(UCHAR *m, ULONG n, ULONG ver, struct sta_req *q, int max)
{
	int k = 0, r = 0;

	if (size_bad(n, ver))
		return -1;
	{
		WDI_SET_ADD_CIPHER_KEYS_PARAMETERS p; TLV_CONTEXT c = { 0, ver };
		if (ParseWdiSetAddCipherKeysToIhv(n - HDR, BODY(m), &c, &p) != NDIS_STATUS_SUCCESS)
			r = -1;
		else if (!p.SetCipherKey.ElementCount || p.SetCipherKey.ElementCount > (UINT32)max)
			r = -1;
		for (int group = 0; !r && group < 2; group++)		/* the pair key first */
			for (UINT32 i = 0; !r && i < p.SetCipherKey.ElementCount; i++) {
				const WDI_SET_ADD_CIPHER_KEYS_CONTAINER &a = p.SetCipherKey.pElements[i];
				const WDI_CIPHER_KEY_TYPE t = a.CipherKeyTypeInfo.KeyType;
				if ((t != WDI_CIPHER_KEY_TYPE_PAIRWISE_KEY && t != WDI_CIPHER_KEY_TYPE_GROUP_KEY) || a.CipherKeyTypeInfo.CipherAlgorithm != WDI_CIPHER_ALGO_CCMP ||
				    !a.Optional.CCMPKey_IsPresent || a.CCMPKey.ElementCount != 16) {
					r = -2;
					break;
				}
				if ((t == WDI_CIPHER_KEY_TYPE_GROUP_KEY) != (group == 1))
					continue;
				q[k].group = (UCHAR)group;
				q[k].idx = a.Optional.CipherKeyID_IsPresent ? (UCHAR)a.CipherKeyID.CipherKeyID : 0;
				RtlCopyMemory(q[k].key, a.CCMPKey.pElements, 16);
				if (a.Optional.ReceiveSequenceCount_IsPresent) {
					/* a 48 bit counter; which end comes first is not written anywhere. A real one is never near 2^40, so the
					 * reading that gives the smaller number is the right one. The radio wants the low byte first */
					const UCHAR *s = a.ReceiveSequenceCount.ReceiveSequenceCount; ULONG64 lo = 0, hi = 0;
					for (int z = 0; z < 6; z++) {
						lo |= (ULONG64)s[z] << (8 * z);
						hi = hi << 8 | s[z];
					}
					if (hi < lo)
						lo = hi;
					for (int z = 0; z < 6; z++)
						q[k].rsc[z] = (UCHAR)(lo >> (8 * z));
				}
				k++;
			}
		for (UINT32 i = 0; p.SetCipherKey.pElements && i < p.SetCipherKey.ElementCount; i++) {
			WDI_SET_ADD_CIPHER_KEYS_CONTAINER &a = p.SetCipherKey.pElements[i];
			wipe_blob(a.CCMPKey); wipe_blob(a.GCMPKey); wipe_blob(a.TKIPInfo.TKIPKey); wipe_blob(a.TKIPInfo.TKIPMIC); wipe_blob(a.BIPKey);
			wipe_blob(a.WEPKey); wipe_blob(a.IHVKey); wipe_blob(a.GCMP_256Key); wipe_blob(a.BIP_GMAC_256Key);
		}
		CleanupParsedWdiSetAddCipherKeysToIhv(&p);
	}
	RtlSecureZeroMemory(BODY(m), n - HDR);
	return r ? r : k;
}

/* ---- to Windows ---- */
static int out(NDIS_STATUS s, USHORT port, ULONG transaction, UCHAR **m)
{
	WDI_MESSAGE_HEADER h = { port, 0, NDIS_STATUS_SUCCESS, transaction, 0 };

	if (s != NDIS_STATUS_SUCCESS || !*m) {
		*m = nullptr;
		return -1;
	}
	RtlCopyMemory(*m, &h, sizeof h);
	return 0;
}
extern "C" int msg_done(USHORT id, USHORT port, ULONG transaction, ULONG ver, UCHAR **m, ULONG *n)
{
	TLV_CONTEXT c = { 0, ver }; NDIS_STATUS s = NDIS_STATUS_FAILURE;

	*m = nullptr; *n = 0;
	switch (id) {
	case WDI_INDICATION_SCAN_COMPLETE: s = GenerateWdiIndicationScanCompleteFromIhv(nullptr, HDR, &c, n, m); break;
	case WDI_INDICATION_CONNECT_COMPLETE: s = GenerateWdiIndicationConnectCompleteFromIhv(nullptr, HDR, &c, n, m); break;
	case WDI_INDICATION_DISCONNECT_COMPLETE: s = GenerateWdiIndicationDisconnectCompleteFromIhv(nullptr, HDR, &c, n, m); break;
	case WDI_INDICATION_DOT11_RESET_COMPLETE: s = GenerateWdiIndicationDot11ResetCompleteFromIhv(nullptr, HDR, &c, n, m); break;
	case WDI_INDICATION_SET_RADIO_STATE_COMPLETE: s = GenerateWdiIndicationSetRadioStateCompleteFromIhv(nullptr, HDR, &c, n, m); break;
	}
	return out(s, port, transaction, m);
}
static WDI_PHY_TYPE phy_of(int chan, int kind) { return kind == 2 ? WDI_PHY_TYPE_VHT : kind == 1 ? WDI_PHY_TYPE_HT : chan > 14 ? WDI_PHY_TYPE_OFDM : WDI_PHY_TYPE_ERP; }
extern "C" int msg_bss(const struct sta_bss *b, USHORT port, ULONG ver, UCHAR **m, ULONG *n)
{
	WDI_BSS_ENTRY_CONTAINER e; WDI_INDICATION_BSS_ENTRY_LIST_PARAMETERS l; TLV_CONTEXT c = { 0, ver }; LARGE_INTEGER t;

	*m = nullptr; *n = 0;
	RtlCopyMemory(e.BSSID.Address, b->bssid, 6);
	lend(b->probe ? e.ProbeResponseFrame : e.BeaconFrame, b->body, b->len);
	e.Optional.ProbeResponseFrame_IsPresent = b->probe != 0;
	e.Optional.BeaconFrame_IsPresent = b->probe == 0;
	e.SignalInfo.RSSI = b->rssi;
	e.SignalInfo.LinkQuality = quality(b->rssi);
	e.ChannelInfo.ChannelNumber = (UINT32)b->chan;
	e.ChannelInfo.BandId = band(b->chan);
	KeQuerySystemTimePrecise(&t);
	e.Optional.EntryAgeInfo_IsPresent = TRUE;
	e.EntryAgeInfo.HostTimeStamp = (UINT64)t.QuadPart - (UINT64)b->age_ms * 10000;
	e.EntryAgeInfo.CachedInformation = FALSE;
	l.Optional.DeviceDescriptor_IsPresent = TRUE;
	lend(l.DeviceDescriptor, &e, 1);
	NDIS_STATUS s = GenerateWdiIndicationBssEntryListFromIhv(&l, HDR, &c, n, m);
	take(l.DeviceDescriptor); take(e.ProbeResponseFrame); take(e.BeaconFrame);
	return out(s, port, WDI_TRANSACTION_ID_UNSOLICIT, m);
}
extern "C" int msg_joined(const struct sta_join *j, int cancelled, USHORT port, ULONG ver, UCHAR **m, ULONG *n)
{
	WDI_ASSOCIATION_RESULT_CONTAINER e; WDI_INDICATION_ASSOCIATION_RESULT_LIST l; TLV_CONTEXT c = { 0, ver };
	WDI_ASSOCIATION_RESULT_PARAMETERS &p = e.AssociationResultParameters; WDI_PHY_TYPE phy = phy_of(j->chan, j->kind);
	const int silent = j->status == 0xFFFF;

	*m = nullptr; *n = 0;
	RtlCopyMemory(e.BSSID.Address, j->bssid, 6);
	p.AssociationStatus = j->ok ? WDI_ASSOC_STATUS_SUCCESS : cancelled ? WDI_ASSOC_STATUS_ABORTED :
		j->step == -4 ? (silent ? WDI_ASSOC_STATUS_NO_AUTH_RESPONSE : WDI_ASSOC_STATUS_AUTH_FAILED_BY_PEER) :
		j->step == -7 ? (silent ? WDI_ASSOC_STATUS_NO_ASSOC_RESPONSE : WDI_ASSOC_STATUS_ASSOC_FAILED_BY_PEER) : WDI_ASSOC_STATUS_FAILURE;
	p.StatusCode = j->ok ? 0 : silent ? 1 : (UINT32)j->status;
	p.ReAssociation = FALSE;
	p.AuthAlgorithm = j->open ? WDI_AUTH_ALGO_80211_OPEN : WDI_AUTH_ALGO_RSNA_PSK;
	p.UnicastCipherAlgorithm = p.MulticastDataCipherAlgorithm = j->open ? WDI_CIPHER_ALGO_NONE : WDI_CIPHER_ALGO_CCMP;
	p.MulticastMgmtCipherAlgorithm = WDI_CIPHER_ALGO_NONE;
	p.FourAddressSupported = FALSE;
	p.PortAuthorized = j->ok && j->open;	/* with a password Windows does the key exchange first */
	p.WMMQoSEnabled = FALSE;
	p.DSInfo = WDI_DS_UNKNOWN;
	p.BandID = band(j->chan);
	p.IHVAssociationStatus = j->ok ? 0 : (UINT32)j->status;
	if (j->nreq) {
		e.Optional.AssociationRequestFrame_IsPresent = TRUE;
		lend(e.AssociationRequestFrame, j->req, j->nreq);
	}
	if (j->nresp) {
		e.Optional.AssociationResponseFrame_IsPresent = TRUE;
		lend(e.AssociationResponseFrame, j->resp, j->nresp);
	}
	if (j->bss.len) {
		e.Optional.BeaconProbeResponse_IsPresent = TRUE;
		lend(e.BeaconProbeResponse, j->bss.body, j->bss.len);
	}
	lend(e.ActivePhyTypeList, &phy, 1);
	lend(l.AssociationResults, &e, 1);
	NDIS_STATUS s = GenerateWdiIndicationAssociationResultFromIhv(&l, HDR, &c, n, m);
	take(l.AssociationResults); take(e.AssociationRequestFrame); take(e.AssociationResponseFrame); take(e.BeaconProbeResponse); take(e.ActivePhyTypeList);
	return out(s, port, WDI_TRANSACTION_ID_UNSOLICIT, m);
}
extern "C" int msg_link(const struct sta_join *j, const UCHAR mac[6], USHORT port, ULONG ver, UCHAR **m, ULONG *n)
{
	WDI_INDICATION_LINK_STATE_CHANGE_PARAMETERS l; WDI_LINK_INFO_CONTAINER i; TLV_CONTEXT c = { 0, ver };

	*m = nullptr; *n = 0;
	RtlCopyMemory(l.LinkStateChangeParameters.PeerMACAddress.Address, j->bssid, 6);
	l.LinkStateChangeParameters.TxLinkSpeed = l.LinkStateChangeParameters.RxLinkSpeed = j->kbps;
	l.LinkStateChangeParameters.LinkQuality = (UINT8)quality(j->rssi);
	i.LinkID = 0;
	RtlCopyMemory(i.LocalLinkMACAddress.Address, mac, 6);
	RtlCopyMemory(i.PeerLinkMACAddress.Address, j->bssid, 6);
	i.ChannelNumber = (UINT32)j->chan;
	i.BandId = band(j->chan);
	i.RSSI = j->rssi;
	i.Bandwidth = (UINT32)j->mhz;
	lend(l.LinkInfo, &i, 1);
	NDIS_STATUS s = GenerateWdiIndicationLinkStateChangeFromIhv(&l, HDR, &c, n, m);
	take(l.LinkInfo);
	return out(s, port, WDI_TRANSACTION_ID_UNSOLICIT, m);
}
extern "C" int msg_lost(const UCHAR bssid[6], int why, USHORT port, ULONG ver, UCHAR **m, ULONG *n)
{
	WDI_INDICATION_DISASSOCIATION_PARAMETERS d; TLV_CONTEXT c = { 0, ver };

	*m = nullptr; *n = 0;
	RtlCopyMemory(d.DisconnectIndicationParameters.MacAddress.Address, bssid, 6);
	d.DisconnectIndicationParameters.DisassociationWABIReason = why == LOST_BY_HOST ? WDI_ASSOC_STATUS_DISASSOCIATED_BY_HOST : why == LOST_DEAUTH ? WDI_ASSOC_STATUS_PEER_DEAUTHENTICATED :
		why == LOST_DISASSOC ? WDI_ASSOC_STATUS_PEER_DISASSOCIATED : WDI_ASSOC_STATUS_DISASSOCIATE_UNABLE_TO_MAINTAIN;
	d.Optional.NeedPeerStateCleanup_IsPresent = TRUE;
	d.NeedPeerStateCleanup = 0;
	return out(GenerateWdiIndicationDisassociationFromIhv(&d, HDR, &c, n, m), port, WDI_TRANSACTION_ID_UNSOLICIT, m);
}
extern "C" int msg_radio_state(int hard, int soft, ULONG ver, UCHAR **m, ULONG *n)
{
	WDI_INDICATION_RADIO_STATUS_PARAMETERS r; TLV_CONTEXT c = { 0, ver };

	*m = nullptr; *n = 0;
	r.RadioState.HardwareState = hard != 0;
	r.RadioState.SoftwareState = soft != 0;
	return out(GenerateWdiIndicationRadioStatusFromIhv(&r, HDR, &c, n, m), WDI_PORT_ID_ADAPTER, WDI_TRANSACTION_ID_UNSOLICIT, m);
}
extern "C" int msg_statistics(const UCHAR bssid[6], int chan, int kind, ULONG tx, ULONG rx, ULONG failed, ULONG ver, UCHAR **m, ULONG *n)
{
	WDI_MAC_STATISTICS_PARAMETERS a; WDI_PHY_STATISTICS_PARAMETERS p; WDI_GET_STATISTICS_PARAMETERS s; TLV_CONTEXT c = { 0, ver };

	*m = nullptr; *n = 0;
	RtlZeroMemory(&a, sizeof a); RtlZeroMemory(&p, sizeof p);
	RtlCopyMemory(a.MACAddress.Address, bssid, 6);
	a.TransmittedFrameCount = p.TransmittedFrameCount = tx;
	a.ReceivedFrameCount = p.ReceivedFrameCount = rx;
	p.FailedCount = failed;
	p.PhyType = phy_of(chan, kind);
	lend(s.PeerMACStatistics, &a, 1);
	lend(s.PhyStatistics, &p, 1);
	NDIS_STATUS r = GenerateWdiGetStatisticsFromIhv(&s, HDR, &c, n, m);
	take(s.PeerMACStatistics); take(s.PhyStatistics);
	return out(r, 0, 0, m);
}
extern "C" int msg_power_save(ULONG ver, UCHAR **m, ULONG *n)
{
	WDI_GET_AUTO_POWER_SAVE_RESULTS r; TLV_CONTEXT c = { 0, ver };

	*m = nullptr; *n = 0;
	RtlZeroMemory(&r.AutoPowerSaveParameters, sizeof r.AutoPowerSaveParameters);
	r.AutoPowerSaveParameters.BeaconInterval = 100;
	r.AutoPowerSaveParameters.ListenInterval = 10;
	r.AutoPowerSaveParameters.ListenIntervalInDx = 255;
	return out(GenerateWdiGetAutoPowerSaveFromIhv(&r, HDR, &c, n, m), 0, 0, m);
}
extern "C" void msg_free(UCHAR *m) { if (m) FreeGenerated(m); }
