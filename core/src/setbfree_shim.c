/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Small compatibility shim for the vendored setBfree DSP sources.
 *
 * The DSP files expect the surrounding setBfree application (MIDI maps,
 * configuration parser, diagnostics and control feedback hooks). Only the
 * pieces needed by the tone generator, scanner, Leslie, reverb and preamp
 * are implemented here. No configuration files are parsed and no I/O is
 * performed from any control callback.
 */

#include "setbfree_shim.h"

#include "midi.h"
#include "midi_types.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* The C DSP sources reference this setBfree global during setup. */
double SampleRateD = 48000.0;

/*
 * Control-function names and ordering follow setBfree's src/midi.c. The
 * numeric id is the index into this table; upper/lower/pedal drawbars are
 * ids 0..26, which setDrawBars() relies on.
 */
static const char* const ccFuncNames[] = {
    "upper.drawbar16",
    "upper.drawbar513",
    "upper.drawbar8",
    "upper.drawbar4",
    "upper.drawbar223",
    "upper.drawbar2",
    "upper.drawbar135",
    "upper.drawbar113",
    "upper.drawbar1",

    "lower.drawbar16",
    "lower.drawbar513",
    "lower.drawbar8",
    "lower.drawbar4",
    "lower.drawbar223",
    "lower.drawbar2",
    "lower.drawbar135",
    "lower.drawbar113",
    "lower.drawbar1",

    "pedal.drawbar16",
    "pedal.drawbar513",
    "pedal.drawbar8",
    "pedal.drawbar4",
    "pedal.drawbar223",
    "pedal.drawbar2",
    "pedal.drawbar135",
    "pedal.drawbar113",
    "pedal.drawbar1",

    "percussion.enable",
    "percussion.decay",
    "percussion.harmonic",
    "percussion.volume",

    "vibrato.knob",
    "vibrato.routing",
    "vibrato.upper",
    "vibrato.lower",

    "swellpedal1",
    "swellpedal2",

    "rotary.speed-preset",
    "rotary.speed-toggle",
    "rotary.speed-select",

    "whirl.horn.filter.a.type",
    "whirl.horn.filter.a.hz",
    "whirl.horn.filter.a.q",
    "whirl.horn.filter.a.gain",

    "whirl.horn.filter.b.type",
    "whirl.horn.filter.b.hz",
    "whirl.horn.filter.b.q",
    "whirl.horn.filter.b.gain",

    "whirl.drum.filter.type",
    "whirl.drum.filter.hz",
    "whirl.drum.filter.q",
    "whirl.drum.filter.gain",

    "whirl.horn.brakepos",
    "whirl.drum.brakepos",

    "whirl.horn.acceleration",
    "whirl.horn.deceleration",
    "whirl.drum.acceleration",
    "whirl.drum.deceleration",

    "overdrive.enable",
    "overdrive.character",
    "overdrive.inputgain",
    "overdrive.outputgain",

    "xov.ctl_biased_fb2",
    "xov.ctl_biased_fb",
    "xov.ctl_biased_gfb",
    "xov.ctl_biased",
    "xov.ctl_sagtobias",

    "reverb.mix",

    "convolution.mix",

    NULL
};

#define OPENSTAGE_CC_FUNCTION_COUNT \
    (sizeof(ccFuncNames) / sizeof(ccFuncNames[0]) - 1u)

typedef void (*OpenstageControlFn)(void*, unsigned char);

typedef struct OpenstageMidiCfg {
    OpenstageControlFn fn[OPENSTAGE_CC_FUNCTION_COUNT];
    void* data[OPENSTAGE_CC_FUNCTION_COUNT];
    void (*hookfn)(int, const char*, unsigned char, midiCCmap*, void*);
    void* hookarg;
} OpenstageMidiCfg;

int getCCFunctionId(const char* name) {
    if (name == NULL) {
        return -1;
    }
    for (int i = 0; ccFuncNames[i] != NULL; ++i) {
        const size_t len = strlen(ccFuncNames[i]);
        if (strncmp(name, ccFuncNames[i], len) == 0) {
            return i;
        }
    }
    return -1;
}

int getCCFunctionCount(void) {
    return (int)(OPENSTAGE_CC_FUNCTION_COUNT + 1u);
}

const char* getCCFunctionName(int x) {
    if (x < 0 || x >= (int)OPENSTAGE_CC_FUNCTION_COUNT) {
        return NULL;
    }
    return ccFuncNames[x];
}

