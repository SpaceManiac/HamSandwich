#ifndef VSRAND_H
#define VSRAND_H

#include <stdint.h>

// Simple linear congruential generator with RAND_MAX=32767 as implemented by MSVC.
struct VsRand
{
	static constexpr int MAX = 32767;

	uint32_t seed;

	int operator()()
	{
		seed = seed * 214013L + 2531011L;
		return (seed >> 16) & 0x7fff;
	}

	int operator()(int max)
	{
		return operator()() % max;
	}
};

#endif
