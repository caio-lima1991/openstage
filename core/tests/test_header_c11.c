/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "openstage/stage_dsp.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

int main(void) {
    StageEngine* engine = NULL;
    StageParamId param = STAGE_PARAM_MASTER_GAIN;
    StageSlotId slot = STAGE_SLOT_PIANO;

    (void)engine;
    (void)param;
    (void)slot;

    if (STAGE_SLOT_COUNT != 3) {
        return 1;
    }
    if (STAGE_PARAM_MASTER_GAIN != 0) {
        return 2;
    }
    if (STAGE_ABI_VERSION != 1) {
        return 3;
    }
    if (STAGE_SYNTH_WAVE_PULSE != 4) {
        return 4;
    }
    if (STAGE_PARAM_COUNT != 425) {
        return 5;
    }
    return 0;
}
