// Title-TU scene observations and waits for the menu-flow diagnostic.
#if defined(JAZZ_SMOKE_TITLE_FIXTURE)
#include "title.c"

#define MENU_FLOW_SCENE_WAIT_LIMIT 128U
#define MENU_FLOW_WAIT_USEC 500000U
#define MENU_FLOW_SCENE_STEP_USEC 14269U

extern u32 g_FLOW_TIME;
void _flow_at(u32 held_, u32 pressed_, u32 usec_);


static
void
_title_require(int condition_, const char *label_)
{
  if(condition_)
    return;
  kprintf("JAZZ SMOKE FAIL: %s\n", label_);
  for(;;)
    {
    }
}


static
void
_title_wait_fail(const char *label_)
{
  kprintf("SMOKE menu-flow scene context state=%d phase=%d page=%lu quit=%d\n",
          gGame.state,
          g_SCENE_PHASE,
          (unsigned long)g_SCENE_PAGE,
          gGame.quit);
  _title_require(0, label_);
}


int
menu_flow_scene_phase(void)
{
  return (int)g_SCENE_PHASE;
}


u32
menu_flow_scene_page(void)
{
  return g_SCENE_PAGE;
}


int
menu_flow_scene_is_hold(void)
{
  return (g_SCENE_PHASE == ScenePhase_HOLD);
}


void
menu_flow_wait_scene(void)
{
  u32 wait;

  for(wait = 0; wait < MENU_FLOW_SCENE_WAIT_LIMIT; wait++)
    {
      if(g_SCENE_PHASE == ScenePhase_HOLD)
        return;
      _flow_at(0, 0, (g_FLOW_TIME + MENU_FLOW_SCENE_STEP_USEC));
    }

  _title_wait_fail("bounded scene reveal");
}


void
menu_flow_wait_scene_exit(int quitting_)
{
  u32 wait;

  for(wait = 0; wait < MENU_FLOW_SCENE_WAIT_LIMIT; wait++)
    {
      if((gGame.state == GS_MENU) && (gGame.quit == quitting_))
        return;
      _flow_at(0, 0, (g_FLOW_TIME + MENU_FLOW_WAIT_USEC));
    }

  _title_wait_fail("bounded scene exit");
}
#else
int menu_flow_scene_phase(void);
u32 menu_flow_scene_page(void);
int menu_flow_scene_is_hold(void);
void menu_flow_wait_scene(void);
void menu_flow_wait_scene_exit(int quitting_);
#endif
