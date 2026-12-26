/* Private to the owned LRFORM presenter. One slot bit means these exact
 * 32 columns on both rows were stored in that slot, using the current
 * colors of every source index. Equality is over both full index planes,
 * never a fingerprint. The caller invalidates the interval before another
 * writer and completes all requested stores before another consultation. */
#define HUDCERT_PAIRS 16U
#define HUDCERT_GROUPS 10U
#define HUDCERT_POOL 96U

extern int hudcert_equal32(const u16 *, const u16 *, const u16 *, const u16 *, unsigned);

typedef struct HudCertGroup {
    u8 tag;                         /* zero: reference the immutable PANEL */
    u8 slots;
} HudCertGroup;

typedef struct HudCert {
    HudCertGroup groups[HUDCERT_PAIRS * HUDCERT_GROUPS];
    u16 words[HUDCERT_POOL][32];     /* two rows each of LOW then HIGH */
    u8 active[256];
    u8 indices[256];
    u16 colors[256];
    unsigned ncolors;
    unsigned allocated;
} HudCert;

static void hudcert_reset(HudCert *c)
{
    memset(c->groups, 0, sizeof(c->groups));
    memset(c->active, 0, sizeof(c->active));
    c->ncolors = 0;
    c->allocated = 0;
}

static void hudcert_colors(HudCert *c, const u16 *low, const u16 *high,
                           const u16 *palette)
{
    unsigned i, lane, index, lo, hi;
    for (i = 0; i < 8; ++i) {
        lo = low[i];
        hi = (unsigned)high[i] << 4;
        for (lane = 0; lane < 4; ++lane) {
            index = (lo & 15U) | (hi & 240U);
            if (!c->active[index]) {
                c->active[index] = 1;
                c->indices[c->ncolors++] = (u8)index;
                c->colors[index] = palette[index];
            }
            lo >>= 4;
            hi >>= 4;
        }
    }
}

static void hudcert_frame(HudCert *c, const u16 *low, const u16 *high,
                          const u16 *panel, const u16 *palette,
                          unsigned slot, u16 dirty[HUDCERT_PAIRS])
{
    unsigned i, y, group, index, equal, fresh, bit = 1U << slot;
    unsigned palette_changed = 0;
    const u16 *a, *b, *al, *ah;
    unsigned ref_stride;
    u16 *saved;
    HudCertGroup *g = c->groups;

    /* Only colors actually used by certified spans can invalidate a slot. */
    for (i = 0; i < c->ncolors; ++i) {
        index = c->indices[i];
        if (c->colors[index] != palette[index]) {
            c->colors[index] = palette[index];
            palette_changed = 1;
        }
    }
    low += 84;
    high += 84;
    for (y = 0; y < HUDCERT_PAIRS; ++y) {
        dirty[y] = 0;
        for (group = 0; group < HUDCERT_GROUPS; ++group, ++g) {
            a = low + group * 8;
            b = high + group * 8;
            fresh = !g->slots;
            equal = 0;
            /* PANEL has rows 0..31. Pair 15 includes live row 32; never
             * read that row from PANEL (nor the four padding quads). */
            if (g->tag || y != HUDCERT_PAIRS - 1U) {
                if (g->tag) {
                    al = c->words[g->tag - 1];
                    ah = al + 16;
                    ref_stride = 16;
                } else {
                    al = panel + (2*y + 1)*80 + group*8;
                    ah = al + 2560;
                    ref_stride = 160;
                }
                equal = hudcert_equal32(a, b, al, ah, ref_stride);
            }
            if (!equal) {
                g->slots = 0;
                if (!g->tag) {
                    if (c->allocated == HUDCERT_POOL) {
                        dirty[y] |= (u16)(1U << group);
                        continue;   /* no credit for an unsaved span */
                    }
                    g->tag = (u8)++c->allocated;
                }
                saved = c->words[g->tag - 1];
                memcpy(saved, a, 16); memcpy(saved + 8, a + 84, 16);
                memcpy(saved + 16, b, 16); memcpy(saved + 24, b + 84, 16);
            }
            if (!equal || fresh) {
                hudcert_colors(c, a, b, palette);
                hudcert_colors(c, a + 84, b + 84, palette);
            }
            if (palette_changed)
                g->slots = 0;
            if (!(g->slots & bit)) {
                dirty[y] |= (u16)(1U << group);
                g->slots |= (u8)bit;
            }
        }
        low += 168;
        high += 168;
    }
}
