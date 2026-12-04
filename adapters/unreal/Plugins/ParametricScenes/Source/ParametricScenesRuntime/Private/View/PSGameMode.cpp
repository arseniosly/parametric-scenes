// Minimal game mode and player controller, see Public/View/PSGameMode.h.
#include "View/PSGameMode.h"

#include "UI/PSPanelWidget.h"
#include "Engine/World.h"

namespace
{
	// Content path of the Widget Blueprint made by PSMakeAssets (class name = asset name + _C). Change together with the commandlet.
	const TCHAR* const kPanelClassPath = TEXT("/ParametricScenes/UI/WBP_PS_Panel.WBP_PS_Panel_C");
}

// bAutoManageActiveCameraTarget off: possessing / unpossessing must not move the view away from PS_Camera. PanelClass = the plugin's WBP_PS_Panel.
APSPlayerController::APSPlayerController()
{
	bAutoManageActiveCameraTarget = false;
	PanelClass = TSoftClassPtr<UPSPanelWidget>(FSoftObjectPath(kPanelClassPath));
}

// Shows the panel for the local player at the start of the game (not for dedicated servers / remote controllers).
void APSPlayerController::BeginPlay()
{
	Super::BeginPlay();
	if (bShowPanel && IsLocalController()) ShowPanel();
}

// Creates the panel: the Blueprint class when it loads, otherwise the native class (same UI, it is built in C++). Manually changeable: PanelClass, PanelPosition of the widget.
UPSPanelWidget* APSPlayerController::ShowPanel()
{
	if (Panel && Panel->IsInViewport()) return Panel; // removed from the screen (RemoveFromParent): add it again below
	TSubclassOf<UPSPanelWidget> Cls = PanelClass.LoadSynchronous();
	if (!Cls) Cls = UPSPanelWidget::StaticClass();
	if (!Panel) Panel = CreateWidget<UPSPanelWidget>(this, Cls);
	if (!Panel) return nullptr;
	Panel->InputOwner = this;
	Panel->AddToPlayerScreen();
	Panel->SetAlignmentInViewport(FVector2D::ZeroVector);
	Panel->SetPositionInViewport(Panel->PanelPosition, true);
	SetUIInteractive(true);
	return Panel;
}

// Input mode and cursor for the panel / free camera conflict. Game and UI: the sliders get the mouse, the keys still reach the Enhanced Input
// actions (sliders and buttons are not focusable). Free camera: Game only + hidden cursor, the mouse turns the camera; 1/2/3/T bring the cursor back.
void APSPlayerController::SetUIInteractive(bool bInteractive)
{
	if (bInteractive)
	{
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		SetInputMode(Mode);
		SetShowMouseCursor(true);
	}
	else
	{
		SetInputMode(FInputModeGameOnly());
		SetShowMouseCursor(false);
	}
	if (Panel) Panel->SetVisibility(bInteractive ? ESlateVisibility::Visible : ESlateVisibility::HitTestInvisible);
}

// No default pawn: the player is a pure camera viewer; the free pawn is spawned by APSViewController (key P). Manually changeable: DefaultPawnClass.
APSGameMode::APSGameMode()
{
	PlayerControllerClass = APSPlayerController::StaticClass();
	DefaultPawnClass = nullptr;
}
