// Independent RGB6/state vectors for the PAL4 owner; included by target_smoke.c.
// Static fixture storage is diagnostic-only, never charged to the shipping stack.

static NativePalette g_SMOKE_RGB6_PALETTE;
static u8 g_SMOKE_RGB6_FILE[NativePalette_FILE_BYTES];

static const u32 g_SMOKE_RGB6_COLLISION_INDICES[4] =
  {
    20U,
    57U,
    47U,
    223U
  };

// Actual BLOCKS.00120/57 and BLOCKS.01647/223 RGB555 collision witnesses.
// Columns retain original index identity, including bits lost by RGB555/LOW4.
static const u16 g_SMOKE_RGB6_INITIAL[16][4] =
  {
    {0x01a0U, 0x01a0U, 0x1000U, 0x1000U},
    {0x01a0U, 0x01a0U, 0x1400U, 0x1400U},
    {0x05a0U, 0x0580U, 0x1800U, 0x1c00U},
    {0x0980U, 0x0980U, 0x1c00U, 0x2000U},
    {0x0d80U, 0x0d60U, 0x2400U, 0x2400U},
    {0x1160U, 0x1160U, 0x2800U, 0x2800U},
    {0x1560U, 0x1540U, 0x2c00U, 0x3000U},
    {0x1940U, 0x1940U, 0x3000U, 0x3400U},
    {0x1d40U, 0x1d40U, 0x3800U, 0x3800U},
    {0x2120U, 0x2120U, 0x3c00U, 0x4000U},
    {0x2520U, 0x2520U, 0x4000U, 0x4400U},
    {0x2900U, 0x2900U, 0x4400U, 0x4800U},
    {0x2d00U, 0x2d00U, 0x4c00U, 0x5000U},
    {0x30e0U, 0x30e0U, 0x5000U, 0x5400U},
    {0x34e0U, 0x34e0U, 0x5400U, 0x5800U},
    {0x38e0U, 0x38e0U, 0x5800U, 0x5c00U}
  };

static const u16 g_SMOKE_RGB6_REVERSE[32][4] =
  {
    {0x3cc0U, 0x3cc0U, 0x5c00U, 0x6000U},
    {0x3cc0U, 0x3cc0U, 0x5800U, 0x5c00U},
    {0x38c0U, 0x38c0U, 0x5800U, 0x5c00U},
    {0x38e0U, 0x38e0U, 0x5400U, 0x5800U},
    {0x34e0U, 0x34e0U, 0x5400U, 0x5800U},
    {0x34e0U, 0x34e0U, 0x5000U, 0x5400U},
    {0x30e0U, 0x30e0U, 0x4c00U, 0x5000U},
    {0x3100U, 0x30e0U, 0x4c00U, 0x5000U},
    {0x2d00U, 0x2d00U, 0x4800U, 0x4c00U},
    {0x2d00U, 0x2d00U, 0x4800U, 0x4c00U},
    {0x2900U, 0x2900U, 0x4400U, 0x4800U},
    {0x2900U, 0x2900U, 0x4000U, 0x4400U},
    {0x2520U, 0x2500U, 0x4000U, 0x4400U},
    {0x2520U, 0x2520U, 0x3c00U, 0x4000U},
    {0x2120U, 0x2120U, 0x3c00U, 0x3c00U},
    {0x2120U, 0x2120U, 0x3800U, 0x3c00U},
    {0x1d40U, 0x1d20U, 0x3400U, 0x3800U},
    {0x1d40U, 0x1d20U, 0x3400U, 0x3800U},
    {0x1d40U, 0x1d40U, 0x3000U, 0x3400U},
    {0x1940U, 0x1940U, 0x3000U, 0x3000U},
    {0x1940U, 0x1940U, 0x2c00U, 0x3000U},
    {0x1560U, 0x1540U, 0x2c00U, 0x2c00U},
    {0x1560U, 0x1540U, 0x2800U, 0x2c00U},
    {0x1160U, 0x1160U, 0x2400U, 0x2800U},
    {0x1160U, 0x1160U, 0x2400U, 0x2400U},
    {0x0d60U, 0x0d60U, 0x2000U, 0x2400U},
    {0x0d80U, 0x0d60U, 0x2000U, 0x2000U},
    {0x0980U, 0x0960U, 0x1c00U, 0x2000U},
    {0x0980U, 0x0980U, 0x1800U, 0x1c00U},
    {0x0580U, 0x0580U, 0x1800U, 0x1800U},
    {0x05a0U, 0x0580U, 0x1400U, 0x1800U},
    {0x01a0U, 0x0180U, 0x1400U, 0x1400U}
  };

