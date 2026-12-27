/* SPDX-License-Identifier: MPL-2.0
 * Ahlo 1 Wi-Fi driver, the side towards Windows' Wi-Fi service (WiFiCx 1.2). Requests arrive at any time and wait in a ring; only the
 * driver thread looks at them. Quick ones are answered at once, the rest goes to drv.c one after the other. */
#include <ntddk.h>
#include <wdf.h>
#include <netadaptercx.h>
#include <wificx.h>
#include "msg.h"
#include "glue.h"

#define TAG 'xcwA'
#define NR 32
#define NT 8
#define HDR ((UINT)sizeof(WDI_MESSAGE_HEADER))

struct Task { bool used; USHORT done; USHORT port; ULONG64 since; WDFMEMORY mem; };	/* mem = the finished "it is done" message */
struct KeyJob { WIFIREQUEST req; WDI_MESSAGE_HEADER h; int left, bad; };
static struct {
	WDFDEVICE dev; NETADAPTER ad; ULONG ver; USHORT port;
	KSPIN_LOCK lock; WIFIREQUEST ring[NR]; ULONG head, tail; bool closed;	/* under lock */
	bool ready, gone, soft, tellSoft, inPump, linked, old; int chan, rssi, kind; UCHAR bssid[6];
	ULONG seq, cancel, cmds;
	struct sta_req q[16]; ULONG qh, qt;		/* for drv.c, driver thread only */
	Task t[NT]; KeyJob k[4];
} C;

/* ---- sending ---- */
static WDFMEMORY Pack(int bad, UCHAR *m, ULONG n)
{
	WDF_OBJECT_ATTRIBUTES a; WDFMEMORY mem = nullptr; void *p;

	if (bad || !m || !n)
		return nullptr;
	WDF_OBJECT_ATTRIBUTES_INIT(&a);
	if (NT_SUCCESS(WdfMemoryCreate(&a, NonPagedPoolNx, TAG, n, &mem, &p)))
		RtlCopyMemory(p, m, n);
	else
		mem = nullptr;
	msg_free(m);
	return mem;
}
static void Send(USHORT id, WDFMEMORY mem)
{
	if (!mem) {
		os_log("message %x could not be made\r\n", id);
		return;
	}
	if (id != WDI_INDICATION_BSS_ENTRY_LIST)
		os_log("  to Windows: %x\r\n", id);
	WifiDeviceReceiveIndication(C.dev, id, mem);
	WdfObjectDelete(mem);
}
static void Tell(USHORT id, WDFMEMORY mem)	/* things Windows did not ask for */
{
	if (GlueStopping()) {
		if (mem)
			WdfObjectDelete(mem);
	} else
		Send(id, mem);
}
static void Finish(Task *t, int result)
{
	WDI_MESSAGE_HEADER *h = (WDI_MESSAGE_HEADER *)WdfMemoryGetBuffer(t->mem, nullptr); WDFMEMORY mem = t->mem; USHORT id = t->done;

	h->Status = result == DONE_OK ? NDIS_STATUS_SUCCESS : result == DONE_CANCELLED ? NDIS_STATUS_REQUEST_ABORTED : NDIS_STATUS_FAILURE;
	t->used = false;
	t->mem = nullptr;
	Send(id, mem);
}
static void RadioState(void)
{
	UCHAR *m; ULONG n; int bad = msg_radio_state(C.ready, C.soft, C.ver, &m, &n);

	Tell(WDI_INDICATION_RADIO_STATUS, Pack(bad, m, n));
}

