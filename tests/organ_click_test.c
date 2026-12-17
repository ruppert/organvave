/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Guilherme Ruppert (OrganVave) */
/* The click on a shared wheel (report #2, owner-confirmed on the SMK-37 and the FM-1). JAZZ B3 (preset 0), 16' and 5 1/3'
 * at 8, Leslie off, percussion off, reverb off, drive off, ATTACK and RELEASE CLICK at the knob's minimum (index 0). The
 * keys go through the real path (trk_note_on -> org_note) after the usual warm-up. C4 and C5 share one tonewheel, so C5
 * joining a sounding wheel must not step its level. The metric: the largest second difference in the 20 ms after C5 joins,
 * in absolute float units (the reference: C4 alone 0.0001, C4 and C5 in the same fragment 0.0003 at the owner's device
 * path; C5 one fragment later 0.0086, the owner's click). Cases: C4 alone, C4 with C5 in the same fragment, C4 with C5 one
 * fragment later. Since 0.19.0 the join of a key to a sounding wheel is ramped (ORG_MOD in org_fragment), so all three are
 * flat; before it, the last one was 0.0086 (the owner's click). */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "../web/emu/felucca_web.c"

static int bad;
static void check(const char *what, int ok)
{
    printf("organ click: %-84s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
}

/* returns the largest |second difference| in the 20 ms after the C5 join (c5 = its sample; C4 at sample 0 of the render) */
static double case_step(uint32_t c5, int alone)
{
    uint32_t n, k, i, pos = 0;
    static float y[44100 * 2 + 8192];
    double step = 0.0;
    web_nor_erase(); web_boot();
    org_init();
    apply_preset_to(&trk[0], 0);
    trk[0].p[P_REV] = 0;
    for (i = 0; i < 9; i++) org_set(OP_UB + i, 0);
    org_set(OP_UB + 0, 8); org_set(OP_UB + 1, 8);
    org_set(OP_ROT, 0); org_set(OP_PERC, 0); org_set(OP_DRV_GAIN, 0);
    org_set(OP_ATK_LEVEL, org_bi(OP_ATK_LEVEL, 0)); org_set(OP_REL_LEVEL, org_bi(OP_REL_LEVEL, 0));
    n = (uint32_t)(3400 * 44.1 + 0.5);
    for (k = 0; k < n; k += 128u) { uint32_t m = n - k < 128u ? n - k : 128u; web_render(m); }
    trk_note_on(&trk[0], 60, 100);
    if (!alone) {
        /* the C5 join is applied before the render of its fragment: c5 samples after C4, a fragment boundary aligns it */
        for (k = 0; k < c5; k += 128u) { uint32_t m = c5 - k < 128u ? c5 - k : 128u; web_render(m); for (i = 0; i < m; i++) y[pos++] = 0.5f * (out_l[i] + out_r[i]); }
        trk_note_on(&trk[0], 72, 100);
    }
    n = 44100u * 2u;
    for (k = 0; k < n; k += 128u) { uint32_t m = n - k < 128u ? n - k : 128u; web_render(m); for (i = 0; i < m; i++) y[pos++] = 0.5f * (out_l[i] + out_r[i]); }
    /* the window: from the join (C5's sample, or the start for C4 alone) */
    {
        uint32_t start = alone ? 2u : c5 + 2u;
        for (i = start; i < start + 900u && i < pos; i++) {
            double d2 = fabs((double)y[i] - 2.0 * y[i - 1] + y[i - 2]);
            if (d2 > step) step = d2;
        }
    }
    return step;
}

int main(void)
{
    double a = case_step(0u, 1), s = case_step(0u, 0), x = case_step(128u, 0);
    printf("organ click: second differences: C4 alone %.4f, same fragment %.4f, next fragment %.4f\n", a, s, x);
    check("C4 alone: no step", a < 0.002);
    check("C4 and C5 in the same fragment: no step", s < 0.002);
    check("C4 and C5 one fragment apart: no step (the owner's click, 0.0086 before 0.19.0)", x < 0.002);
    printf("organ click: %s\n", bad ? "FAILED" : "all ok");
    return bad ? 1 : 0;
}
