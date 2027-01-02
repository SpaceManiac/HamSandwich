#ifndef VSRAND_H
#define VSRAND_H

#include <stdint.h>

// Simple linear congruential generator with RAND_MAX=32767 as implemented by MSVC.
template<uint32_t A = 214013L, uint32_t B = 2531011L>
struct VsRand
{
	static constexpr int MAX = 32767;

	uint32_t seed;

	int operator()()
	{
		seed = seed * A + B;
		return (seed >> 16) & 0x7fff;
	}

	int operator()(int max)
	{
		return operator()() % max;
	}
};

#endif
