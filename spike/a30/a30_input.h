// a30_input.h — Miyoo A30 gamepad -> runtime/controls.h interface.
//
// The runtime input layer is platform-agnostic by contract
// (upstream/hotline-psp/runtime/controls.h:1): padToInput(buttons, lx, ly, in)
// takes the PSP button bitmask (controls.h:9) plus a 0-255 stick centred on
// 128 (controls.h:42,45) and produces the game's Input (engine.h:23). This
// module only turns one SDL joystick into those three values.
//
// Single-path rule (DESIGN.md §3.5): the A30 reports pad buttons through two
// independent paths — spruce's kernel keymap (A=Space, B=LCtrl, ... Menu=Escape,
// A30 device notes (device.md:53-57) and the joystickinput virtual
// pad. Reading both double-fires every press (device.md:102-109). The game
// therefore polls ONLY the joystick (SDL_JoystickEventState(SDL_IGNORE), set by
// a30_main, AM2R a30.c:472 pattern) and
// never reads SDL key events into game input. Escape is the single exception
// and only for the quit path (handled in a30_main.cpp). Device probe
// 2026-12-25: Menu fires BOTH gamepad b8 and keyboard Escape, so either path
// quits cleanly; b8 is the primary one (a30_input.cpp).
//
// Only compiled/used with HM_A30_SDL defined (the bench binary has no SDL).
#pragma once

struct A30Pad {
  unsigned buttons = 0;   // PSP bitmask, controls.h:9
  int lx = 128, ly = 128; // stick 0-255, centre 128
  bool quit = false;      // Menu pressed this poll (edge-triggered)
};

void a30InputInit();            // open joystick 0, log what was found
void a30InputPoll(A30Pad& p);   // refresh p from the pad (call once per step)
const char* a30InputInfo();     // one-line description for the log
