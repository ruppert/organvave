/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Guilherme Ruppert (OrganVave)
 * Ported from setBfree's tone generator (src/tonegen.c, GPL-2.0-or-later; Copyright (C) 2003-2004 Fredrik Kilander,
 * 2003-2004 Robin Gareus, 2003-2004 Ken Restivo, 2008-2015 Robin Gareus, 2010 Will Panther). */
/* ORGAN's crosstalk (0.15.0; included by eng_organ.c, after its tables). setBfree's model, in single precision, built into
 * RAM when the organ starts (org_init); the audio path only reads the table (org_contrib):
 *   - the terminal mix (applyDefaultConfiguration): a terminal's own wheel takes 1 - compartment of its signal, the
 *     compartment's pair (wheelPairs) the compartment; the transformer rows' neighbours (wheels 44..91) and the
 *     terminal strip's neighbours take their crosstalk;
 *   - the key crosstalk (applyDefaultCrosstalk, the manuals only): each bus takes the other buses' taper, the wiring
 *     crosstalk divided by the distance between the buses;
 *   - the sums per wheel and bus (compilePlayMatrix): a sum under the contribution floor is dropped, the others are
 *     raised to the minimum.
 * The input is the taper (ORG_KCX: the keys' contributions with the crosstalk off, tools/gen_organ_tables.py) and the
 * terminals' neighbours (ORG_XT_PAIR, TRE, TRW, TSE, TSW). The output has the layout of ORG_KCX: org_xt_tab, with the
 * entries of key tk at org_xt_off[tk] .. org_xt_off[tk + 1] - 1 (tk 0..63 the upper manual, 64..95 the pedals; the lower
 * manual reads the upper's entries on buses + 9). The model's count is 10687 entries (tests/organ_test.c checks the table
 * against setBfree's own, tools/setbfree_ref/tonegen_dump.txt). */
#define ORG_XT_CAP 13824u                /* the table's entries: setBfree's default model needs 10687; the worst case of the settings (the floor
                                         * off, the transformer at 0 dB, the others at their defaults) needs 13703 (0.18.0) */

/* the model's configuration: OrganVave's defaults (0.18.3). LEAKAGE (patch byte 85) sets the compartment, the wiring and the
 * terminal strip together; its default, index 26, is -49.9 dB (setBfree has -40 dB at all three: setBfree's comparisons
 * build its own table, tests/organ_test.c). The transformer off, the contribution floor -96 dB, the minimum off */
typedef struct { float comp, trans, strip, wire, floor, min; } org_xtp_t;
static const org_xtp_t ORG_XTP_DEF = {0.003199267f, 0.0f, 0.003199267f, 0.003199267f, 0.0000158f, 0.0f};   /* LEAKAGE 26 (ORG_XT_LEAK[26]) */

static uint32_t org_xt_tab[ORG_XT_CAP] __attribute__((section(".pool")));
static uint16_t org_xt_off[97] __attribute__((section(".pool")));
static float org_xt_acc[92][9] __attribute__((section(".pool")));   /* the sums of the key being built: wheel x its 9 buses */
static uint8_t org_xt_b[7];                                        /* the setting the table holds: LEAKAGE's byte (85) since 0.18.4 (org_xt_poll) */
static uint32_t org_xt_over;                                       /* entries that did not fit ORG_XT_CAP (0: all fit) */

/* compilePlayMatrix's accumulation: the gain v of wheel w on the local bus lb (0 is none) */
static void org_xt_add(uint32_t w, uint32_t lb, float v)
{
    if (w && v != 0.0f)
        org_xt_acc[w][lb] += v;
}
/* a signal v at terminal t (the wheel t's terminal), on the local bus lb: the terminal mix (applyDefaultConfiguration) */
static void org_xt_term(const org_xtp_t *p, uint32_t t, uint32_t lb, float v)
{
    org_xt_add(t, lb, v * (1.0f - p->comp));
    if (p->comp > 0.0f)
        org_xt_add(ORG_XT_PAIR[t], lb, v * p->comp);
    if (p->trans > 0.0f) {
        org_xt_add(ORG_XT_TRE[t], lb, v * p->trans);
        org_xt_add(ORG_XT_TRW[t], lb, v * p->trans);
    }
    if (p->strip > 0.0f) {
        org_xt_add(ORG_XT_TSE[t], lb, v * p->strip);
        org_xt_add(ORG_XT_TSW[t], lb, v * p->strip);
    }
}
/* the table for the configuration p; returns its entries (org_xt_over counts those that did not fit) */
static uint32_t org_xt_build(const org_xtp_t *p)
{
    /* 1 / distance (applyDefaultCrosstalk divides by the bus distance; a multiply here) */
    static const float RD[9] = {0.0f, 1.0f, 0.5f, 1.0f / 3.0f, 0.25f, 0.2f, 1.0f / 6.0f, 1.0f / 7.0f, 0.125f};
    uint32_t tk, n = 0, over = 0;
    org_xt_off[0] = 0;
    for (tk = 0; tk < 96u; tk++) {
        uint32_t base = tk < 64u ? 0u : 18u;                    /* the upper manual's buses 0..8, the pedals' 18..26 */
        uint32_t a = ORG_KCX_OFF[tk], ae = ORG_KCX_OFF[tk + 1u], j, lb, w;
        for (j = a; j < ae; j++) {                               /* the taper: the key's own signal on its buses */
            uint32_t e = ORG_KCX[j];
            org_xt_term(p, e >> 25, ((e >> 20) & 31u) - base, (float)(e & 0xFFFFFu) * (1.0f / 262144.0f));
        }
        if (base == 0u && p->wire > 0.0f)                        /* the key crosstalk: the manuals only (no model for the pedals) */
            for (lb = 0; lb < 9u; lb++)
                for (j = a; j < ae; j++) {
                    uint32_t e = ORG_KCX[j], bn = (e >> 20) & 31u, d = bn > lb ? bn - lb : lb - bn;
                    if (d == 0u)
                        continue;
                    org_xt_term(p, e >> 25, lb, (float)(e & 0xFFFFFu) * (1.0f / 262144.0f) * p->wire * RD[d]);
                }
        for (w = 1; w < 92u; w++)                                /* the key's sums: the floor, the minimum, Q18 */
            for (lb = 0; lb < 9u; lb++) {
                float v = org_xt_acc[w][lb];
                uint32_t q;
                if (v == 0.0f)
                    continue;
                org_xt_acc[w][lb] = 0.0f;
                if (v < p->floor)
                    continue;
                if (v < p->min)
                    v = p->min;
                q = (uint32_t)(v * 262144.0f + 0.5f);
                if (q > 0xFFFFFu)
                    q = 0xFFFFFu;
                if (n >= ORG_XT_CAP) {
                    over++;
                    continue;
                }
                org_xt_tab[n++] = (w << 25) | ((base + lb) << 20) | q;
            }
        org_xt_off[tk + 1u] = (uint16_t)n;
    }
    org_xt_over = over;
    return n;
}
