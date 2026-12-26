#pragma once

#include "types.h"

enum { BonusDac_BLACK, BonusDac_WHITE, BonusDac_TILESET };
enum { BonusDac_UNCHANGED, BonusDac_RAMPS, BonusDac_ALL };

typedef struct BonusDacAsset {
    u8 background_layers;
    u8 rgb6[256][3];
} BonusDacAsset;

typedef struct BonusDac {
    BonusDacAsset asset;
    u32 base, target, progress, duration, phase;
    int seed_ramps;
} BonusDac;

void bonus_dac_enter(BonusDac *dac, u16 output[256]);
void bonus_dac_arm(BonusDac *dac, u32 target, u32 duration);
/* Returns the exact writer extent. Blocking exit-tail ticks never rotate BASE. */
u32 bonus_dac_tick(BonusDac *dac, u16 output[256], int rotate, int blocking);