static const u8 g_SMOKE_RGB6_RAMP[8][15] =
  {
    {112, 115, 114, 113, 123, 116, 117, 118, 119, 120, 121, 122, 124, 126, 125},
    {113, 112, 115, 114, 122, 123, 116, 117, 118, 119, 120, 121, 125, 124, 126},
    {114, 113, 112, 115, 121, 122, 123, 116, 117, 118, 119, 120, 126, 125, 124},
    {115, 114, 113, 112, 120, 121, 122, 123, 116, 117, 118, 119, 124, 126, 125},
    {112, 115, 114, 113, 119, 120, 121, 122, 123, 116, 117, 118, 125, 124, 126},
    {113, 112, 115, 114, 118, 119, 120, 121, 122, 123, 116, 117, 126, 125, 124},
    {114, 113, 112, 115, 117, 118, 119, 120, 121, 122, 123, 116, 124, 126, 125},
    {115, 114, 113, 112, 116, 117, 118, 119, 120, 121, 122, 123, 125, 124, 126}
  };


static
u16
_smoke_rgb6_word(const u8 *color_)
{
  return (u16)((((u32)(color_[0] / 2U) * 1024U) +
                ((u32)(color_[1] / 2U) * 32U)) + (color_[2] / 2U));
}


static
void
_smoke_rgb6_bind(u32 effect_)
{
  static const u8 HEADER[32] =
    {
      'P', 'A', 'L', '4', 0, 0, 9, 32, 0, 4, 1, 0, 2, 0, 0, 0,
      0, 0, 0, 32, 0, 0, 3, 32, 0, 0, 0, 0, 0, 0, 0, 0
    };
  u32 index;
  u8 *color;

  memcpy(g_SMOKE_RGB6_FILE, HEADER, sizeof(HEADER));
  for(index = 0; index < 768U; index++)
    {
      color = (g_SMOKE_RGB6_FILE + 32U + (index * 3U));
      color[0] = (u8)(index % 64U);
      color[1] = (u8)((index / 4U) % 64U);
      color[2] = (u8)((index * 13U) % 64U);
    }

  memset(g_SMOKE_RGB6_FILE + (32U + (20U * 3U)), 0, 3);
  memset(g_SMOKE_RGB6_FILE + (32U + (57U * 3U)), 0, 3);
  memset(g_SMOKE_RGB6_FILE + (32U + (47U * 3U)), 0, 3);
  memset(g_SMOKE_RGB6_FILE + (32U + (223U * 3U)), 0, 3);
  g_SMOKE_RGB6_FILE[(33U + (20U * 3U))] = 27;
  g_SMOKE_RGB6_FILE[(33U + (57U * 3U))] = 26;
  g_SMOKE_RGB6_FILE[(32U + (47U * 3U))] = 8;
  g_SMOKE_RGB6_FILE[(32U + (223U * 3U))] = 9;
  _require(NativePaletteBind(&g_SMOKE_RGB6_PALETTE,
                             g_SMOKE_RGB6_FILE,
                             sizeof(g_SMOKE_RGB6_FILE)) == NativePaletteStatus_OK,
           "PAL4 exact RGB6 fixture bind");
  NativePaletteEffect(&g_SMOKE_RGB6_PALETTE, effect_);
  NativePaletteCycle(&g_SMOKE_RGB6_PALETTE, 0);
}


static
void
_smoke_rgb6_pluts(const NativePalette *state_)
{
  const u16 *group;
  u32 index;
  u32 local;

  for(index = 0; index < 8U; index++)
    {
      group = NativePaletteGroup(state_, index);
      _require(group == (NativePaletteGroup(state_, 0) + (index * 32U)),
               "all eight source-index groups are adjacent stable PLUT32 owners");
      for(local = 0; local < 32U; local++)
        {
          _require(group[local] == _smoke_rgb6_word(state_->output +
                                                   (((index * 32U) + local) * 3U)),
                   "every PLUT entry follows displayed RGB6, including literal black");
        }
    }
}


