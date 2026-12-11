#if !(\
	((defined(linux) || defined(__linux) || defined(__linux__)) && !__ANDROID__) || \
	defined(_WIN32) \
)
#include "crash.h"

void Crash_Init(const char *argv0, SDL_IOStream *log_file)
{
	(void)argv0;
	(void)log_file;
}

void Crash_Update()
{
}
#endif
