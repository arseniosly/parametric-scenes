// Helpers shared by the ParametricScenes.Parity.* tests: locating and parsing adapters/unreal/test/expected.json.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace PSTest
{
	/**
	 * Finds expected.json. Order: env var PS_EXPECTED_JSON (full path; manual override), then
	 * <real plugin dir>/../../test/expected.json. The plugin folder is a junction into the repo, so the
	 * real path is resolved with the OS (a textual "../.." would climb out of the UE project instead).
	 */
	PARAMETRICSCENESRUNTIME_API FString FindExpectedJsonPath();

	/** Loads and parses expected.json; returns null (and logs why) on failure. */
	PARAMETRICSCENESRUNTIME_API TSharedPtr<FJsonObject> LoadExpectedJson();
}

#endif // WITH_DEV_AUTOMATION_TESTS