/* ---- answers ---- */
static void Answer(WIFIREQUEST r, const WDI_MESSAGE_HEADER *h, NTSTATUS s, UINT n)
{
	UINT in = 0, out = 0; WDI_MESSAGE_HEADER *b = (WDI_MESSAGE_HEADER *)WifiRequestGetInOutBuffer(r, &in, &out);

	if (b && out >= HDR) {
		WDI_MESSAGE_HEADER a = *h;
		a.Reserved = 0;
		a.Status = NT_SUCCESS(s) ? NDIS_STATUS_SUCCESS : s == STATUS_NOT_SUPPORTED ? NDIS_STATUS_NOT_SUPPORTED : s == STATUS_DEVICE_BUSY ? NDIS_STATUS_BUSY :
			s == STATUS_INVALID_PARAMETER ? NDIS_STATUS_INVALID_PARAMETER : NDIS_STATUS_FAILURE;
		RtlCopyMemory(b, &a, HDR);
	} else
		n = 0;
	WifiRequestComplete(r, s, n);
}
/* the oldest waiting request ends without the radio. It can be of any kind: the radio may die while keys wait */
static void Drop(int result)
{
	struct sta_req *q = &C.q[C.qt++ & (RTL_NUMBER_OF(C.q) - 1)];

	os_done(q, q->kind == RQ_SCAN || q->kind == RQ_JOIN || q->kind == RQ_KEY ? result : DONE_OK);
}
static struct sta_req *Slot(void) { return C.qh - C.qt < RTL_NUMBER_OF(C.q) ? &C.q[C.qh & (RTL_NUMBER_OF(C.q) - 1)] : nullptr; }
static NTSTATUS Fill(WIFIREQUEST r, const WDI_MESSAGE_HEADER *h, UCHAR *b, UINT out, int bad, UCHAR *m, ULONG n)
{
	if (bad)
		return STATUS_INSUFFICIENT_RESOURCES;
	if (n > out) {
		msg_free(m);
		WifiRequestSetBytesNeeded(r, n);
		WifiRequestComplete(r, STATUS_BUFFER_OVERFLOW, 0);
		return STATUS_BUFFER_OVERFLOW;
	}
	RtlCopyMemory(b, m, n);
	msg_free(m);
	Answer(r, h, STATUS_SUCCESS, n);
	return STATUS_SUCCESS;
}
static NTSTATUS Keys(WIFIREQUEST r, const WDI_MESSAGE_HEADER *h, UCHAR *b, UINT in)
{
	static struct sta_req k[4]; KeyJob *j = nullptr; int n;

	RtlZeroMemory(k, sizeof k);
	n = msg_keys(b, in, C.ver, k, 4);
	for (KeyJob &x : C.k)
		if (!x.req)
			j = &x;
	if (n <= 0 || !j || !C.ready || C.qh - C.qt + (ULONG)n > RTL_NUMBER_OF(C.q)) {
		RtlSecureZeroMemory(k, sizeof k);
		os_log("  keys: %d, ready %d\r\n", n, C.ready);
		return n == -1 || !n ? STATUS_INVALID_PARAMETER : n < 0 ? STATUS_NOT_SUPPORTED : STATUS_INVALID_DEVICE_STATE;
	}
	j->req = r; j->h = *h; j->left = n; j->bad = 0;
	for (int i = 0; i < n; i++) {
		struct sta_req *q = Slot();
		*q = k[i];
		q->kind = RQ_KEY; q->seq = ++C.seq; q->tag = j;
		C.qh++;
	}
	RtlSecureZeroMemory(k, sizeof k);
	return STATUS_PENDING;
}
/* tasks: "accepted" now, "done" when it is done */
static NTSTATUS Begin(WIFIREQUEST r, const WDI_MESSAGE_HEADER *h, USHORT id, UCHAR *b, UINT in)
{
	static struct sta_req q; Task *t = nullptr; UCHAR *m; ULONG n; int bad = 0; USHORT done;

	RtlZeroMemory(&q, sizeof q);
	switch (id) {
	case WDI_TASK_SCAN: q.kind = RQ_SCAN; done = WDI_INDICATION_SCAN_COMPLETE; bad = msg_scan(b, in, C.ver, &q); break;
	case WDI_TASK_CONNECT: q.kind = RQ_JOIN; done = WDI_INDICATION_CONNECT_COMPLETE; bad = msg_join(b, in, C.ver, &q); break;
	case WDI_TASK_DISCONNECT: q.kind = RQ_LEAVE; done = WDI_INDICATION_DISCONNECT_COMPLETE; break;
	case WDI_TASK_DOT11_RESET: q.kind = RQ_RESET; done = WDI_INDICATION_DOT11_RESET_COMPLETE; break;
	default: q.kind = RQ_RADIO; done = WDI_INDICATION_SET_RADIO_STATE_COMPLETE; bad = msg_radio(b, in, C.ver, &q); break;
	}
	if (id == WDI_TASK_SCAN || id == WDI_TASK_CONNECT)
		os_log("  bad %d names %d passive %d time %u open %d access points %d\r\n", bad, q.nname, q.passive, q.max_ms, q.open, q.nbss);
	if (bad)
		return bad == -2 ? STATUS_NOT_SUPPORTED : STATUS_INVALID_PARAMETER;
	for (Task &x : C.t)
		if (!x.used)
			t = &x;
	if (!t || !Slot())
		return STATUS_DEVICE_BUSY;
	/* everything that can fail comes before "accepted" */
	bad = msg_done(done, h->PortId, h->TransactionId, C.ver, &m, &n);
	t->mem = Pack(bad, m, n);
	if (!t->mem)
		return STATUS_INSUFFICIENT_RESOURCES;
	t->used = true; t->done = done; t->port = h->PortId; t->since = os_us();
	if (q.kind != RQ_SCAN && q.kind != RQ_JOIN)
		C.cancel = C.seq;		/* these end a scan or a login that is still going on */
	q.seq = ++C.seq; q.tag = t;
	Answer(r, h, STATUS_SUCCESS, HDR);
	if (q.kind == RQ_RADIO)
		C.soft = q.on != 0;
	if (C.ready) {
		*Slot() = q;
		C.qh++;
	} else if (q.kind == RQ_SCAN && !C.gone) {	/* the radio comes in a few seconds, see CxPump */
		*Slot() = q;
		C.qh++;
	} else {
		while (C.qh != C.qt)		/* scans that wait for the radio */
			Drop(DONE_CANCELLED);
		if (q.kind == RQ_RADIO)
			RadioState();
		Finish(t, q.kind == RQ_SCAN || q.kind == RQ_JOIN ? DONE_FAILED : DONE_OK);
	}
	return STATUS_PENDING;
}
static void One(WIFIREQUEST r)
{
	UINT in = 0, out = 0; UCHAR *b = (UCHAR *)WifiRequestGetInOutBuffer(r, &in, &out); USHORT id = WifiRequestGetMessageId(r); WDI_MESSAGE_HEADER h;
	NTSTATUS s = STATUS_NOT_SUPPORTED; UCHAR *m; ULONG n; int bad;

	if (!b || in < HDR) {
		WifiRequestComplete(r, STATUS_INVALID_PARAMETER, 0);
		return;
	}
	RtlCopyMemory(&h, b, HDR);
	if (C.cmds++ < 300 || (id != WDI_GET_STATISTICS && id != WDI_TASK_SCAN))
		os_log("%u ms Windows: %x port %x number %u, %u/%u bytes\r\n", (ULONG)(os_us() / 1000), id, h.PortId, h.TransactionId, in, out);
	switch (id) {
	case WDI_SET_ADAPTER_CONFIGURATION: case WDI_SET_FLUSH_BSS_ENTRY: case WDI_SET_CONNECTION_QUALITY: case WDI_SET_RECEIVE_PACKET_FILTER: case WDI_SET_MULTICAST_LIST:
	case WDI_SET_POWER_STATE: case WDI_SET_AUTO_POWER_SAVE: case WDI_SET_RECEIVE_COALESCING: case WDI_SET_CLEAR_RECEIVE_COALESCING:
	case WDI_SET_PRIVACY_EXEMPTION_LIST: case WDI_SET_DELETE_CIPHER_KEYS: case WDI_SET_DEFAULT_KEY_ID:
		s = STATUS_SUCCESS;		/* true for this radio in any case: all frames come up, keys go with the login, key messages go out without a key */
		break;
	case WDI_ABORT_TASK:
		C.cancel = C.seq;
		s = STATUS_SUCCESS;
		break;
	case WDI_SET_ADD_CIPHER_KEYS:
		s = Keys(r, &h, b, in);
		break;
	case WDI_TASK_SCAN: case WDI_TASK_CONNECT: case WDI_TASK_DISCONNECT: case WDI_TASK_DOT11_RESET: case WDI_TASK_SET_RADIO_STATE:
		s = Begin(r, &h, id, b, in);
		break;
	case WDI_GET_STATISTICS:
		bad = msg_statistics(C.bssid, C.chan, C.kind, drv_count.tx, drv_count.rx, drv_count.tx_fail, C.ver, &m, &n);
		s = Fill(r, &h, b, out, bad, m, n);
		if (s != STATUS_INSUFFICIENT_RESOURCES)
			return;
		break;
	case WDI_GET_AUTO_POWER_SAVE:
		bad = msg_power_save(C.ver, &m, &n);
		s = Fill(r, &h, b, out, bad, m, n);
		if (s != STATUS_INSUFFICIENT_RESOURCES)
			return;
		break;
	}
	if (s == STATUS_PENDING)
		return;
	if (!NT_SUCCESS(s))
		os_log("  refused: %x\r\n", s);
	Answer(r, &h, s, HDR);
}
void CxPump(void)
{
	if (C.inPump)
		return;
	C.inPump = true;
	for (;;) {
		KIRQL q; WIFIREQUEST r = nullptr;

		if (C.head == C.tail)		/* the usual case, without the lock: the thread looks again within a millisecond */
			break;
		KeAcquireSpinLock(&C.lock, &q);
		if (C.head != C.tail)
			r = C.ring[C.tail++ & (NR - 1)];
		KeReleaseSpinLock(&C.lock, q);
		if (r)
			One(r);
	}
	/* a scan that waits for the radio does not wait for ever */
	if (!C.ready && C.qh != C.qt) {
		struct sta_req *q = &C.q[C.qt & (RTL_NUMBER_OF(C.q) - 1)];

		if (C.gone || q->kind != RQ_SCAN || os_us() - ((Task *)q->tag)->since > 4000000)
			Drop(DONE_FAILED);
	}
	C.inPump = false;
}
void CxEnd(int final)
{
	KIRQL q;

	C.gone = true;
	CxPump();
	while (C.qh != C.qt)
		Drop(DONE_CANCELLED);
	if (!final)
		return;
	KeAcquireSpinLock(&C.lock, &q);
	C.closed = true;
	KeReleaseSpinLock(&C.lock, q);
	CxPump();
}
/* any level up to DISPATCH */
static void EvtCommand(WDFDEVICE, WIFIREQUEST r)
{
	KIRQL q; bool in = false;

	KeAcquireSpinLock(&C.lock, &q);
	if (!C.closed && C.head - C.tail < NR) {
		C.ring[C.head & (NR - 1)] = r;
		KeMemoryBarrier();
		C.head++;
		in = true;
	}
	KeReleaseSpinLock(&C.lock, q);
	if (in)
		GlueWake();
	else
		WifiRequestComplete(r, C.closed ? STATUS_DEVICE_NOT_READY : STATUS_INSUFFICIENT_RESOURCES, 0);
}

