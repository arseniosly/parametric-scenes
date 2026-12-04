// Minimal game mode / player controller of the Unreal adapter (docs/ue-port/spec.md section 2): no default pawn, so that in PIE the view is
// the scripted camera PS_Camera (APSViewController makes it the view target) and the keys 1/2/3/T/P/V/R work. L_WellSanctuary uses it
// through its World Settings (GameMode Override).
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "PSGameMode.generated.h"

/** Player controller that does not switch the view target back by itself (the view controller owns the camera). */
UCLASS()
class PARAMETRICSCENESRUNTIME_API APSPlayerController : public APlayerController
{
	GENERATED_BODY()
public:
	/** Constructor: bAutoManageActiveCameraTarget = false. Manually changeable: nothing else (the panel of T9 may show the mouse cursor here). */
	APSPlayerController();
};

/** Game mode with APSPlayerController and no default pawn. */
UCLASS()
class PARAMETRICSCENESRUNTIME_API APSGameMode : public AGameModeBase
{
	GENERATED_BODY()
public:
	/** Constructor: PlayerControllerClass = APSPlayerController, DefaultPawnClass = none. Change DefaultPawnClass to get a walking pawn back. */
	APSGameMode();
};
