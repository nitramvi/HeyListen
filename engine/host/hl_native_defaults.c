/* The native units that are ON by default: those whose write-log replay (HL_REPLAY, check build) came back clean on
   Market, Kakariko and Field (integ1, 6 Dec). Runs before every unit's own constructor (priority 101) and only fills
   a switch nobody set, so HL_<UNIT>=0 / HL_MATH=0 still turn a unit off. HL_NATIVE_DEFAULTS=0 skips the whole list.
   (arc: this fork sets the list only with HL_NATIVE_DEFAULTS=1. Two units of the same batch read null in Kokiri and Kokiri was not
   among the zones replayed, so they wait for a run there. The exact libm units, hl_libm.c, stay on.)
   Left OFF on purpose: clone, scan, range, extent, palette, span, workloop, bvhq,
   fit, record, rate, jacobian, cos, sincos, seg, mask (stage 2), nodetick, cursor (814ef380), curve16, curve8, rows, runs (each slows Market from 98 to 18-60 fps alone: 6 Dec), pair (81977e78, to be retested), walk (81855ca0: null-read exceptions in Kokiri, 100 s runs, 6 Dec). */
#include <stdlib.h>
#include <string.h>

static const char *const on_by_default[] = {
    "HL_INTEGRATE", "HL_DAC0",
    "HL_B2E5_PLANES", "HL_B2E9_VIEW", "HL_B2R6_EPA", "HL_B2R4_PLANEBOX", "HL_B2P07_BIND", "HL_B2P09_FRAME",
    "HL_B2P18_FRAME", "HL_B2G18_ANGLE", "HL_B2G3_BOUNDS", "HL_B2G3C_COLLIDER", "HL_B2G7_MODEL",
    "HL_B2G12_ROT", "HL_B2G12_WRAP", "HL_B2G12_EVAL", "HL_B2G13_REBUILD", "HL_B2G1C_PROBE", "HL_B2G4_QUAT",
    "HL_B2P01_OCTANT", "HL_B2P01_BOX", "HL_B2P01_POP",
    "HL_B2P02_CLOSE", "HL_B2P02_COLS", "HL_B2P02_SIZE", "HL_B2P02_TABLE", "HL_B2P03_ANCHOR",
    "HL_B2P12_ROT", "HL_B2P16_TIMERS", "HL_B2P19_HASH", "HL_B2P20_SPLIT",
    "HL_B2R2_POWF", "HL_P06_UNIFORM",
};

__attribute__((constructor(101))) static void hl_native_defaults(void) {
    const char *k = getenv("HL_NATIVE_DEFAULTS");
    if (!k || k[0] != '1') return;
    for (size_t i = 0; i < sizeof on_by_default / sizeof *on_by_default; i++)
        if (!getenv(on_by_default[i])) _putenv_s(on_by_default[i], "1");
}
