// Included after the production level/pickup owners and guardian helpers.
enum
  {
    Death_EXIT_MODIFIER = 27,
    Death_UPDATE_LIMIT = 256,
    Death_RESTORE_TICKS = 31
  };


static
int
_death_place_on_exit(void)
{
  NativeActor actor;
  Rect frame;
  ProjectileRect projectile;
  ProjectileHit hit;
  int slot = _wa_find_modifier(Death_EXIT_MODIFIER);

  _require(EventReadNative((u32)slot, &actor) &&
           (actor.cell_x == 232U) && (actor.cell_y == 16U) &&
           (actor.record[9] == 1U) && (actor.record[10] == Death_EXIT_MODIFIER) &&
           EventNativeFrameRect(_native_animation(slot), actor.record[7], &frame),
           "death ordering uses the authored one-hit exit in LEVEL0.000");
  // Arm the actual source event without running status or contact yet.
  _smoke_projectile_rect(&projectile, (actor.x + frame.rect_XLeft),
                         (actor.y + frame.rect_YTop));
  hit.sound_x = ((actor.x + frame.rect_XLeft) * EVENT_QUARTER_PIXELS);
  _require(EventProjectileHit(&projectile, 1, &hit) &&
           EventReadNative((u32)slot, &actor) && (actor.record[9] == 157U) &&
           (LevelNativeCompletionPhase() == 0), "armed exit waits for native contact");
  player_relocate(((actor.x + frame.rect_XLeft) * EVENT_QUARTER_PIXELS),
                  (actor.y + frame.rect_YTop + PLAYER_BODY_HEIGHT));
  sPlayer.dx = 0;
  sPlayer.dy = 0;
  _level_reset_camera();
  return slot;
}


static
void
_death_check_projectile_precedence(void)
{
  NativeActor actor;
  HgShot shot;
  u32 generation;
  int exit_slot;
  int lives;

  _require(LevelEnter(0) >= 0, "projectile ordering production scene loads");
  _wa_prepare_stationary();
  BulletsShutdown();
  while(player_energy() > 0)
    {
      PlayerDamage(8);
      _wa_wait_native(Wa_HURT_NATIVE_TICKS);
    }
  _require(!PlayerIsDying() && (player_energy() == 0),
           "zero energy is the original final nonlethal health boundary");
  exit_slot = _death_place_on_exit();
  _require(bullets_spawn_enemy(Wa_PROJECTILE_BLASTER,
                              (FIXTOI(sPlayer.x) - PLAYER_BODY_HALF_WIDTH),
                              (FIXTOI(sPlayer.y) - HgLimit_PLAYER_BOX_HALF_PX), 1) == 1,
           "actual hostile projectile is admitted over the real exit");
  generation = LevelGeneration();
  lives = PlayerLives();
  LevelStep();
  _require((EventNativeSteps() == 1U) && (player_energy() == -8) &&
           !PlayerIsDying() && (PlayerLives() == lives),
           "post-contact projectile wounds energy but cannot retroactively run status");
  _require((LevelNativeCompletionPhase() == 1) &&
           !EventReadNative((u32)exit_slot, &actor) &&
           hg_shot_read(0, &shot) && !shot.active,
           "earlier real exit is consumed and starts convergence before the projectile wound");
  _require((gGame.state == GS_LEVEL) && (LevelGeneration() == generation),
           "entry into completion is stateful rather than immediate campaign load");
  LevelStep();
  _require(PlayerIsDying() && (player_energy() == 0) &&
           (PlayerLives() == lives) && (LevelNativeCompletionPhase() != 0),
           "following POSTcamera status latches death without cancelling consumed completion");
  LevelExit();
}


