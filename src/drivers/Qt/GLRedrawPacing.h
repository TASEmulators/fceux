#pragma once

#include <stdint.h>

// Keep the existing 14 ms draw interval, measured from the start of the draw.
constexpr int glRedrawDelayMs(int64_t elapsedNs)
{
	return elapsedNs <= 0 ? 14 :
		elapsedNs >= 14000000 ? 0 :
		static_cast<int>((14000000 - elapsedNs + 999999) / 1000000);
}
