// Size panel of the Unreal adapter. Counterpart of the ScreenGui panel of adapters/roblox/src/client/main.client.ts
// (title, statistics line "N parts · X ms[ · PREVIEW]", per parameter: label, value, - / + buttons with step x4) plus a Slider per parameter
// (docs/ue-port/spec.md sections 2, 4). The UI tree is built in C++ (BuildUI), so the widget works as a bare native class and as the
// Widget Blueprint WBP_PS_Panel (an empty Blueprint child made by PSMakeAssets). The scene is redrawn through APSSceneActor::Rebuild.
#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Components/Button.h"
#include "Components/Slider.h"
#include "Core/PSScene.h"
#include "UI/PSRebuildThrottle.h"
#include "PSPanelWidget.generated.h"

class APSSceneActor;
class APSViewController;
class UTextBlock;
class UPSPanelWidget;
class APSPlayerController;

/** Slider of one parameter; forwards OnValueChanged (a user drag) to the panel. Not focusable, so the keys 1/2/3/T/P/V/R reach the game after a click. */
UCLASS()
class PARAMETRICSCENESRUNTIME_API UPSParamSlider : public USlider
{
	GENERATED_BODY()
public:
	/** Constructor: IsFocusable = false. Nothing to tune. */
	UPSParamSlider();

	/** Index of the parameter in the panel (order of FPSSceneDef::Params). */
	int32 ParamIndex = 0;
	/** Owner panel. */
	TWeakObjectPtr<UPSPanelWidget> Panel;

	/** Bound to OnValueChanged: passes the value to UPSPanelWidget::UserSetSlider. Nothing to tune. */
	UFUNCTION()
	void HandleValue(float NewValue);
};

/** The - / + button of one parameter; forwards OnClicked to the panel as a step of Sign x Step x 4. Not focusable (see UPSParamSlider). */
UCLASS()
class PARAMETRICSCENESRUNTIME_API UPSStepButton : public UButton
{
	GENERATED_BODY()
public:
	/** Constructor: InitIsFocusable(false). Nothing to tune. */
	UPSStepButton();

	/** Index of the parameter and the direction (-1 or +1). */
	int32 ParamIndex = 0;
	int32 Sign = 1;
	/** Owner panel. */
	TWeakObjectPtr<UPSPanelWidget> Panel;

	/** Bound to OnClicked: UPSPanelWidget::StepParam(ParamIndex, Sign). Nothing to tune. */
	UFUNCTION()
	void HandleClick();
};

/**
 * The panel. Created by APSPlayerController at the start of the game (or by hand with CreateWidget). Holds the parameter values (the panel is
 * the editing side; the scene actor holds the drawn state): every change goes SetParam -> clamp to min/max -> scene Constrain (W is cut to
 * the courtyard) -> the sliders and labels of ALL parameters are refreshed -> the rebuild is requested through the throttle (not more often than
 * once per RebuildInterval, the last value is never lost) -> APSSceneActor::Rebuild (the scene is replaced inside one call = one frame).
 */
