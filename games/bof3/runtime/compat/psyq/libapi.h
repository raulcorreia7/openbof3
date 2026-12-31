/* SPDX-License-Identifier: MIT */
#ifndef PSYQ_LIBAPI_H
#define PSYQ_LIBAPI_H

#include "kernel.h"

PSYQ_EXTERN_C_BEGIN

void InitCARD2(psx_long_t val);
void StartCARD2(void);
void StopCARD2(void);
void _ExitCard(void);

PSYQ_EXTERN_C_END

#endif