void useMIDIControlFunction(void* mcfg, const char* cfname,
                            void (*f)(void*, unsigned char), void* d) {
    if (mcfg == NULL || cfname == NULL) {
        return;
    }
    const int id = getCCFunctionId(cfname);
    if (id < 0 || id >= (int)OPENSTAGE_CC_FUNCTION_COUNT) {
        return;
    }
    OpenstageMidiCfg* m = (OpenstageMidiCfg*)mcfg;
    m->fn[id] = f;
    m->data[id] = d;
}

void callMIDIControlFunction(void* mcfg, const char* cfname, unsigned char val) {
    if (mcfg == NULL || cfname == NULL) {
        return;
    }
    const int id = getCCFunctionId(cfname);
    if (id < 0 || id >= (int)OPENSTAGE_CC_FUNCTION_COUNT) {
        return;
    }
    OpenstageMidiCfg* m = (OpenstageMidiCfg*)mcfg;
    const unsigned char clamped = val > 127 ? 127 : val;
    if (m->fn[id] != NULL) {
        m->fn[id](m->data[id], clamped);
    }
    if (m->hookfn != NULL) {
        m->hookfn(id, ccFuncNames[id], clamped, NULL, m->hookarg);
    }
}

void notifyControlChangeById(void* mcfg, int id, unsigned char val) {
    if (mcfg == NULL || id < 0 || id >= (int)OPENSTAGE_CC_FUNCTION_COUNT) {
        return;
    }
    OpenstageMidiCfg* m = (OpenstageMidiCfg*)mcfg;
    /* setBfree's notify path only calls the UI/state hook, never the DSP
     * control-function callback itself. */
    if (m->hookfn != NULL) {
        m->hookfn(id, ccFuncNames[id], val & 0x7fu, NULL, m->hookarg);
    }
}

void notifyControlChangeByName(void* mcfg, const char* cfname,
                               unsigned char val) {
    notifyControlChangeById(mcfg, getCCFunctionId(cfname), val);
}

void setControlFunctionCallback(
    void* mcfg,
    void (*fn)(int, const char*, unsigned char, midiCCmap*, void*), void* d) {
    if (mcfg == NULL) {
        return;
    }
    OpenstageMidiCfg* m = (OpenstageMidiCfg*)mcfg;
    m->hookfn = fn;
    m->hookarg = d;
}

unsigned int getCtrlFlag(void* mcfg, uint8_t channel, uint8_t param) {
    (void)mcfg;
    (void)channel;
    (void)param;
    return 0;
}

void midiPrimeControllerMapping(void* mcfg) { (void)mcfg; }

/* Configuration parser: openstage uses setBfree defaults only. */
int getConfigParameter_d(const char* par, ConfigContext* cfg, double* dp) {
    (void)par;
    (void)cfg;
    (void)dp;
    return 0;
}

int getConfigParameter_i(const char* par, ConfigContext* cfg, int* dp) {
    (void)par;
    (void)cfg;
    (void)dp;
    return 0;
}

int getConfigParameter_f(const char* par, ConfigContext* cfg, float* dp) {
    (void)par;
    (void)cfg;
    (void)dp;
    return 0;
}

int getConfigParameter_ir(const char* par, ConfigContext* cfg, int* ip,
                          int lowInc, int highInc) {
    (void)par;
    (void)cfg;
    (void)ip;
    (void)lowInc;
    (void)highInc;
    return 0;
}

int getConfigParameter_dr(const char* par, ConfigContext* cfg, double* dp,
                          double lowInc, double highInc) {
    (void)par;
    (void)cfg;
    (void)dp;
    (void)lowInc;
    (void)highInc;
    return 0;
}

int getConfigParameter_fr(const char* par, ConfigContext* cfg, float* fp,
                          float lowInc, float highInc) {
    (void)par;
    (void)cfg;
    (void)fp;
    (void)lowInc;
    (void)highInc;
    return 0;
}

const char* getConfigValue(ConfigContext* cfg) {
    return cfg != NULL ? cfg->value : NULL;
}

void showConfigfileContext(ConfigContext* cfg, const char* msg) {
    (void)cfg;
    (void)msg;
}

void configIntUnparsable(ConfigContext* cfg) { (void)cfg; }

void configIntOutOfRange(ConfigContext* cfg, int min, int max) {
    (void)cfg;
    (void)min;
    (void)max;
}

void configDoubleUnparsable(ConfigContext* cfg) { (void)cfg; }

void* openstage_setbfree_midicfg_create(void) {
    return calloc(1, sizeof(OpenstageMidiCfg));
}

void openstage_setbfree_midicfg_destroy(void* mcfg) { free(mcfg); }

static _Thread_local uint32_t openstage_rand_state = 0x9e3779b9u;

int openstage_setbfree_rand(void) {
    uint32_t x = openstage_rand_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    openstage_rand_state = x;
    return (int)(x & 0x7fffffffu);
}
