#pragma once

void gameinit();
void gameupdate(uint64_t);
void gamedraw(uint64_t);
void gamedispose();
void gameloop();

// NOTE(added): headless mode (--headless, see AppConfig.h) entry point, called
// from Application::MainLoop() instead of gameloop() when running without a
// visible window. Never calls gamedraw() and never uses FPS/fpscontrol.h -- it
// only pumps the debug RPC command queue (DebugRpcServer::DrainAndDispatch)
// and advances the simulation via gameupdate() when a STEP command asks it to.
void gameheadlessloop();