// Independent weighted blend: downward deltas round UP after summation.
static
u8
_smoke_rgb6_blend(u32 destination_, u32 source_, u32 progress_, u32 duration_)
{
  u32 factor = (((256U / duration_) * progress_) % 256U);
  u32 weighted = ((destination_ * (256U - factor)) + (source_ * factor));

  if(source_ < destination_)
    weighted = (weighted + 255U);
  return (u8)(weighted / 256U);
}


static
void
_smoke_rgb6_check_frame(u32 progress_, int reverse_, const u16 *witness_)
{
  NativePalette *state = &g_SMOKE_RGB6_PALETTE;
  const u8 *main = (g_SMOKE_RGB6_FILE + 32);
  u32 component;
  u32 transformed;
  u32 index;
  u32 duration = reverse_ ? 31U : 15U;
  u8 expected;

  for(component = 0; component < NativePalette_RGB_BYTES; component++)
    {
      if((component % 3U) == 0)
        {
          transformed = (((u32)main[component] + 15U) * 2U);
          if(transformed > 63U)
            transformed = 63U;
        }
      else
        transformed = (main[component] / 2U);
      expected = reverse_ ? _smoke_rgb6_blend(transformed, main[component], progress_, duration) :
                           _smoke_rgb6_blend(main[component], transformed, progress_, duration);
      _require(state->output[component] == expected, "all768 original six-bit fade components");
    }

  for(index = 0; index < 4U; index++)
    _require(NativePaletteColor(state, g_SMOKE_RGB6_COLLISION_INDICES[index]) == witness_[index],
             "finite original RGB555-collision witness at every15/31 fade state");
  _smoke_rgb6_pluts(state);
}


static
void
_smoke_rgb6_fades(void)
{
  NativePalette *state = &g_SMOKE_RGB6_PALETTE;
  u32 progress;

  _smoke_rgb6_bind(0);
  NativePaletteBeginTnt(state);
  for(progress = 0; progress <= 15U; progress++)
    {
      NativePaletteStep(state, 0);
      _smoke_rgb6_check_frame(progress, 0, g_SMOKE_RGB6_INITIAL[progress]);
      _require(NativePaletteActive(state) == (progress < 15U), "inclusive nonblocking endpoint");
    }

  _require(state->base[(47U * 3U)] == 46U, "completed SOURCE copies into independent BASE");
  _require(state->output[(47U * 3U)] == 45U, "nonblocking terminal output is not forced exact");
  _smoke_rgb6_bind(0);
  NativePaletteBeginTnt(state);
  for(progress = 0; progress < 14U; progress++)
    NativePaletteStep(state, 0);
  _require(state->base[(47U * 3U)] == 8U, "14-PRE interruption retains original BASE");
  NativePaletteRestore(state, 31);
  for(progress = 0; progress <= 31U; progress++)
    {
      NativePaletteStep(state, 0);
      _smoke_rgb6_check_frame(progress, 1, g_SMOKE_RGB6_REVERSE[progress]);
    }

  _require(state->base[(47U * 3U)] == 8U, "reverse completion never publishes flash into BASE");
  _require(state->output[(47U * 3U)] == 10U, "reverse31 retains floor-reciprocal endpoint");
}


static
void
_smoke_rgb6_endpoints(void)
{
  NativePalette *state = &g_SMOKE_RGB6_PALETTE;
  u32 progress;

  _smoke_rgb6_bind(0);
  NativePaletteBeginTnt(state);
  for(progress = 0; progress <= 15U; progress++)
    NativePaletteStep(state, 1);
  _require((state->output[(47U * 3U)] == 46U) &&
           (NativePaletteColor(state, 223) == 0x6000U), "blocking15 uses exact SOURCE endpoint");
  _smoke_rgb6_bind(0);
  NativePaletteBeginTnt(state);
  NativePaletteRestore(state, 31);
  for(progress = 0; progress <= 31U; progress++)
    NativePaletteStep(state, 1);
  _require((state->output[(47U * 3U)] == 8U) &&
           (state->output[((57U * 3U) + 1U)] == 26U), "blocking31 exact RGB6 restoration");
  _smoke_rgb6_bind(0);
  NativePaletteBeginConstant(state, 63, 0, 31, 1, 0);
  NativePaletteStep(state, 0);
  NativePaletteStep(state, 0);
  _require(state->output[(47U * 3U)] == 8U,
           "nonblocking duration1 retains original MUL low-byte factor256 wrap");
  _require(state->base[(47U * 3U)] == 63U, "constant completion publishes SOURCE separately");
  _smoke_rgb6_bind(0);
  NativePaletteBeginConstant(state, 63, 0, 31, 1, 1);
  NativePaletteStep(state, 1);
  _require(state->output[(47U * 3U)] == 63U, "from-constant starts at SCRATCH");
  NativePaletteStep(state, 1);
  _require(state->output[(47U * 3U)] == 8U, "from-constant blocks to exact BASE");
}


