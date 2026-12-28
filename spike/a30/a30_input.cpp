// a30_input.cpp — SDL gamepad -> PSP button bitmask + 0-255 stick.
//
// CONFIRMED on device (2026-12-25, spike/logs/probe_visual_pass1_soft.log,
// visible SDL UI probe probe_visual.c): the A30 pad enumerated as a virtual
// 'Xbox 360 Controller' (11 buttons / 6 axes / 1 hat). Every press was seen on
// BOTH the SDL joystick path AND the SDL keyboard path (the buttons are also
// keyboard keys), so the keyboard path must stay ignored for game input.
// Measured mapping (matches AM2R-A30-PORT.md:70-71 independently):
//   A=b1 (Space), B=b0 (LCtrl), X=b3 (LShift), Y=b2 (LAlt),
//   L1=b4 (Tab), R1=b5 (Backspace), Select=b6 (RCtrl), Start=b7 (Return),
//   Menu=b8 (Escape), D-pad = hat 0 (U=1 R=2 D=4 L=8),
//   L2 = axis 2 (0 -> 32639 when pressed), R2 = axis 5 (0 -> 32639),
//   stick = axes 0/1, -32768..32767, rest a0~2815-3071 / a1~2815-3071
//   (inside the runtime's default dead=45/rest=45), b9/b10 not mapped.
//
// Face-button assignment follows the physical A30 diamond (user-confirmed
// 2026-12-26): X is up, Y is left, A is right, B is down. Each maps onto the
// matching PSP aim direction (controls.h:80: ax = Circle - Square,
// ay = Triangle - Cross):
//   X (up) -> Triangle, Y (left) -> Square, A (right) -> Circle, B (down) -> Cross.
// Cross is also the PSP confirm/restart button; a30/controls.h swaps the pairs
// back outside active aiming so menus keep A=Cross (confirm) and B=Circle (back).
#ifdef HM_A30_SDL
#include <SDL2/SDL.h>
#include "a30_input.h"
#include "engine.h"            // before controls.h: its rt_inst.h include needs Instance (rt.h:9)
#include "controls.h"          // P_* button bits, controls.h:9
#include <cstdio>
#include <cstring>

void a30Log(const char* f, ...);   // a30_main.cpp (same extern-declare pattern as snd_psp.cpp:13)

static SDL_Joystick* joy;
static char info[256];
static bool menuPrev;

void a30InputInit() {
  menuPrev = false;
  joy = nullptr;
  // SDL_CreateWindow/SDL_OpenAudio auto-init video/audio, but the joystick
  // subsystem is NOT initialized implicitly: without this SDL_NumJoysticks()
  // returns 0 ("NO GAMEPAD OPEN (0 joystick(s))", first device run 2026-12-25).
  if (SDL_InitSubSystem(SDL_INIT_JOYSTICK) != 0)
    a30Log("input: SDL_InitSubSystem(JOYSTICK) failed: %s\n", SDL_GetError());
  int n = SDL_NumJoysticks();
  if (n > 0) joy = SDL_JoystickOpen(0);
  if (joy)
    snprintf(info, sizeof info, "pad '%s' buttons=%d axes=%d hats=%d",
             SDL_JoystickNameForIndex(0), SDL_JoystickNumButtons(joy),
             SDL_JoystickNumAxes(joy), SDL_JoystickNumHats(joy));
  else
    snprintf(info, sizeof info,
             "NO GAMEPAD OPEN (%d joystick(s)) — single-path rule keeps the keyboard out of game input; quit via Escape/SDL_QUIT only", n);
  a30Log("input: %s\n", info);
  if (joy && SDL_JoystickNumButtons(joy) < 9)
    a30Log("input: WARNING pad reports <9 buttons (expected b0..b8) — check mapping\n");
  if (joy && SDL_JoystickNumHats(joy) == 0)
    a30Log("input: WARNING pad has no hat (expected hat 0 for D-pad) — check mapping\n");
}

const char* a30InputInfo() { return info; }

// Escape (spruce's Menu key on the keyboard path, device.md:55-56) is handled
// by the event pump in a30_main.cpp for the quit path only — see the
// single-path rule in a30_input.h. It never feeds game input.

