// Test helpers shared by the runtime test ParametricScenes.Actor and the editor test ParametricScenes.ActorLevel (tests only,
// compiled when WITH_DEV_AUTOMATION_TESTS). Implemented in Private/Tests/PSActorTests.cpp.
#pragma once

#include "CoreMinimal.h"
#include "Core/PSScene.h"

#if WITH_DEV_AUTOMATION_TESTS

class APSSceneActor;
class FAutomationTestBase;

namespace PSTest
{
	/**
	 * Checks the actor against a fresh Build of Params (Constrain applied): instance count (= parts, = ExpectedParts if >= 0), no NaN, custom floats = 3,
	 * world bounds / colour / collision / shadow of one sample part per shape, 2 lights, 1 beam (scale, start, axis, W0/W1 ratio), ground height,
	 * ring clearance from the structure. Errors go to T with the Tag prefix. Returns the bucket count. Tolerances are constants in the .cpp.
	 */
	PARAMETRICSCENESRUNTIME_API int32 CheckActor(FAutomationTestBase& T, const FString& Tag, APSSceneActor* A, FPSParams Params, int32 ExpectedParts);

	/** Parameter set {H, D, W}. */
	PARAMETRICSCENESRUNTIME_API FPSParams MakeParams(double H, double D, double W);

	/** Parts the actor draws at {H, D, W} with the default flags (generator, PSPatches rocks / tufts instead of the patches, PSFixups supports). */
	PARAMETRICSCENESRUNTIME_API int32 DrawnParts(double H, double D, double W);

	/**
	 * Line traces in the actor's world (physics must exist there): a solid cylinder, a gate arch block and the grass ring are hit by their own
	 * component; a decor cylinder is never hit. Errors go to T with the Tag prefix.
	 */
	PARAMETRICSCENESRUNTIME_API void CheckTraces(FAutomationTestBase& T, const FString& Tag, APSSceneActor* A, const FPSParams& Params);
}

#endif // WITH_DEV_AUTOMATION_TESTS