static
void
_smoke_rgb6_interruption(void)
{
  NativePalette *state = &g_SMOKE_RGB6_PALETTE;
  u8 displayed[NativePalette_RGB_BYTES];
  u8 snapshot[NativePalette_RGB_BYTES];
  u32 index;
  u32 expected;

  _smoke_rgb6_bind(10);
  NativePaletteBeginTnt(state);
  NativePaletteStep(state, 0);
  NativePaletteStep(state, 0);
  memcpy(displayed, state->output, sizeof(displayed));
  NativePaletteCycle(state, 1);
  NativePaletteEnvironment(state, 0, 132, 260, 5);
  _require(memcmp(displayed, state->output, sizeof(displayed)) == 0,
           "active fade suppresses environment DAC writes without suppressing BASE animation");
  _require(memcmp(state->base + 384, g_SMOKE_RGB6_FILE + 416, 96) != 0,
           "active32-color ring really advances BASE");
  memcpy(snapshot, state->base, sizeof(snapshot));
  NativePaletteBeginTnt(state);
  for(index = 0; index < NativePalette_RGB_BYTES; index++)
    {
      if((index % 3U) == 0)
        {
          expected = (((u32)snapshot[index] + 15U) * 2U);
          if(expected > 63U)
            expected = 63U;
        }
      else
        expected = (snapshot[index] / 2U);
      _require(state->scratch[index] == expected, "repeated TNT recopies animated BASE, not OUTPUT");
    }

  _require(memcmp(state->base, snapshot, sizeof(snapshot)) == 0, "TNT never mutates BASE");
  NativePaletteRestore(state, 31);
  NativePaletteEnvironment(state, 0, 132, 260, 6);
  NativePaletteStep(state, 0);
  NativePaletteStep(state, 0);
  for(index = 0; index < NativePalette_RGB_BYTES; index++)
    _require(state->output[index] == _smoke_rgb6_blend(state->scratch[index], state->base[index], 1, 31),
             "reverse destination stays the original flash while SOURCE tracks live BASE");
  _smoke_rgb6_pluts(state);
}


static
void
_smoke_rgb6_admission(void)
{
  NativePalette *state = &g_SMOKE_RGB6_PALETTE;
  static const u32 HEADER_FIELDS[] =
    {
      0, 7, 9, 11, 13, 15, 19, 23, 27, 31
    };
  u32 index;
  u32 offset;
  u16 before;
  u8 saved;

  _smoke_rgb6_bind(0);
  before = NativePaletteColor(state, 47);
  _require(NativePaletteBind(NULL, g_SMOKE_RGB6_FILE, NativePalette_FILE_BYTES) ==
           NativePaletteStatus_ARG, "PAL4 missing context is recoverable admission failure");
  _require(NativePaletteBind(state, NULL, NativePalette_FILE_BYTES) == NativePaletteStatus_ARG,
           "PAL4 missing immutable owner rejected");
  _require(NativePaletteBind(state, g_SMOKE_RGB6_FILE, (NativePalette_FILE_BYTES - 1U)) ==
           NativePaletteStatus_FORMAT, "PAL4 truncated or surplus bytes rejected");
  for(index = 0; index < (sizeof(HEADER_FIELDS) / sizeof(HEADER_FIELDS[0])); index++)
    {
      offset = HEADER_FIELDS[index];
      saved = g_SMOKE_RGB6_FILE[offset];
      g_SMOKE_RGB6_FILE[offset] = (u8)(saved ^ 1U);
      _require(NativePaletteBind(state, g_SMOKE_RGB6_FILE, NativePalette_FILE_BYTES) ==
               NativePaletteStatus_FORMAT, "PAL4 exact header fields independently rejected");
      _require(NativePaletteColor(state, 47) == before, "failed bind preserves admitted state");
      g_SMOKE_RGB6_FILE[offset] = saved;
    }

  saved = g_SMOKE_RGB6_FILE[2335];
  g_SMOKE_RGB6_FILE[2335] = 64;
  _require(NativePaletteBind(state, g_SMOKE_RGB6_FILE, NativePalette_FILE_BYTES) ==
           NativePaletteStatus_FORMAT, "both sky palettes require true six-bit components");
  g_SMOKE_RGB6_FILE[2335] = saved;
}