UCLASS(BlueprintType, Blueprintable, meta = (DisplayName = "PS Panel Widget"))
class PARAMETRICSCENESRUNTIME_API UPSPanelWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Constructor: nothing to tune here (see the properties). */
	UPSPanelWidget(const FObjectInitializer& ObjectInitializer);

	// ---- settings (change in the Blueprint WBP_PS_Panel or in code)

	/** Minimum time between two rebuilds, seconds (the sample: 0.12). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel", meta = (ClampMin = "0"))
	double RebuildInterval = PSPanel::DefaultRebuildInterval;

	/** The - / + buttons move by Step x this factor (the sample: step * 4). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel", meta = (ClampMin = "0.01"))
	double ButtonStepFactor = 4.0;

	/** Panel width, slate units (the sample: 300). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel", meta = (ClampMin = "100"))
	float PanelWidth = 300.f;

	/** Panel position in the viewport, pixels from the top-left corner (the sample: 16, 16). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel")
	FVector2D PanelPosition = FVector2D(16.0, 16.0);

	/** Colours (sRGB, as in the sample): panel background (alpha = 1 - BackgroundTransparency 0.08), text, statistics text, button, slider accent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel|Colors")
	FColor BackgroundColor = FColor(23, 27, 28, 235);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel|Colors")
	FColor TextColor = FColor(232, 238, 236);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel|Colors")
	FColor StatsColor = FColor(150, 164, 160);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel|Colors")
	FColor ButtonColor = FColor(42, 52, 52);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel|Colors")
	FColor AccentColor = FColor(120, 190, 170);

	// ---- links (empty = looked up in the level: the first APSSceneActor / APSViewController)

	/** Scene that is redrawn. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Links")
	TObjectPtr<APSSceneActor> Scene;

	/** View controller: bPreviewing (the "PREVIEW" tag, user edits blocked), OnParamsReset (key R), OnCameraMode (free camera). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Links")
	TObjectPtr<APSViewController> Controller;

	/** Player controller that owns the input mode (set by APSPlayerController::ShowPanel; empty = GetOwningPlayer()). Used by OnCameraMode. */
	TWeakObjectPtr<APSPlayerController> InputOwner;

	// ---- operations

	/**
	 * Builds the widget tree (title, statistics, one row per FPSParamDef: label, value, - / +, USlider with min/max/step of the ParamDef).
	 * Idempotent. Called by NativeOnInitialized / NativeConstruct; the tests call it directly (an initialized widget without a player context
	 * does not run NativeOnInitialized). Manually changeable: the layout, fonts and sizes inside.
	 */
	void BuildUI();

	/** Takes Scene / Controller from the level when they are empty and (re)binds the controller events. */
	void ResolveLinks();

	/** Sets both links by hand (the tests) and rebinds the events; reads the values from the scene. */
	void SetLinks(APSSceneActor* InScene, APSViewController* InController);

	/**
	 * Sets a parameter from code (the tests; the preview tweens live in the controller and do not use it): value -> clamp to [Min, Max] -> Constrain of the scene (W <= 2*(D/2 - 28.4)) ->
	 * all sliders / labels refreshed -> the throttle is marked dirty. The rebuild itself happens in TickRebuild. Returns false for an unknown key.
	 * Not blocked by the preview (the user paths StepParam / UserSetSlider are).
	 */
	bool SetParam(const FString& Key, double Value);

	/** Current value of a parameter (0 for an unknown key). */
	double GetParam(const FString& Key) const;

	/** Button step: Params[Index] += Sign x Step x ButtonStepFactor, clamped (the sample: clamp(P + sign * step * 4, min, max)). Ignored during the preview and while the scene is baked. */
	void StepParam(int32 Index, int32 Sign);

	/** Slider drag: the value is snapped to Min + k x Step and set like SetParam. Ignored (and the slider returned) during the preview and while the scene is baked. */
	void UserSetSlider(int32 Index, float SliderValue);

	/**
	 * The throttle step (once per frame; NativeTick passes the real clock, the tests pass their own times): when a rebuild is due, writes the values
	 * to the scene, calls Scene->Rebuild() and refreshes the statistics. Returns true if it rebuilt. Manually changeable: RebuildInterval.
	 */
	bool TickRebuild(double Now);

	/** Re-reads H / D / W of the scene (after the key R or a rebuild from outside), constrains, refreshes the sliders / labels. */
	void SyncFromScene();

	/** Statistics text: "N parts · X ms[ · PREVIEW]" from the last Rebuild of the scene and Controller->bPreviewing; " · BAKED" instead of PREVIEW when Scene->bBaked. */
	FString MakeStatsText() const;

	// ---- read only (tests)

	/** The - / + buttons: two per parameter in the order minus, plus. */
	const TArray<TObjectPtr<UPSStepButton>>& GetButtons() const { return Buttons; }
	/** The sliders in the order of the ParamDefs (one UPSParamSlider per parameter). */
	const TArray<TObjectPtr<UPSParamSlider>>& GetSliders() const { return Sliders; }
	/** How many times TickRebuild really rebuilt the scene. */
	int32 GetRebuildCount() const { return RebuildCount; }
	/** True while a change waits for the throttle (the dirty flag). */
	bool IsRebuildPending() const { return Throttle.bDirty; }
	/** Text of the title label (scene name in capitals). */
	FString GetTitleText() const;
	/** Text currently shown in the statistics label (MakeStatsText is what it should show). */
	FString GetStatsText() const;
	/** Text of the value label of a parameter (rounded like the sample). */
	FString GetValueText(int32 Index) const;

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	/** Parameter definitions (copy of FPSSceneDef::Params) and the current values. */
	TArray<FPSParamDef> Defs;
	FPSParams Params;

	/** Created widgets: sliders (UPSParamSlider), value labels, title, statistics. */
	UPROPERTY(Transient) TArray<TObjectPtr<UPSParamSlider>> Sliders;
	UPROPERTY(Transient) TArray<TObjectPtr<UPSStepButton>> Buttons;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> ValueLabels;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TitleText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StatsText;

	FPSRebuildThrottle Throttle;
	int32 RebuildCount = 0;
	bool bBuilt = false;
	/** True while RefreshWidgets writes the sliders: the OnValueChanged echo must not reach SetParam (no snapping, no dirty flag). */
	bool bSyncing = false;
	/** Last state written by RefreshEnabled (true = sliders and buttons enabled). */
	bool bControlsEnabled = true;

	/** Sliders and labels from Params. USlider::SetValue DOES broadcast OnValueChanged, so bSyncing is raised meanwhile and UserSetSlider ignores the echo. */
	void RefreshWidgets();
	/** True when the scene is baked: the panel is inactive (sliders and buttons disabled, edits ignored, no rebuilds). */
	bool IsSceneBaked() const;
	/** Enables / disables the sliders and buttons to match IsSceneBaked (only when the state changed). */
	void RefreshEnabled();
	/** Statistics label from MakeStatsText (only when the text changed). */
	void RefreshStats();
	/** Clamp + snap + constrain of the values in Params. */
	void ApplyConstrain();
	/** Reaction to the controller events: key R -> SyncFromScene; camera mode -> interactive UI or not. */
	void OnControllerReset();
	void OnCameraMode(bool bScripted);
	/** Unbinds the controller events. */
	void Unbind();
};