static int axisTo8(int v) {            // SDL int16 axis -> PSP stick 0-255, centre 128
  int x = (v + 32768) >> 8;            // -32768..32767 -> 0..255
  return x < 0 ? 0 : x > 255 ? 255 : x;
}

void a30InputPoll(A30Pad& p) {
  p = A30Pad();
  if (!joy) return;
  SDL_JoystickUpdate();
  auto btn = [&](int i) { return SDL_JoystickNumButtons(joy) > i && SDL_JoystickGetButton(joy, i) != 0; };
  unsigned b = 0;
  // A30 physical diamond (user-confirmed): X up, Y left, A right, B down.
  // Map each to the PSP aim direction at the same physical position.
  if (btn(3)) b |= P_TRIANGLE;   // X (b3, LShift) — up
  if (btn(2)) b |= P_SQUARE;     // Y (b2, LAlt)   — left
  if (btn(1)) b |= P_CIRCLE;     // A (b1, Space)  — right
  if (btn(0)) b |= P_CROSS;      // B (b0, LCtrl)  — down = confirm/restart (controls.h:62-64,78)
  if (btn(4)) b |= P_L;          // L1
  if (btn(5)) b |= P_R;          // R1   = attack/finish (controls.h:103-109)
  if (btn(6)) b |= P_SELECT;     // restart after death (controls.h:64,78)
  if (btn(7)) b |= P_START;      // pause (controls.h:78)
  // D-pad: hat 0 (confirmed on device 2026-12-25: U=1 R=2 D=4 L=8; the pad
  // reports 1 hat, so the a30.c:54-55 buttons 11..14 variant was not active).
  // Uint8, not SDL_Hat: the image's vendor SDL2 headers declare
  // SDL_JoystickGetHat as returning Uint8 with no SDL_Hat typedef
  // (/workspace/SDL2-2.26.1/include/SDL_joystick.h:886; AM2R a30.c:667 does
  // the same).
  if (SDL_JoystickNumHats(joy) > 0) {
    Uint8 h = SDL_JoystickGetHat(joy, 0);
    if (h & SDL_HAT_UP) b |= P_UP;
    if (h & SDL_HAT_DOWN) b |= P_DOWN;
    if (h & SDL_HAT_LEFT) b |= P_LEFT;
    if (h & SDL_HAT_RIGHT) b |= P_RIGHT;
  }
  // L2/R2 as L/R alternates (A30-PORT-PLAN.md:38): axes 2/5 confirmed on
  // device 2026-12-25 (0 at rest -> 32639 when pressed; >8000 threshold as
  // a30.c:83-85,662-663). Axes 3/4 stayed 0 in the probe.
  if (SDL_JoystickNumAxes(joy) > 5) {
    if (SDL_JoystickGetAxis(joy, 2) > 8000) b |= P_L;   // L2
    if (SDL_JoystickGetAxis(joy, 5) > 8000) b |= P_R;   // R2
  }
  // Analog stick (locked decision 8, COORDINATOR-PROMPT.md:53-55): axes 0/1,
  // confirmed on device 2026-12-25 (full range -32768..32767; rest biased
  // positive at a0~2815-3071, a1~2815-3071, well inside controls.h dead=45).
  // SDL int16 -> PSP 0-255. Deadzone/rest are the runtime's (controls.h:20,45)
  // and stay tunable via controls.txt. PSP up = Ly<128 (controls.h:46
  // atan2(-sy,sx)); inversion direction was not separately probed.
  if (SDL_JoystickNumAxes(joy) > 1) {
    p.lx = axisTo8(SDL_JoystickGetAxis(joy, 0));
    p.ly = axisTo8(SDL_JoystickGetAxis(joy, 1));
  }
  // Menu = clean quit (A30-PORT-PLAN.md:38), edge-triggered. Primary source:
  // gamepad b8 (AM2R probe); keyboard Escape is the fallback via the event
  // pump in a30_main (Q3). A stray press quits — same UX as AM2R ("Menu (b8)
  // alone quits", AM2R-A30-PORT.md:82); no confirm dialog exists in this port.
  bool menu = btn(8);
  p.quit = menu && !menuPrev;
  menuPrev = menu;
  p.buttons = b;
}
#endif  // HM_A30_SDL