static
void
_smoke_rgb6_environment(void)
{
  NativePalette *state = &g_SMOKE_RGB6_PALETTE;
  const u8 *main = (g_SMOKE_RGB6_FILE + 32);
  u32 index;
  u32 source;
  u32 phase;
  u32 mode;

  for(mode = 8; mode <= 10U; mode++)
    {
      _smoke_rgb6_bind(mode);
      NativePaletteEnvironment(state, 0, 132, 260, 7);
      for(index = 128; index < 224U; index++)
        {
          source = index;
          if((mode == 8U) && (index < 192U))
            source = (128U + (((((index - 128U) / 8U) + 7U) % 8U) * 8U) +
                      (((index - 128U) + 7U) % 8U));
          else if((mode == 9U) && (index < 160U))
            source = (128U + ((index - 102U) % 32U));
          else if((mode == 10U) || (index >= 192U) ||
                  ((mode == 9U) && (index >= 160U)))
            source = ((index / 32U) * 32U) + ((index + 7U) % 32U);
          _require(memcmp(state->base + (index * 3U), main + (source * 3U), 3) == 0,
                   "independent camera square, diagonal, and complete32-entry ring vectors");
        }
    }

  _smoke_rgb6_bind(0);
  NativePaletteCycle(state, 1);
  for(phase = 1; phase <= 16U; phase++)
    {
      NativePaletteEnvironment(state, 0, 0, 0, phase);
      for(index = 0; index < 15U; index++)
        _require(memcmp(state->base + ((112U + index) * 3U),
                        main + ((u32)g_SMOKE_RGB6_RAMP[(phase % 8U)][index] * 3U),
                        3) == 0, "all eight original4/8/3 ramp phase vectors and wrap");
      _require(memcmp(state->base + (127U * 3U), main + (127U * 3U), 3) == 0,
               "original cycle writer leaves index127 untouched");
      _require(memcmp(state->base + (192U * 3U), main + (192U * 3U), 192) == 0,
               "ordinary world cycles never rotate the obsolete192..255 approximation");
    }

  NativePaletteCycle(state, 0);
  NativePaletteEnvironment(state, 0, 0, 0, 123);
  _require(state->cycle_phase == 0, "e200 gate is independent of native tick parity");
  _smoke_rgb6_pluts(state);
}


