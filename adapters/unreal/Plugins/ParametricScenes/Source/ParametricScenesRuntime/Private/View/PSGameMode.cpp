// Minimal game mode and player controller, see Public/View/PSGameMode.h.
#include "View/PSGameMode.h"

// bAutoManageActiveCameraTarget off: possessing / unpossessing must not move the view away from PS_Camera. Nothing to tune.
APSPlayerController::APSPlayerController()
{
	bAutoManageActiveCameraTarget = false;
}

// No default pawn: the player is a pure camera viewer; the free pawn is spawned by APSViewController (key P). Manually changeable: DefaultPawnClass.
APSGameMode::APSGameMode()
{
	PlayerControllerClass = APSPlayerController::StaticClass();
	DefaultPawnClass = nullptr;
}
