// Commandlet that creates (or updates in place) every mesh and material asset of the plugin.
// Run with the editor CLOSED:  UnrealEditor-Cmd.exe <project>.uproject -run=PSMakeAssets -unattended -nopause -nosplash
// (adapters/unreal/scripts/make_assets.ps1 does exactly that). Docs: docs/ue-port/spec.md sections 3, 4, 6.
#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "PSMakeAssetsCommandlet.generated.h"

/**
 * -run=PSMakeAssets. Idempotent: an existing asset with the same name is rebuilt in place (no duplicates, no _1 copies).
 * Output: /ParametricScenes/Meshes/SM_PS_* and /ParametricScenes/Materials/M_PS_*, MI_PS_*. Return code 0 = success,
 * 1 = at least one error (details in the log, category LogPSMakeAssets).
 */
UCLASS()
class UPSMakeAssetsCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UPSMakeAssetsCommandlet();

	/** Entry point: builds materials first (meshes reference them), then meshes, saves all packages. Nothing to tune here. */
	virtual int32 Main(const FString& Params) override;
};
