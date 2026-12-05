// Minimal game mode and player controller, see Public/View/PSGameMode.h.
#include "View/PSGameMode.h"

#include "UI/PSPanelWidget.h"
#include "View/PSViewController.h"
#include "Engine/World.h"
#include "EngineUtils.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSGame, Log, All);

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

// Picks the panel class. Order: (1) the HARD reference APSViewController::PanelWidgetClass of the level (this is what puts WBP_PS_Panel into a cooked build),
// (2) the soft PanelClass of this controller (loads from disk: editor / PIE / a build that contains the asset), (3) the native UPSPanelWidget with a warning
// (same UI, built in C++, but not the Blueprint, so its Class Defaults are not used). Manually changeable: PanelClass; the order here.
TSubclassOf<UPSPanelWidget> APSPlayerController::ResolvePanelClass() const
{
	if (UWorld* W = GetWorld())
		for (TActorIterator<APSViewController> It(W); It; ++It)
			if (It->PanelWidgetClass) return It->PanelWidgetClass;
	if (TSubclassOf<UPSPanelWidget> Soft = PanelClass.LoadSynchronous()) return Soft;
	UE_LOG(LogPSGame, Warning, TEXT("PSPlayerController: WBP_PS_Panel not found (no PanelWidgetClass on the view controller, PanelClass does not load); using the native UPSPanelWidget"));
	return UPSPanelWidget::StaticClass();
}

// Creates the panel (ResolvePanelClass), puts it at PanelPosition and switches to the interactive UI mode; logs the class and viewport state (a check of packaged builds). Manually changeable: PanelClass, PanelPosition of the widget.
UPSPanelWidget* APSPlayerController::ShowPanel()
{
	if (Panel && Panel->IsInViewport()) return Panel; // removed from the screen (RemoveFromParent): add it again below
	const TSubclassOf<UPSPanelWidget> Cls = ResolvePanelClass();
	if (!Panel) Panel = CreateWidget<UPSPanelWidget>(this, Cls);
	if (!Panel) return nullptr;
	Panel->InputOwner = this;
	Panel->AddToPlayerScreen();
	Panel->SetAlignmentInViewport(FVector2D::ZeroVector);
	Panel->SetPositionInViewport(Panel->PanelPosition, true);
	SetUIInteractive(true);
	UE_LOG(LogPSGame, Display, TEXT("PSPlayerController: panel shown, class=%s, inViewport=%d"), *GetNameSafe(Panel->GetClass()), Panel->IsInViewport() ? 1 : 0);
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
