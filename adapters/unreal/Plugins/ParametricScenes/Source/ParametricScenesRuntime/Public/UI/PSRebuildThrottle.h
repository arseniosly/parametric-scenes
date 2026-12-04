// Rebuild throttle of the panel (task T9). Counterpart of the `dirty` / `lastBuild` pair in the RenderStepped block of
// adapters/roblox/src/client/main.client.ts:
//     if (dirty && os.clock() - lastBuild > 0.12) { dirty = false; lastBuild = os.clock(); rebuild(); }
// The time is passed in (no clock inside), so the tests drive it by hand without waiting.
#pragma once

#include "CoreMinimal.h"

namespace PSPanel
{
	/** Minimum time between two rebuilds, seconds (main.client.ts: 0.12). Manually changeable here, or per widget in UPSPanelWidget::RebuildInterval. */
	constexpr double DefaultRebuildInterval = 0.12;
}

/**
 * "At most one rebuild per MinInterval, the last value is never lost" (leading + trailing):
 *  - a change after a quiet period is built on the very next ShouldRebuild call (immediate);
 *  - changes inside the interval only keep the dirty flag; the rebuild reads the CURRENT values, so the last one wins and is built
 *    as soon as the interval has passed (deferred), however many changes came in between.
 */
struct FPSRebuildThrottle
{
	/** Minimum seconds between two rebuilds. Manually changeable. */
	double MinInterval = PSPanel::DefaultRebuildInterval;

	/** Something changed since the last rebuild. */
	bool bDirty = false;

	/** Time of the last rebuild; very far in the past at the start, so the first change is built at once. */
	double LastBuild = -1.0e9;

	/** A parameter changed: the next ShouldRebuild after the interval will answer true. Nothing to tune. */
	void MarkDirty() { bDirty = true; }

	/**
	 * Asks whether to rebuild now (Now = clock in seconds). True (and the flag is cleared, LastBuild = Now) when dirty and
	 * Now - LastBuild > MinInterval (strictly greater, like the sample). Call once per frame.
	 */
	bool ShouldRebuild(double Now)
	{
		if (!bDirty || Now - LastBuild <= MinInterval) return false;
		bDirty = false;
		LastBuild = Now;
		return true;
	}
};