static
void
_smoke_rgb6_sky(void)
{
  static const s32 CAMERA_Y[] =
    {
      0, 9, 10, 775, 800, 1546,
      // Synthetic legal lookup-domain boundary, NOT a reachable Original WORLD camera.
      2047
    };
  NativePalette *state = &g_SMOKE_RGB6_PALETTE;
  const u8 *sky = (g_SMOKE_RGB6_FILE + 800);
  const u8 *expected;
  u32 camera;
  u32 depth;
  u32 phase;
  u32 destination;
  u32 source;
  u32 offset;

  _smoke_rgb6_bind(2);
  for(camera = 0; camera < (sizeof(CAMERA_Y) / sizeof(CAMERA_Y[0])); camera++)
    {
      NativePaletteEnvironment(state, 1, 0, CAMERA_Y[camera], 0);
      depth = (CAMERA_Y[camera] < 10) ? 0U : (u32)(CAMERA_Y[camera] - 10);
      phase = ((depth / 2U) % 100U);
      for(destination = 156; destination < 256U; destination++)
        {
          offset = (((destination - 156U) + (100U - phase)) % 100U);
          source = ((depth / 3U) + offset);
          if(source >= 768U)
            expected = (g_SMOKE_RGB6_FILE + 32U + ((source - 768U) * 3U));
          else
            {
              if(source >= 512U)
                source = (source - 512U);
              if(source == 255U)
                source = 256U;
              else if(source == 511U)
                source = 0;
              expected = (sky + (source * 3U));
            }

          _require(memcmp(state->base + (destination * 3U), expected, 3) == 0,
                   ((CAMERA_Y[camera] > 1881) ?
                    "synthetic PAL4 lookup-domain boundary; not Original reachable camera equality" :
                    "sky writer retains full512 source entries, joined endpoints and duplicate third"));
        }
    }

  // At Y211 the first sky destination is156, sourced from sky[67].
  // 6:00da writes BASE during a fade even without a vertical command.
  NativePaletteBeginLevel(state, 1);
  for(phase = 0; phase <= 31U; phase++)
    {
      NativePaletteEnvironment(state, 0, 0, 211, phase);
      NativePaletteStep(state, 0);
    }
  _require(memcmp(state->base + 468U, sky + 201U, 3) == 0,
           "active fade admits stationary camera sky BASE");
  NativePaletteCycle(state, 1);
  NativePaletteEnvironment(state, 0, 8, 211, 32);
  for(offset = 0; offset < 300U; offset++)
    _require(state->output[468U + offset] ==
             _smoke_rgb6_blend(63, sky[201U + offset], 31, 31),
             "stationary and horizontal motion preserve terminal sky DAC");
  _require(state->cycle_phase == 1, "stationary sky does not stall independent ramps");
  NativePaletteEnvironment(state, 1, 8, 211, 33);
  _require(memcmp(state->output + 468U, sky + 201U, 300U) == 0,
           "vertical request or seed republishes all sky colors even at identical clamped Y");
  _smoke_rgb6_pluts(state);
  _require(NativePaletteBind(state, g_SMOKE_RGB6_FILE, NativePalette_FILE_BYTES) ==
           NativePaletteStatus_OK, "static-sky rebind");
  NativePaletteAnimation(state, 0);
  NativePaletteEffect(state, 2);
  _require(memcmp(state->base + (156U * 3U), sky, 3) == 0,
           "disabled animation uses original static-sky load interleave");
  _require(memcmp(state->base + (255U * 3U), sky + 3, 3) == 0,
           "static sky reverses odd raw entries into the opposite end");
  _require(memcmp(state->base + (205U * 3U), sky + (101U * 3U), 3) == 0,
           "static-sky inclusive50th iteration preserves original overlap order");
  NativePaletteEnvironment(state, 1, 0, 800, 99);
  _require(memcmp(state->base + (255U * 3U), sky + 3, 3) == 0,
           "animation-disabled runtime skips every environment writer");
  NativePaletteBeginTnt(state);
  NativePaletteStep(state, 0);
  _require(state->progress == 1, "animation gate never suppresses independently admitted fades");
}


static
void
_smoke_rgb6_water(void)
{
  static const u8 EXPECTED_175[6][3] =
    {
      {4, 8, 0},
      {2, 30, 10},
      {21, 43, 33},
      {21, 0, 15},
      {10, 0, 0},
      {4, 8, 0}
    };
  NativePalette *state = &g_SMOKE_RGB6_PALETTE;
  u32 mode;
  u32 row;
  u8 ramp_before[45];

  for(row = 0; row < 6U; row++)
    {
      mode = (row == 5U) ? 11U : (row + 3U);
      _smoke_rgb6_bind(mode);
      _require(memcmp(state->base + (175U * 3U), EXPECTED_175[row], 3) == 0,
               "water LOAD transforms source lower128, never preexisting upper128");
    }

  _smoke_rgb6_bind(11);
  NativePaletteWater(state, 1000);
  NativePaletteEnvironment(state, 0, 0, 1000, 0);
  _require((state->base[767] == 63U) && (state->output[767] == 62U) &&
           (state->gap_6177 == 62U), "mode11 DAC255 and GAP6177 are not BASE255B");
  _require(state->base[(128U * 3U) + 1U] == 7U,
           "mode11 depth0 uses255/256, not an exact full-brightness shortcut");
  NativePaletteEnvironment(state, 0, 0, 1510, 0);
  _require((state->output[767] == 0) && (state->base[(128U * 3U) + 1U] == 0),
           "mode11 depth510 is black");
  NativePaletteEnvironment(state, 0, 0, 999, 0);
  _require(state->output[767] == 0, "negative mode11 depth does not reset previous DAC writes");
  NativePaletteBeginTnt(state);
  NativePaletteEnvironment(state, 0, 0, 1000, 0);
  _require((state->output[767] == 0) && (state->gap_6177 == 62U) &&
           (state->base[767] == 63U), "active fade suppresses specialDAC255 but keeps exact gap write");
  _require(state->base[(128U * 3U) + 1U] == 7U, "active depth writer still updates BASE");
  _smoke_rgb6_bind(3);
  NativePaletteWater(state, 1000);
  memcpy(ramp_before, state->base + (240U * 3U), sizeof(ramp_before));
  NativePaletteCycle(state, 1);
  NativePaletteEnvironment(state, 0, 0, 832, 0);
  _require(memcmp(ramp_before, state->base + (240U * 3U), sizeof(ramp_before)) == 0,
           "water upper ramp is not written one pixel before cameraY+167 reaches water");
  NativePaletteEnvironment(state, 0, 0, 833, 0);
  _require((state->base[(240U * 3U)] == (114U % 64U) / 2U) &&
           (state->base[((240U * 3U) + 1U)] == (((114U / 4U) / 2U) + 8U)),
           "water upper ramp starts at exact boundary using its current phase");
  _require(state->base[((255U * 3U) + 2U)] == g_SMOKE_RGB6_FILE[(32U + (127U * 3U) + 2U)] -
           (g_SMOKE_RGB6_FILE[(32U + (127U * 3U) + 2U)] / 4U),
           "upper cycle writer leaves water index255 untouched");
}


