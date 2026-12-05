// Minimal game mode / player controller of the Unreal adapter (docs/ue-port/spec.md section 2): no default pawn, so that in PIE the view is
// the scripted camera PS_Camera (APSViewController makes it the view target) and the keys 1/2/3/T/P/V/R work. L_WellSanctuary uses it
// through its World Settings (GameMode Override). The player controller also shows the size panel and owns the input mode.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "PSGameMode.generated.h"

class UPSPanelWidget;

/**
 * Player controller of the viewer. It does not switch the view target back by itself (the view controller owns the camera) and shows the
 * panel WBP_PS_Panel at the start of the game. Input: Game and UI with a visible cursor (keys and the mouse on the sliders work together);
 * during the free camera (key P) the cursor is hidden and the mouse looks around (SetUIInteractive).
 */
UCLASS()
class PARAMETRICSCENESRUNTIME_API APSPlayerController : public APlayerController
{
	GENERATED_BODY()
public:
	/** Constructor: bAutoManageActiveCameraTarget = false; PanelClass = /ParametricScenes/UI/WBP_PS_Panel (soft fallback; the native UPSPanelWidget is used if everything is missing). */
	APSPlayerController();

	/** Soft widget class of the panel: used when the level has no hard PanelWidgetClass. Manually changeable: another Blueprint child of UPSPanelWidget. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel")
	TSoftClassPtr<UPSPanelWidget> PanelClass;

	/** Show the panel at the start of the game. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel")
	bool bShowPanel = true;

	/** The panel of this player (null before BeginPlay or when bShowPanel is off). */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "PS|Panel")
	TObjectPtr<UPSPanelWidget> Panel;

	/** Creates the panel (ResolvePanelClass), puts it at PanelPosition and switches to the interactive UI mode. Returns the panel. */
	UPSPanelWidget* ShowPanel();

	/**
	 * Class of the panel: the hard reference APSViewController::PanelWidgetClass of the level (it is what makes the cooker pack WBP_PS_Panel), else the soft
	 * PanelClass, else the native UPSPanelWidget with a warning. Manually changeable: PanelClass (or the view controller's property).
	 */
	TSubclassOf<UPSPanelWidget> ResolvePanelClass() const;

	/**
	 * true: cursor visible, input mode Game and UI (no mouse lock, the cursor is not hidden while a button is held), the panel takes clicks.
	 * false: cursor hidden, input mode Game only (the mouse looks around, free camera), the panel is visible but does not take clicks.
	 */
	void SetUIInteractive(bool bInteractive);

protected:
	virtual void BeginPlay() override;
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
