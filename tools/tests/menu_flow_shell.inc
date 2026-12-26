// Main-TU bridge for menu-flow fixtures; owns only main.c private shell access.
GameState g_FLOW_ACTIVE;
u32 g_FLOW_TIME;
u32 g_FLOW_TICK_PRESENTS;


static
void
_flow_time(u32 usec_)
{
  g_FLOW_TIME = usec_;
  g_CLOCK_SAMPLE.tv_sec = (s32)(usec_ / 1000000U);
  g_CLOCK_SAMPLE.tv_usec = (s32)(usec_ % 1000000U);
}


static
void
_flow_present(void)
{
  _present();
  g_FLOW_TICK_PRESENTS++;
}


int
_flow_dispatch(void)
{
  if((gGame.state == g_FLOW_ACTIVE) &&
     !((gGame.state == GS_LEVEL) && LevelLoadPending()))
    return 0;

  _require(_transition_state(&g_FLOW_ACTIVE) >= 0, "menu-flow state entry");
  g_FLOW_TIME = GameTimeUsec();
  return 1;
}


void
_flow_at(u32 held_, u32 pressed_, u32 usec_)
{
  g_FLOW_TICK_PRESENTS = 0;
  _flow_time(usec_);
  g_PAD_RAW = held_;
  gGame.padButtons = held_;
  gGame.padPressed = pressed_;
  _advance_game();
  if(!gGame.quit)
    _flow_dispatch();
  if(gGame.quit)
    return;

  _present_scene();
  if(gGame.quit)
    return;
  if(gGame.state != g_FLOW_ACTIVE)
    {
      _flow_dispatch();
      return;
    }

  _flow_present();
}


// One real update without entering the newly selected owner, for finite queue checks.
void
_flow_scene_at(u32 held_, u32 pressed_, u32 usec_)
{
  g_FLOW_TICK_PRESENTS = 0;
  _flow_time(usec_);
  g_PAD_RAW = held_;
  gGame.padButtons = held_;
  gGame.padPressed = pressed_;
  _present_scene();
  if(!gGame.quit && (gGame.state == g_FLOW_ACTIVE))
    _flow_present();
}


Err
_flow_enter_state(GameState state_)
{
  gGame.state = state_;
  g_FLOW_ACTIVE = state_;
  return StateEnter();
}


void
_flow_exit_active(void)
{
  StateExitFor(g_FLOW_ACTIVE);
}


void
_flow_reset_clock(void)
{
  _reset_sim_clock();
  g_FLOW_TIME = GameTimeUsec();
}


void
_flow_clear_raw(void)
{
  g_PAD_RAW = 0;
}


int
_flow_resident(void)
{
  return g_RESIDENT_GAME;
}


int
_flow_paused(void)
{
  return g_PAUSED;
}


u32 *
_flow_countdown(void)
{
  return &g_NATIVE_COUNTDOWN_UNITS;
}
