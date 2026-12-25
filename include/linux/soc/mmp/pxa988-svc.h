/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUX_SOC_MMP_PXA988_SVC_H
#define _LINUX_SOC_MMP_PXA988_SVC_H

#include <linux/types.h>

#ifdef CONFIG_MACH_PXA988_DT
/* true when the rail's floor carries the GPU at 624 MHz on this chip */
bool pxa988_gpu_full_speed(void);
#else
static inline bool pxa988_gpu_full_speed(void) { return false; }
#endif

#endif
