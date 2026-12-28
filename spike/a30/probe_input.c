// probe_input.c — Miyoo A30 input probe for the G1 device session.
// Settles DESIGN.md §8 Q1-Q3 with one minute of button pressing:
//   Q1  mapping truth: D-pad hat vs buttons 11..14, L2/R2 axes 2/5 vs 4/5,
//       stick axis indices + centring (the two reference reports contradict:
//       AM2R-A30-PORT.md:70-71 vs
//       AM2R a30.c:54-55)
//   Q3  Menu path: gamepad b8 vs keyboard Escape (device.md:55-56,74-78)
// Prints joystick enumeration, then EVERY button/axis/hat change with raw
// values, plus every SDL key event and a 2 s full-state dump (stick centring).
//
// Standalone: SDL2 only, no game code. Built by spike/a30/build_a30.sh through
// the same toolchain + ELF/GLIBC gate as hotel-a30.
// Run on device from the game folder (spruce stick mode per the launcher:
// USR1 analog, AM2R.sh:29 pattern), press every button once, circle the stick,
// press Menu, read the output.
#include <SDL2/SDL.h>
#include <stdio.h>

#define MAXB 64
#define MAXA 16

int main(void) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  if (SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_TIMER) != 0) {
    fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  int n = SDL_NumJoysticks();
  printf("joysticks=%d\n", n); fflush(stdout);
  for (int i = 0; i < n; i++) {
    SDL_Joystick* j = SDL_JoystickOpen(i);
    if (!j) { printf("joy %d: open failed: %s\n", i, SDL_GetError()); continue; }
    char guid[64];
    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(j), guid, sizeof guid);
    printf("joy %d: name='%s' guid=%s buttons=%d axes=%d hats=%d\n", i,
           SDL_JoystickNameForIndex(i), guid,
           SDL_JoystickNumButtons(j), SDL_JoystickNumAxes(j), SDL_JoystickNumHats(j));
    fflush(stdout);
    SDL_JoystickClose(j);
  }
  SDL_Joystick* j = n > 0 ? SDL_JoystickOpen(0) : NULL;
  if (!j) { printf("no joystick to poll\n"); fflush(stdout); }
  SDL_JoystickEventState(SDL_IGNORE);   // same single-path rule the game uses (a30.c:472)
  printf("READY - press every button once, circle the stick, press Menu/Start/Select; Ctrl-C to stop\n"); fflush(stdout);

  static Uint8 prevB[MAXB];
  static Sint16 prevA[MAXA];
  static Uint8 prevH = 255;
  Uint32 lastDump = SDL_GetTicks();
  int run = 1;
  while (run) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP)
        printf("%s KEY scancode=%d sym=%d\n", e.type == SDL_KEYDOWN ? "DOWN" : "UP",
               (int)e.key.keysym.scancode, (int)e.key.keysym.sym);
      else if (e.type == SDL_CONTROLLERBUTTONDOWN || e.type == SDL_CONTROLLERBUTTONUP)
        printf("%s CONTROLLER-BTN button=%d (mapping layer)\n", e.type == SDL_CONTROLLERBUTTONDOWN ? "DOWN" : "UP", (int)e.cbutton.button);
      else if (e.type == SDL_CONTROLLERAXISMOTION)
        printf("CONTROLLER-AXIS axis=%d value=%d\n", (int)e.caxis.axis, (int)e.caxis.value);
      else if (e.type == SDL_QUIT) run = 0;
      if (e.type != SDL_KEYDOWN && e.type != SDL_KEYUP &&
          e.type != SDL_CONTROLLERBUTTONDOWN && e.type != SDL_CONTROLLERBUTTONUP &&
          e.type != SDL_CONTROLLERAXISMOTION && e.type != SDL_QUIT)
        printf("EVENT type=%d\n", (int)e.type);
    }
    SDL_JoystickUpdate();
    if (j) {
      int nb = SDL_JoystickNumButtons(j), na = SDL_JoystickNumAxes(j);
      if (nb > MAXB) nb = MAXB;
      if (na > MAXA) na = MAXA;
      for (int i = 0; i < nb; i++) {
        Uint8 v = SDL_JoystickGetButton(j, i);
        if (v != prevB[i]) { printf("BTN %2d %s\n", i, v ? "DOWN" : "UP"); fflush(stdout); prevB[i] = v; }
      }
      for (int i = 0; i < na; i++) {
        Sint16 v = SDL_JoystickGetAxis(j, i);
        if (v != prevA[i]) { printf("AXIS %2d %6d\n", i, (int)v); fflush(stdout); prevA[i] = v; }
      }
      if (SDL_JoystickNumHats(j) > 0) {
        Uint8 h = SDL_JoystickGetHat(j, 0);
        if (h != prevH) { printf("HAT 0 %u (bit1=U 2=R 4=D 8=L)\n", (unsigned)h); fflush(stdout); prevH = h; }
      }
      Uint32 now = SDL_GetTicks();
      if (now - lastDump >= 2000) {   // full-state dump: stick centring + everything held
        lastDump = now;
        printf("-- state:");
        for (int i = 0; i < nb; i++) if (SDL_JoystickGetButton(j, i)) printf(" b%d", i);
        for (int i = 0; i < na; i++) printf(" a%d=%d", i, (int)SDL_JoystickGetAxis(j, i));
        if (SDL_JoystickNumHats(j) > 0) printf(" hat=%u", (unsigned)SDL_JoystickGetHat(j, 0));
        printf("\n"); fflush(stdout);
      }
    }
    SDL_Delay(2);
  }
  if (j) SDL_JoystickClose(j);
  SDL_Quit();
  return 0;
}
