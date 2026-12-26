// sim_clock.c owns elapsed-time 16ms simulation independently of presentation.

#include "sim_clock.h"

#include "assert.h"
#include "stddef.h"

#define SIM_CLOCK_MAX_PHASE (SIM_CLOCK_MAX_STEPS * SIM_CLOCK_STEP_USEC)
#define SIM_CLOCK_MAX_ELAPSED_USEC SIM_CLOCK_MAX_PHASE

void
sim_clock_reset(SimClock *clock_, u32 seconds_, u32 useconds_)
{
  assert(clock_ != NULL);
  assert(useconds_ < SIM_CLOCK_USEC_PER_SECOND);
  clock_->seconds = seconds_;
  clock_->useconds = useconds_;
  clock_->phase = 0;
}


u32
sim_clock_advance(SimClock *clock_, u32 seconds_, u32 useconds_)
{
  u32 seconds;
  u32 elapsed;
  u32 steps = 0;

  assert(clock_ != NULL);
  assert(useconds_ < SIM_CLOCK_USEC_PER_SECOND);
  assert(clock_->phase < SIM_CLOCK_STEP_USEC);
  seconds = (seconds_ - clock_->seconds);
  elapsed = (((seconds * SIM_CLOCK_USEC_PER_SECOND) + useconds_) - clock_->useconds);
  clock_->seconds = seconds_;
  clock_->useconds = useconds_;

  // Discard long stalls; never queue an unbounded catch-up burst.
  if((seconds > 1U) || (elapsed > SIM_CLOCK_MAX_ELAPSED_USEC))
    clock_->phase = SIM_CLOCK_MAX_PHASE;
  else
    clock_->phase = (clock_->phase + elapsed);

  if(clock_->phase > SIM_CLOCK_MAX_PHASE)
    clock_->phase = SIM_CLOCK_MAX_PHASE;

  while(clock_->phase >= SIM_CLOCK_STEP_USEC)
    {
      clock_->phase = (clock_->phase - SIM_CLOCK_STEP_USEC);
      ++steps;
    }

  return steps;
}
