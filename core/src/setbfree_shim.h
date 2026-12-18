// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Minimal allocation helpers for the setBfree control-function registry. */
void* openstage_setbfree_midicfg_create(void);
void openstage_setbfree_midicfg_destroy(void* mcfg);

/* Deterministic replacement for libc rand() used by the vendored DSP. */
int openstage_setbfree_rand(void);

#ifdef __cplusplus
}
#endif
