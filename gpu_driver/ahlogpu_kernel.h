/* SPDX-License-Identifier: MIT
 *
 * Between the display driver and the GPU driver. Internal device control, so only drivers can send it.
 */
#ifndef AHLOGPU_KERNEL_H
#define AHLOGPU_KERNEL_H
#define AHLOGPU_DEVICE_NAME L"\\Device\\AhloGpu"
#define IOCTL_AHLOGPU_K_VIDEO CTL_CODE(0x8613u, 0x810u, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_AHLOGPU_K_SHOW  CTL_CODE(0x8613u, 0x811u, METHOD_BUFFERED, FILE_ANY_ACCESS)

/* Physical addresses. All zero: forget them, sent before the video memory is freed */
struct ahlogpu_k_video { unsigned long long video, video_size, screen, screen_size; };
/* Copies video memory to the start of the screen and waits. STATUS_DEVICE_NOT_READY: send VIDEO first */
struct ahlogpu_k_show { unsigned long long from; unsigned int bytes, us; };
#endif