static
u32
_smoke_rgb6_hash(const u8 *bytes_, u32 size_)
{
  u32 hash = 2166136261U;
  u32 index;

  for(index = 0; index < size_; index++)
    hash = ((hash ^ bytes_[index]) * 16777619U);
  return hash;
}


static
void
_smoke_rgb6_member(const IndexedCelMember *member_)
{
  IndexedCelLayer layer;
  IndexedCelRow row;
  IndexedCelPacket packet;
  CCB clone;
  u32 layer_index;
  u32 y;
  u32 pixel;
  u32 offset;
  u32 local;
  const u16 *plut;

  for(layer_index = 0; layer_index < member_->layer_count; layer_index++)
    {
      _require(indexed_cel_layer(member_, &layer, layer_index) == IndexedCelStatus_OK,
               "real retained tile/sprite layer view after unseen palette phases");
      plut = LevelNativePaletteGroup(layer.group);
      _require(indexed_cel_clone(&clone, &layer, plut, 0, 0) == IndexedCelStatus_OK,
               "real source-index layer clones without payload recoloring");
      _require(clone.ccb_PLUTPtr == (void *)plut, "DMA clone borrows current live PLUT32");
      offset = 0;
      for(y = 0; y < member_->height; y++)
        {
          _require(indexed_cel_row_init(&row, (layer.pdat + offset),
                                        (layer.pdat_bytes - offset),
                                        member_->width) == IndexedCelStatus_OK,
                   "real coded6 retained row remains independently decodable");
          while(row.column < row.width)
            {
              _require(indexed_cel_packet_next(&row, &packet) == IndexedCelStatus_OK,
                       "real packed source-index packet after deferred phase changes");
              if(packet.kind == IndexedCel_PACKET_EOL)
                break;
              if(packet.kind == IndexedCel_PACKET_SKIP)
                continue;
              for(pixel = 0; pixel < packet.count; pixel++)
                {
                  local = indexed_cel_packet_value(&packet, pixel);
                  _require((local < 32U) &&
                           (plut[local] == LevelNativePaletteColor(((layer.group * 32U) + local))),
                           "all real opaque coded pixels select OUTPUT by full original source index");
                }
            }

          offset = (offset + row.row_bytes);
        }
    }
}


