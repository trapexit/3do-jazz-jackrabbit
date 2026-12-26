/* Retail 3:46a7 primes black BASE and an independent RGB6 target. 3:53eb
 * rotates BASE first; 6:2b11 then writes all 768 DAC components during a fade.
 * On completion only BASE receives the exact target. The DAC keeps the last
 * interpolation until another writer updates its own range. */
#include "bonus_dac.h"
#include "palette.h"
#include "assert.h"
#include "string.h"

void bonus_dac_arm(BonusDac *dac, u32 target, u32 duration)
{
    assert(target <= BonusDac_TILESET && (duration == 31 || duration == 63));
    dac->target = target;
    dac->progress = 0;
    dac->duration = duration;
}

void bonus_dac_enter(BonusDac *dac, u16 output[256])
{
    dac->base = BonusDac_BLACK;
    dac->phase = 0;
    dac->seed_ramps = 0;
    memset(output, 0, 256 * sizeof(*output));
    bonus_dac_arm(dac, BonusDac_TILESET, 31);
}

static int ramp(u32 i)
{
    return (i >= 112 && i < 128) || i >= 192;
}

static u32 base_index(u32 i, u32 phase)
{
    u32 slot;
    if (!phase || !ramp(i)) return i;
    slot = (i & 15U) + phase;
    return (i & ~15U) + (slot > 15 ? slot - 15 : slot);
}

static u32 component(u32 from, u32 to, u32 factor)
{
    if (to >= from) return from + (((to - from) * factor) >> 8);
    return from - (((from - to) * factor) >> 8);
}

static u16 color555(u32 r, u32 g, u32 b)
{
    return (u16)(((r >> 1) << 10) | ((g >> 1) << 5) | (b >> 1));
}

u32 bonus_dac_tick(BonusDac *dac, u16 output[256], int rotate, int blocking)
{
    static const u8 constants[2][3] = {{0,0,0}, {63,63,63}};
    const u8 *from, *to;
    u32 i, factor;
    if (rotate && !blocking && dac->base == BonusDac_TILESET) {
        if (++dac->phase > 15) dac->phase = 1;
    }
    if (!dac->duration) {
        if (!rotate || blocking) return BonusDac_UNCHANGED;
        /* The first 3:3e10 partial write after a completed fade starts from
         * exact BASE, not the nearly equal RGB555 already on screen. */
        if (dac->seed_ramps) {
            for (i = 112; i < 256; ++i) {
                if (i == 128) i = 192;
                from = dac->base == BonusDac_TILESET ? dac->asset.rgb6[i] : constants[dac->base];
                output[i] = color555(from[0], from[1], from[2]);
            }
            dac->seed_ramps = 0;
        }
        PaletteRotateRamps(output, 1);
        return BonusDac_RAMPS;
    }
    /* Positive durations 31 and 63 use step factors 8 and 4. Only the
     * separate exit-tail routine 6:2a33 writes the endpoint exactly. */
    factor = (dac->duration == 31 ? 8U : 4U) * dac->progress;
    if (blocking && dac->progress == dac->duration) factor = 256;
    for (i = 0; i < 256; ++i) {
        from = (dac->base == BonusDac_TILESET) ?
            dac->asset.rgb6[base_index(i, dac->phase)] : constants[dac->base];
        to = (dac->target == BonusDac_TILESET) ? dac->asset.rgb6[i] : constants[dac->target];
        output[i] = color555(component(from[0], to[0], factor),
                             component(from[1], to[1], factor),
                             component(from[2], to[2], factor));
    }
    if (++dac->progress > dac->duration) {
        dac->base = dac->target;
        dac->duration = 0;
        dac->phase = 0;
        dac->seed_ramps = 1;
    }
    return BonusDac_ALL;
}
