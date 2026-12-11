#pragma once

struct SDL_IOStream;

// Call at program startup.
void Crash_Init(const char *argv0, SDL_IOStream *log_file);
// Call occasionally to ensure that the module map is up to date.
void Crash_Update();
