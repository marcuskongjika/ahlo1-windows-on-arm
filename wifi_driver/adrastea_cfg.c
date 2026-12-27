/* SPDX-License-Identifier: ISC */
/*
 * Numbers for WLAN_CFG on this chip family, taken over from the tables target_ce_config_wlan,
 * target_service_to_ce_map_wlan and target_shadow_reg_cfg_map of Linux ath10k/snoc.c:
 * Copyright (c) 2018 The Linux Foundation. All rights reserved.
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * Permission to use, copy, modify, and/or distribute this software for any purpose with or
 * without fee is hereby granted, provided that the above copyright notice and this permission
 * notice appear in all copies. THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL
 * WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY
 * AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR
 * CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
 * WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
 * CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
#include "ipc.h"

enum { IN = 1, OUT = 2, BOTH = 3 };
#define NO_IRQ 8

static const struct wlfw_pipe pipes[] = {
	{ 0, OUT, 32, 2048, 0 },
	{ 1, IN, 32, 2048, 0 },
	{ 2, IN, 64, 2048, 0 },
	{ 3, OUT, 32, 2048, 0 },
	{ 4, OUT, 256, 256, NO_IRQ },
	{ 5, OUT, 1024, 64, NO_IRQ },
	{ 6, BOTH, 32, 16384, 0 },
	{ 7, 4, 0, 0, NO_IRQ },
	{ 8, IN, 32, 2048, 0 },
	{ 9, IN, 32, 2048, 0 },
	{ 10, IN, 32, 2048, 0 },
	{ 11, IN, 32, 2048, 0 },
};

static const struct wlfw_svc services[] = {
	{ 0x104, OUT, 3 }, { 0x104, IN, 2 },	/* WMI data VO */
	{ 0x102, OUT, 3 }, { 0x102, IN, 2 },	/* BK */
	{ 0x101, OUT, 3 }, { 0x101, IN, 2 },	/* BE */
	{ 0x103, OUT, 3 }, { 0x103, IN, 2 },	/* VI */
	{ 0x100, OUT, 3 }, { 0x100, IN, 2 },	/* WMI control */
	{ 0x001, OUT, 0 }, { 0x001, IN, 2 },	/* HTC control */
	{ 0xfe00, OUT, 0 }, { 0xfe00, IN, 2 },	/* raw streams, not used */
	{ 0x300, OUT, 4 }, { 0x300, IN, 1 },	/* HTT */
	{ 0xfe00, OUT, 5 },
	{ 0x301, IN, 9 }, { 0x302, IN, 10 },	/* HTT receive */
	{ 0x600, IN, 11 },			/* packet log */
	{ 0, 0, 0 },
};

static const struct wlfw_shadow shadow[] = {
	{ 0, 0x3c }, { 3, 0x3c }, { 4, 0x3c }, { 5, 0x3c }, { 7, 0x3c },
	{ 1, 0x40 }, { 2, 0x40 }, { 7, 0x40 }, { 8, 0x40 }, { 9, 0x40 }, { 10, 0x40 }, { 11, 0x40 },
};

const struct wlfw_cfg wlfw_cfg_adrastea = {
	pipes, sizeof(pipes) / sizeof(pipes[0]),
	services, sizeof(services) / sizeof(services[0]),
	shadow, sizeof(shadow) / sizeof(shadow[0]),
	0
};