/* ---- for drv.c ---- */
int os_next(struct sta_req *q)
{
	if (C.tellSoft) {			/* switched off in Windows before the radio was there */
		C.tellSoft = false;
		if (!C.soft) {
			RtlZeroMemory(q, sizeof *q);
			q->kind = RQ_RADIO; q->seq = ++C.seq;
			return 1;
		}
	}
	if (C.qh == C.qt)
		return 0;
	*q = C.q[C.qt & (RTL_NUMBER_OF(C.q) - 1)];
	RtlSecureZeroMemory(&C.q[C.qt & (RTL_NUMBER_OF(C.q) - 1)], sizeof *q);
	C.qt++;
	return 1;
}
uint32_t os_cancelled(void) { return C.cancel; }
static void Down(void)
{
	if (C.linked)
		GlueLink(0, C.bssid, 0);
	C.linked = false;
	RtlZeroMemory(C.bssid, 6);
}
void os_done(struct sta_req *q, int result)
{
	if (!q->tag)
		return;
	if (q->kind == RQ_KEY) {
		KeyJob *j = (KeyJob *)q->tag;

		RtlSecureZeroMemory(q->key, sizeof q->key);
		j->bad |= result;
		if (!--j->left) {
			WIFIREQUEST r = j->req;

			j->req = nullptr;
			Answer(r, &j->h, j->bad ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS, HDR);
		}
		return;
	}
	if (q->kind == RQ_RADIO)
		RadioState();
	if (q->kind == RQ_RESET)		/* the core lets go of the network without a word then */
		Down();
	Finish((Task *)q->tag, result);
}
void os_bss(const struct sta_bss *b)
{
	UCHAR *m; ULONG n; int bad = msg_bss(b, C.port, C.ver, &m, &n);

	Tell(WDI_INDICATION_BSS_ENTRY_LIST, Pack(bad, m, n));
}
void os_joined(const struct sta_join *j)
{
	UCHAR *m; ULONG n; int bad;

	if (j->ok) {
		RtlCopyMemory(C.bssid, j->bssid, 6);
		C.chan = j->chan; C.rssi = j->rssi;
		C.linked = true;
		C.kind = j->kind;
		GlueLink(1, j->bssid, j->kbps);
	}
	bad = msg_joined(j, !j->ok && C.cancel >= C.seq, C.port, C.ver, &m, &n);
	Tell(WDI_INDICATION_ASSOCIATION_RESULT, Pack(bad, m, n));
	if (j->ok) {
		bad = msg_link(j, GlueMac(), C.port, C.ver, &m, &n);
		Tell(WDI_INDICATION_LINK_STATE_CHANGE, Pack(bad, m, n));
	}
}
void os_lost(const uint8_t bssid[6], int why, int reason)
{
	UCHAR *m; ULONG n; int bad;

	os_log("link down, kind %d reason %d\r\n", why, reason);
	Down();
	bad = msg_lost(bssid, why, C.port, C.ver, &m, &n);
	Tell(WDI_INDICATION_DISASSOCIATION, Pack(bad, m, n));
}
void os_ready(int on)
{
	C.ready = on != 0;
	if (on) {
		C.tellSoft = true;
		if (C.old)
			os_log("Windows did not take the list with the fast rates\r\n");
	} else
		C.gone = true;
	RadioState();
}