static
void
_smoke_rgb6_tile(const NativeTerrainTile *tile_, u32 id_)
{
  const u8 *source = g_TILE_BANK.bytes + _level_u32(g_TILE_BANK.bytes + 10);
  const u8 *coverage = NULL;
  u32 word;
  u32 lane;
  u32 low;
  u32 high;
  u32 mask;
  u32 shift;
  u32 index;

  if(id_ == 0xfffeU)
    {
      _require((tile_->words == NULL) && (tile_->coverage == NULL),
               "present all-key PTB1 slot has no pixel payload");
      return;
    }

  _require(id_ < g_TILE_BANK.entry_count, "real PTB1 source slot names an existing payload");
  if(id_ < g_TILE_BANK.opaque_count)
    source += id_ * 1024U;
  else
    {
      source += (g_TILE_BANK.opaque_count * 1024U) +
                ((id_ - g_TILE_BANK.opaque_count) * 1152U);
      coverage = source + 1024U;
    }
  _require(((const u8 *)tile_->words == source) && (tile_->coverage == coverage),
           "real PTB1 tile borrows the original quartet and coverage owner");
  for(word = 0; word < 256U; word++)
    {
      high = _level_u16(source + (word * 4U));
      low = _level_u16(source + (word * 4U) + 2U);
      mask = (coverage == NULL) ? 15U : ((u32)coverage[word / 2U] >> ((word & 1U) * 4U));
      for(lane = 0; lane < 4U; lane++)
        {
          shift = lane * 4U;
          index = (((low >> shift) & 15U) | (((high >> shift) & 15U) << 4));
          if((mask & (1U << lane)) == 0U)
            _require(index == 0U, "PTB1 uncovered wire lanes remain zero after palette changes");
          else
            _require((index != 127U) &&
                     (LevelNativePaletteGroup(index / 32U)[index & 31U] ==
                      _smoke_rgb6_word(g_TILE_PALETTE.output + index * 3U)),
                     "real covered terrain index selects current RGB6-derived OUTPUT");
        }
    }
}


static
void
_smoke_rgb6_real_members(void)
{
  IndexedCelMember member;
  IndexedCelStatus status;
  NativeTerrainTile tile;
  u32 id;
  int present;
  u32 slot;

  for(slot = 0; slot < 256U; slot++)
    {
      id = _level_u16(g_TILE_BANK.bytes + 16U + (slot * 2U));
      present = native_terrain_get(&g_TILE_BANK, slot, &tile);
      _require((present != 0) == (id != 0xffffU), "real tile slot after unseen palette phases");
      if(present)
        _smoke_rgb6_tile(&tile, id);

      status = EventSpriteMember((u16)slot, &member);
      if(status != IndexedCelStatus_ABSENT)
        {
          _require(status == IndexedCelStatus_OK, "real sprite member after unseen palette phases");
          _smoke_rgb6_member(&member);
        }
    }
}


static
void
_check_deferred_palettes(void)
{
  static const u32 STEPS[] =
    {
      15, 1, 14, 31
    };
  u32 initial_hash;
  u32 pass;
  u32 step;
  u32 component;
  u32 tick = 0;

  _smoke_rgb6_admission();
  _smoke_rgb6_fades();
  _smoke_rgb6_endpoints();
  _smoke_rgb6_interruption();
  _smoke_rgb6_environment();
  _smoke_rgb6_sky();
  _smoke_rgb6_water();
  gGame.state = GS_LEVEL;
  _require(LevelEnter(0) >= 0, "native indexed deferred palette scene load");
  _require(NativePaletteActive(&g_TILE_PALETTE) && (g_TILE_PALETTE.progress == 0U),
           "real direct entry arms the black restore before deferred environment vectors");
  NativePaletteAnimation(&g_TILE_PALETTE, 1);
  initial_hash = _smoke_rgb6_hash(g_TILE_BANK.bytes, g_TILE_BANK.size);
  NativePaletteCycle(&g_TILE_PALETTE, 1);
  for(pass = 0; pass < (sizeof(STEPS) / sizeof(STEPS[0])); pass++)
    {
      for(step = 0; step < STEPS[pass]; step++)
        {
          tick++;
          NativePaletteEnvironment(&g_TILE_PALETTE, 1, 132, 260, tick);
          _level_step_exit_palette(0);
          _require(NativePaletteActive(&g_TILE_PALETTE) == (tick < 32U),
                   "deferred palette follows the real 32 nonblocking samples");
          if(tick <= 32U)
            for(component = 0; component < NativePalette_RGB_BYTES; component++)
              _require(g_TILE_PALETTE.output[component] ==
                         _smoke_rgb6_blend(0, g_TILE_PALETTE.base[component], tick - 1U, 31U),
                       "active DAC blends black toward the current environment writer");
        }

      _smoke_rgb6_real_members();
      _smoke_rgb6_pluts(&g_TILE_PALETTE);
      _require(_smoke_rgb6_hash(g_TILE_BANK.bytes, g_TILE_BANK.size) == initial_hash,
               "unseen phase changes never mutate indexed bank directory, coverage, or source values");
    }

  LevelDraw();
  _present();
  LevelExit();
  kprintf("SMOKE independent RGB6 fade/environment/deferred indexed PLUT vectors PASS\n");
}
