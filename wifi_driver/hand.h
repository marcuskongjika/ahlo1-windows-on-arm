/* SPDX-License-Identifier: MPL-2.0 - the page UEFI leaves for the Windows driver. 32 bit words in reserved memory without cache */
#pragma once
#define HAND_BASE   0x84A00000u  /* wall tables at +0 and +0x1000, page at +0x20000, board files behind it */
#define HAND_SIZE   0x00040000u
#define HAND_PAGE   0x84A20000u
#define HAND_FILES  0x84A21000u
#define HAND_STRIDE 0x7000u
#define HAND_NFILES 4u
#define HAND_MAGIC0 0x4F4C4841u
#define HAND_MAGIC1 0x49464957u
#define HAND_EXITED 0x54495845u
enum { H_MAGIC0, H_MAGIC1, H_VERSION, H_START_LO, H_START_HI, H_DONE_LO, H_DONE_HI, H_SLAVE, H_NFILES, H_FILE, H_SUM = H_FILE + 4 * 4,
	H_USED, H_EXIT, H_EXIT_VOTES, H_EXIT_SLAVE, H_EXIT_SMR, H_EXIT_S2CR, H_EXIT_SCTLR, H_EXIT_FSR, H_EXIT_GFSR, H_EXIT_LO, H_EXIT_HI, H_WORDS };
/* per file: letter of the chip maker (0 = none), address, bytes, checksum */