/* ---- set-up ---- */
static NTSTATUS EvtAdapter(WDFDEVICE, NETADAPTER_INIT *ai)
{
	NTSTATUS s;

	if (WifiAdapterInitGetType(ai) != WIFI_ADAPTER_EXTENSIBLE_STATION)
		return STATUS_NOT_SUPPORTED;
	s = GlueAdapter(ai, &C.ad);
	if (!NT_SUCCESS(s))
		return Failed("adapter", s);
	s = WifiAdapterInitialize(C.ad);
	if (!NT_SUCCESS(s))
		return Failed("wifi adapter", s);
	C.port = (USHORT)WifiAdapterGetPortId(C.ad);
	s = GlueStart(C.ad);		/* must follow in any case, Windows can hang otherwise */
	return NT_SUCCESS(s) ? s : Failed("start", s);
}
static NTSTATUS EvtDirect(WDFDEVICE, WIFIDIRECT_DEVICE_INIT *) { return STATUS_SUCCESS; }	/* no Wi-Fi Direct; Microsoft's sample does the same */

NTSTATUS CxInitConfig(PWDFDEVICE_INIT di) { return WifiDeviceInitConfig(di); }
NTSTATUS CxInitialize(WDFDEVICE dev)
{
	WIFI_DEVICE_CONFIG c; NTSTATUS s;

	RtlZeroMemory(&C, sizeof C);
	C.dev = dev; C.soft = true;
	KeInitializeSpinLock(&C.lock);
	WIFI_DEVICE_CONFIG_INIT(&c, WDI_VERSION_LATEST, EvtCommand, EvtAdapter, EvtDirect);
	s = WifiDeviceInitialize(dev, &c);
	if (!NT_SUCCESS(s))
		return Failed("wifi", s);
	C.ver = WifiDeviceGetOsWdiVersion(dev);
	if (!C.ver || C.ver > WDI_VERSION_LATEST)
		C.ver = WDI_VERSION_LATEST;
	if (C.ver < WDI_VERSION_1_0)
		C.ver = WDI_VERSION_1_0;
	return s;
}

