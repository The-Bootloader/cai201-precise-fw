/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Status report on the serial port every 10 seconds: docs/SERIAL.md
   Only with REPORT defined (see Makefile), and only on clocks with the TM1650 display. */
#ifndef REPORT_H
#define REPORT_H

#ifdef REPORT
void report_tick(void);          /* every 10 ms */
void report_send(void);          /* as often as possible while there is nothing else to do */
#else
#define report_tick() ((void)0)
#define report_send() ((void)0)
#endif

#endif
