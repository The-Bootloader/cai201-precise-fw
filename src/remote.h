/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Applies the time and settings received as light. Format: docs/LIGHT.md */
#ifndef REMOTE_H
#define REMOTE_H
#include <stdint.h>

uint8_t remote_apply(void);      /* uses light_frame; 0 = not valid, nothing changed */

#endif