/* only what the radio code really does today: no password or WPA2, one antenna */
static DOT11_AUTH_CIPHER_PAIR Pairs[] = { { DOT11_AUTH_ALGO_80211_OPEN, DOT11_CIPHER_ALGO_NONE }, { DOT11_AUTH_ALGO_RSNA_PSK, DOT11_CIPHER_ALGO_CCMP } };
static WDI_PHY_TYPE Phy2[] = { WDI_PHY_TYPE_HRDSSS, WDI_PHY_TYPE_ERP, WDI_PHY_TYPE_HT }, Phy5[] = { WDI_PHY_TYPE_OFDM, WDI_PHY_TYPE_HT, WDI_PHY_TYPE_VHT };
static WDI_CHANNEL_MAPPING_ENTRY Ch2[] = { { 1, 2412 }, { 2, 2417 }, { 3, 2422 }, { 4, 2427 }, { 5, 2432 }, { 6, 2437 }, { 7, 2442 }, { 8, 2447 }, { 9, 2452 }, { 10, 2457 }, { 11, 2462 } };
static WDI_CHANNEL_MAPPING_ENTRY Ch5[] = { { 36, 5180 }, { 40, 5200 }, { 44, 5220 }, { 48, 5240 }, { 149, 5745 }, { 153, 5765 }, { 157, 5785 }, { 161, 5805 }, { 165, 5825 } };
static UINT32 Width[] = { 20, 40, 80 };
static WIFI_BAND_INFO Bands[] = {
	{ WDI_BAND_ID_2400, TRUE, RTL_NUMBER_OF(Phy2), Phy2, RTL_NUMBER_OF(Ch2), Ch2, 1, Width },
	{ WDI_BAND_ID_5000, TRUE, RTL_NUMBER_OF(Phy5), Phy5, RTL_NUMBER_OF(Ch5), Ch5, 3, Width },
};
static WIFI_PHY_INFO Phys[5];
template <class T> union Padded { T c; UCHAR z[sizeof(T) + 256]; };	/* some WifiCx.sys builds read past the end of the older structures */

