/* FILE0001 6:28a3/27ef: the byte multiplier is formed by division first,
 * then multiplication by step. The final ascending DAC is not exact BASE. */
#include "menu_dac.h"
#include "assert.h"
#include "string.h"

#define MENU_DAC_TAG 1U
#define MENU_DAC_RETRACE_NUM 1007U
#define MENU_DAC_RETRACE_DEN 14368000U
#define MENU_DAC_SETTLED_ASCENT (31U * 8U)

enum { Scan_CHECK, Scan_BIND, Scan_PUBLISH, Scan_RESTORE, Scan_PAINT };
#define SCAN_INVALID (~(u32)0)

/* Row and packet extents are already verified by component-page admission.
 * Packed16 data words can start at odd addresses, including the first literal. */
static u32 scan(const MenuDac *dac, const MenuDacCel *cel, int op, u8 *raster)
{
    u32 h, x, pitch, control, kind, count, words, index, at = cel->first;
    u8 *row = cel->pdat, *p;
    u16 color;
    for (h = 0; h < cel->height; ++h) {
        pitch = (((u32)row[0] << 8 | row[1]) + 2U) * 4U;
        p = row + 2;
        for (x = 0; x < cel->width && p < row + pitch; x += count) {
            control = *p++;
            kind = control >> 6;
            if (!kind) break;
            count = (control & 63U) + 1U;
            words = kind == 1U ? count : kind == 3U ? 1U : 0U;
            if (op == Scan_CHECK || op == Scan_BIND) {
                if (op == Scan_BIND && words > dac->capacity - at) return SCAN_INVALID;
                while (words--) {
                    if (p[0] != MENU_DAC_TAG) return SCAN_INVALID;
                    index = p[1];
                    if (op == Scan_BIND) {
                        dac->indices[at++] = (u8)index;
                        color = dac->colors[index];
                        p[0] = (u8)(color >> 8);
                        p[1] = (u8)color;
                    }
                    p += 2;
                }
            } else if (op == Scan_RESTORE) {
                while (words--) {
                    *p++ = MENU_DAC_TAG;
                    *p++ = dac->indices[at++];
                }
            } else if (op == Scan_PAINT) {
                if (kind == 1U) memcpy(raster + h * 320U + x, dac->indices + at, count);
                if (kind == 3U) memset(raster + h * 320U + x, dac->indices[at], count);
                at += words;
                p += words * 2U;
            } else {
                while (words--) {
                    color = dac->colors[dac->indices[at++]];
                    *p++ = (u8)(color >> 8);
                    *p++ = (u8)color;
                }
            }
        }
        row += pitch;
    }
    return at;
}

static void publish(MenuDac *dac, u32 factor)
{
    u32 i, r, g, b;
    const u8 *src = dac->rgb6;
    if (dac->factor == factor) return;
    dac->factor = factor;
    for (i = 0; i < 256U; ++i) {
        r = (*src++ * factor) >> 9;
        g = (*src++ * factor) >> 9;
        b = (*src++ * factor) >> 9;
        dac->colors[i] = (u16)((r << 10) | (g << 5) | b);
    }
    for (i = 0; i < dac->count; ++i)
        if (dac->cels[i].visible) scan(dac, &dac->cels[i], Scan_PUBLISH, 0);
}


int MenuDac_init(MenuDac *dac, const u8 *rgb6, u8 *indices, u32 capacity)
{
    u32 i;
    for (i = 0; i < MENU_DAC_RGB6_BYTES; ++i) if (rgb6[i] > 63U) return 0;
    dac->rgb6 = rgb6;
    dac->indices = indices;
    dac->capacity = capacity;
    dac->used = dac->count = 0;
    dac->running = 0;
    dac->factor = 256U;
    publish(dac, MENU_DAC_SETTLED_ASCENT);
    return 1;
}

int MenuDac_bind(MenuDac *dac, u8 *pdat, u32 width, u32 height, int visible)
{
    MenuDacCel cel;
    u32 end;
    if (!pdat || !width || width > 320U || !height || height > 200U ||
        (visible && dac->count == MENU_DAC_COMPONENTS)) return 0;
    cel.pdat = pdat;
    cel.width = width;
    cel.height = height;
    cel.visible = visible;
    cel.first = dac->used;
    end = scan(dac, &cel, visible ? Scan_BIND : Scan_CHECK, 0);
    if (end == SCAN_INVALID) return 0;
    if (visible) {
        dac->cels[dac->count++] = cel;
        dac->used = end;
    }
    return 1;
}

void MenuDac_clear_selection(MenuDac *dac)
{
    u32 i;
    for (i = 0; i < dac->count; ++i) scan(dac, &dac->cels[i], Scan_RESTORE, 0);
    dac->count = dac->used = 0;
}

int MenuDac_paint(const MenuDac *dac, u8 *raster,
                  const MenuDacPosition *positions, u32 count)
{
    u32 i, n = 0;
    if (!raster || (count && !positions)) return 0;
    for (i = 0; i < dac->count; ++i) {
        if (!dac->cels[i].visible) continue;
        if (n == count || positions[n].x > 320U - dac->cels[i].width ||
            positions[n].y > 200U - dac->cels[i].height) return 0;
        ++n;
    }
    if (n != count) return 0;
    n = 0;
    for (i = 0; i < dac->count; ++i)
        if (dac->cels[i].visible) {
            scan(dac, &dac->cels[i], Scan_PAINT,
                 raster + positions[n].y * 320U + positions[n].x);
            ++n;
        }
    return 1;
}

void MenuDac_start(MenuDac *dac, u32 usec)
{
    dac->started_at = usec;
    dac->duration = 31;
    dac->descending = 0;
    dac->running = 1;
    publish(dac, 0);
}

void MenuDac_full(MenuDac *dac)
{
    dac->running = 0;
    publish(dac, 256U);
}


void MenuDac_fade_out(MenuDac *dac, u32 usec, u32 duration)
{
    assert(duration == 15U || duration == 31U);
    dac->started_at = usec;
    dac->duration = duration;
    dac->descending = 1;
    dac->running = 1;
    publish(dac, duration == 31U ? 248U : 255U);
}

int MenuDac_update(MenuDac *dac, u32 usec)
{
    u32 elapsed, step;
    if (!dac->running) return 0;
    elapsed = usec - dac->started_at;
    /* VGA 25.175 MHz / (800 * 449) retraces; cap before the ARM32 product.
     * Only the last DAC written before this native presentation is visible. */
    step = elapsed >= 500000U ? dac->duration :
        (elapsed * MENU_DAC_RETRACE_NUM) / MENU_DAC_RETRACE_DEN;
    if (step >= dac->duration) {
        step = dac->duration;
        dac->running = 0;
    }
    if (dac->descending) step = dac->duration - step;
    publish(dac, step * (dac->duration == 31U ? 8U : 17U));
    return dac->running;
}

u16 MenuDac_color(const MenuDac *dac, u32 index)
{
    assert(index < 256U);
    return dac->colors[index];
}
