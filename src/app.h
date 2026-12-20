/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Clock behaviour: docs/SPEC.md */
#ifndef APP_H
#define APP_H

void app_init(void);
void app_tick(void);             /* call every 10 ms */

#endif