NTSTATUS CxCapabilities(WDFDEVICE dev)
{
	static Padded<WIFI_DEVICE_CAPABILITIES> d; static Padded<WIFI_STATION_CAPABILITIES> s; static Padded<WIFI_BAND_CAPABILITIES> b; static Padded<WIFI_PHY_CAPABILITIES> p; NTSTATUS r;
	/* in half Mbit/s: old, HT 20 and 40 MHz, VHT 80 MHz */
	static const USHORT rate[] = { 2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108, 13, 26, 39, 52, 78, 104, 117, 130, 144, 270, 300, 65, 130, 195, 260, 390, 520, 585, 650, 780, 867 }; static const struct { WDI_PHY_TYPE t; int from, to; } set[] = { { WDI_PHY_TYPE_HRDSSS, 0, 4 }, { WDI_PHY_TYPE_ERP, 0, 12 }, { WDI_PHY_TYPE_OFDM, 4, 12 }, { WDI_PHY_TYPE_HT, 12, 23 }, { WDI_PHY_TYPE_VHT, 23, 33 } };
	bool fast = true;

	WIFI_DEVICE_CAPABILITIES_INIT(&d.c);
	d.c.HardwareRadioState = FALSE;		/* like a switch on the side of a notebook: "on" follows when the radio is up */
	d.c.SoftwareRadioState = TRUE;
	RtlCopyMemory(d.c.FirmwareVersion, "Ahlo 1", 7);
	d.c.NumRxStreams = d.c.NumTxStreams = 1;
	r = WifiDeviceSetDeviceCapabilities(dev, &d.c);
	if (!NT_SUCCESS(r))
		return Failed("abilities 1", r);
	WIFI_STATION_CAPABILITIES_INIT(&s.c);
	s.c.ScanSSIDListSize = RQ_NAMES;
	s.c.DesiredSSIDListSize = 1;
	s.c.PrivacyExemptionListSize = 8;
	s.c.KeyMappingTableSize = 8;
	s.c.DefaultKeyTableSize = 4;
	s.c.NumSupportedUnicastAlgorithms = s.c.NumSupportedMulticastDataAlgorithms = RTL_NUMBER_OF(Pairs);
	s.c.UnicastAlgorithmsList = s.c.MulticastDataAlgorithmsList = Pairs;
	r = WifiDeviceSetStationCapabilities(dev, &s.c);
	if (!NT_SUCCESS(r))
		return Failed("abilities 2", r);
again:
	Bands[0].NumValidPhyTypes = fast ? 3 : 2; Bands[1].NumValidPhyTypes = fast ? 3 : 1; Bands[1].NumChannelWidths = fast ? 3 : 1;
	C.old = !fast;
	WIFI_BAND_CAPABILITIES_INIT(&b.c);
	b.c.NumBands = RTL_NUMBER_OF(Bands);
	b.c.BandInfoList = Bands;
	r = WifiDeviceSetBandCapabilities(dev, &b.c);
	if (!NT_SUCCESS(r) && fast) {
		fast = false;
		goto again;
	}
	if (!NT_SUCCESS(r))
		return Failed("abilities 3", r);
	for (int i = 0; i < 5; i++) {
		Phys[i].PhyType = set[i].t;
		Phys[i].NumberDataRateEntries = 0;
		for (int k = set[i].from; k < set[i].to; k++) {
			Phys[i].DataRateList[Phys[i].NumberDataRateEntries].DataRateFlag = WDI_DATA_RATE_TX_RATE | WDI_DATA_RATE_RX_RATE;
			Phys[i].DataRateList[Phys[i].NumberDataRateEntries++].DataRateValue = rate[k];
		}
	}
	WIFI_PHY_CAPABILITIES_INIT(&p.c);
	p.c.NumPhyTypes = fast ? 5 : 3;
	p.c.PhyInfoList = Phys;
	r = WifiDeviceSetPhyCapabilities(dev, &p.c);
	if (!NT_SUCCESS(r) && fast) {
		fast = false;
		goto again;
	}
	return NT_SUCCESS(r) ? r : Failed("abilities 4", r);
}
