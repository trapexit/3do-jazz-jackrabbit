#pragma once

#include "types.h"

#define SIM_CLOCK_STEP_USEC 16000U
#define SIM_CLOCK_USEC_PER_SECOND 1000000U
#define SIM_CLOCK_MAX_STEPS 8U

// Phase is an elapsed-microsecond remainder below one 16ms simulation step.
// Timestamps are normalized system seconds and microseconds.
typedef struct SimClock
{
  u32 seconds;
  u32 useconds;
  u32 phase;
} SimClock;

// Initializes caller-owned storage and discards all pending elapsed time.
void sim_clock_reset(SimClock *clock_, u32 seconds_, u32 useconds_);
// Returns at most eight 16ms steps; excess stall time is discarded, not queued.
u32 sim_clock_advance(SimClock *clock_, u32 seconds_, u32 useconds_);
