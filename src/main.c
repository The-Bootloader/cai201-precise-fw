/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "hal.h"                 /* SDCC needs the interrupt prototypes in this file */
#include "voice.h"
#include "report.h"
#include "app.h"

void main(void)
{
    hal_init();
    while (!hal_tick())          /* ADC power-up time */
        ;
    app_init();
    for (;;) {
        while (!hal_tick()) {
            voice_fill();
            report_send();
        }
        app_tick();
    }
}