static
void
_death_check_native_life(int expected_lives_)
{
  u32 generation = LevelGeneration();
  u32 entry_tick = EventNativeTick();
  u32 terminal_tick;
  u32 phase;
  u32 length = _player_death_length();
  u32 world_tick;
  int energy = player_energy();
  int step;

  player_kill();
  player_kill();
  _require(PlayerIsDying() && (PlayerLives() == expected_lives_) &&
           (player_energy() == energy),
           "direct environmental death latches once and spends neither health nor life early");
  _smoke_request_pause(0);
  phase = g_DEATH_FRAME;
  world_tick = EventNativeTick();
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  LevelStep();
  _require((EventNativeSteps() == 0U) && (EventNativeTick() == world_tick) &&
           (g_DEATH_FRAME == phase) && (PlayerLives() == expected_lives_),
           "actual paused consumers cannot advance death animation or spend a life");
  gGame.padPressed = ControlStart;
  _advance_game();
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  for(step = 0; (step < Death_UPDATE_LIMIT) && PlayerIsDying(); step++)
    {
      LevelStep();
      _require(EventNativeSteps() == 1U,
               "each unpaused death update admits exactly one full native frame");
      _require(g_DEATH_FRAME ==
                 ((EventNativeTick() / 8U) - (entry_tick / 8U)),
               "death count advances only on the actual POSTtick divisible-by-eight gate");
      if(PlayerIsDying())
        _require((PlayerLives() == expected_lives_) && (sDieTimer == 119),
                 "incomplete death phase rewrites120 before the same status pass decrements it");
    }

  terminal_tick = (8U * ((entry_tick / 8U) + length));
  _require((step < Death_UPDATE_LIMIT) && !PlayerIsDying() &&
           (EventNativeTick() == terminal_tick) &&
           (PlayerLives() == (expected_lives_ - 1)),
           "the final animation phase writes1 then spends exactly one life at status1-to0");
  _require(player_death_phase() == (length - 1U),
           "terminal presentation retains the actually drawn last death frame");
  _require(LevelGeneration() == generation, "terminal death does not reload the resident scene");
  if(expected_lives_ == 0)
    {
      _require((PlayerLives() == -1) && !player_is_restoring() &&
               level_is_fading(), "only exhaustion below zero starts game-over fading");
      for(step = 0; (step < Death_UPDATE_LIMIT) &&
           (gGame.state == GS_LEVEL); step++)
        LevelStep();
      _require((PlayerLives() == -1) && (g_ENDING_SCORE == LevelRunScore()) &&
               (gGame.state == GS_ENDSCREEN) && (g_ENDING_STAGE == LEVEL_STAGE_CONTINUE) &&
               (strcmp(g_ENDING_PREFIX, "Jazz/continue") == 0),
               "losing the last life opens the original continue prompt");
      return;
    }

  _require(player_is_restoring() && (PlayerEnergyPct() == 100) &&
           (gGame.state == GS_LEVEL), "nonnegative remaining lives enters the31-tick restore stage");
  world_tick = EventNativeTick();
  for(step = 0; (step < Death_UPDATE_LIMIT) && player_is_restoring(); step++)
    {
      LevelStep();
      if((EventNativeTick() - world_tick) < Death_RESTORE_TICKS)
        _require(player_is_restoring(), "checkpoint restoration cannot occur before31 subsequent ticks");
    }
  _require((step < Death_UPDATE_LIMIT) && !player_is_restoring() &&
           ((EventNativeTick() - world_tick) == Death_RESTORE_TICKS) &&
           (PlayerLives() == (expected_lives_ - 1)),
           "31 subsequent frame starts restore exactly once, including the playable zero-life attempt");
  _require((sTimerFired == 0) && (sLevelDeadline > GameNativeCountdown()),
           "checkpoint restoration rearms the native countdown");
}


static
void
_check_death_precedence(void)
{
  u32 generation;
  int energy;
  int lives;

  MenuRestoreSelection(0, 2);
  player_begin_run();
  LevelResetRunScore();
  gGame.state = GS_LEVEL;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _death_check_projectile_precedence();
  player_begin_run();
  LevelResetRunScore();
  _require(LevelEnter(0) >= 0, "timeout-exit production scene loads");
  _death_place_on_exit();
  generation = LevelGeneration();
  energy = player_energy();
  sLevelDeadline = GameNativeCountdown();
  LevelStep();
  _require(PlayerIsDying() && (PlayerLives() == PLAYER_START_LIVES) &&
           (player_energy() == energy) && (LevelNativeCompletionPhase() == 0) &&
           (LevelGeneration() == generation),
           "native status timeout precedes contacts, but neither spends a life early nor fabricates negative energy");
  LevelExit();
  player_begin_run();
  for(lives = PLAYER_START_LIVES; lives >= 0; lives--)
    {
      gGame.state = GS_LEVEL;
      _require(LevelEnter(0) >= 0, "each original attempt enters a valid resident scene");
      _require(PlayerLives() == lives, "ordinary scene initialization preserves signed remaining lives");
      _death_check_native_life(lives);
      LevelExit();
      if(lives == 0)
        {
          _require(StateEnter() >= 0, "terminal death opens the selected score screen");
          StateExitFor(gGame.state);
        }
    }
  player_begin_run();
  LevelResetRunScore();
  MenuRestoreSelection(0, 1);
  gGame.state = GS_LEVEL;
  kprintf("SMOKE native pending-wound/exit/death-phase/31-restore/zero-final-life PASS\n");
}
