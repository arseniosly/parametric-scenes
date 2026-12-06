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
class APSStormActor;

/**
 * The look of the panel in ONE place: every number of the ScreenGui of adapters/roblox/src/client/main.client.ts (Roblox pixels = Slate units at UI scale 1; the sources are
 * quoted per line), the font conversion and the few additions of the Unreal port. Manually changeable: any value (the layout is computed from them). See spec section 7
 * for the differences from Roblox (font, slider, DPI scale).
 */
namespace PSPanelStyle
{
	// ---- panel frame (Roblox: Frame Position (0,16,0,16), Size (0,300,0, 64 + params * 44), UICorner default 8 px)
	constexpr float Width = 300.f;               // panel width
	constexpr float HeaderHeight = 64.f;         // height above the first row (title + statistics); total height = HeaderHeight + rows * RowPitch
	constexpr float RowPitch = 44.f;             // distance between two parameter rows
	constexpr float CornerRadius = 8.f;          // panel corners (UICorner default = 8 px)
	constexpr float PositionX = 16.f, PositionY = 16.f; // viewport position
	constexpr uint8 BackgroundAlpha = 235;       // BackgroundTransparency 0.08 -> alpha 0.92 (0..255)

	// ---- texts (Roblox: label(): Position / Size in pixels)
	constexpr float PadX = 14.f;                 // left edge of all texts
	constexpr float TitleY = 8.f, TitleHeight = 24.f;   // title: Position (14, 8), Size (width - 28, 24), GothamBold 18
	constexpr float StatsY = 32.f, StatsHeight = 20.f;  // statistics: Position (14, 32), Size (width - 28, 20), Gotham 13
	constexpr float FirstRowY = 60.f;            // row i is at y = FirstRowY + i * RowPitch
	constexpr float LabelWidth = 150.f;          // parameter label: Position (14, y), Size (150, 32), Gotham 15
	constexpr float RowHeight = 32.f;            // label / value / button height
	constexpr float ValueX = 166.f, ValueWidth = 50.f;  // value: Position (166, y), Size (50, 32), GothamBold 18, left aligned
	constexpr float MinusX = 218.f, PlusX = 256.f;      // buttons: Position (218 / 256, y), Size (32, 32)
	constexpr float ButtonSide = 32.f;
	constexpr float ButtonCornerRadius = 8.f;    // UICorner of the buttons (default 8 px)

	// ---- font sizes in Roblox pixels (TextSize): title 18, text 15, statistics 13, buttons 20; value = title size (the sample calls label(..., bold = true) -> 18)
	constexpr float TitleSizePx = 18.f, TextSizePx = 15.f, StatsSizePx = 13.f, ValueSizePx = 18.f, ButtonSizePx = 20.f;
	// Slate font sizes are POINTS at 96 dpi (1 pt = 4/3 Slate unit): a Roblox pixel size converts with 0.75. (Using the pixel numbers as they are made the text a third too big.)
	constexpr float PxToPoints = 0.75f;
	/** Roblox pixel size -> Slate font size (points). */
	constexpr float FontSize(float RobloxPx) { return RobloxPx * PxToPoints; }

	// ---- our addition: the slider under every row (Roblox has none). It sits in the 12-unit gap between two rows, thin and quiet.
	constexpr float SliderOffsetY = 35.f;        // from the row top (the buttons end at 32)
	constexpr float SliderHeight = 8.f;          // height of the slider area
	constexpr float SliderBarThickness = 2.f;    // bar line
	constexpr float SliderThumb = 8.f;           // round handle diameter
	constexpr float SliderRightMargin = 14.f;    // free space right of the slider (same as PadX)

	// ---- our addition (T13): the weather row under the parameters: "Storm: off/on" toggle and "Lightning" button, side by side, button height and corners.
	constexpr float WeatherRowPitch = 44.f;      // extra panel height for the weather row (one row pitch)
	constexpr float WeatherGap = 8.f;            // horizontal gap between the two buttons
	constexpr float WeatherTextSizePx = 15.f;    // button text size (Roblox pixels, like the labels)

	/** Total panel height for a number of parameter rows (Roblox: 64 + rows * 44) plus the weather row when bWeather. */
	constexpr float PanelHeight(int32 Rows, bool bWeather = false) { return HeaderHeight + Rows * RowPitch + (bWeather ? WeatherRowPitch : 0.f); }
}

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

/** What a weather button of the panel does (T13). */
UENUM()
enum class EPSWeatherButton : uint8
{
	Storm,     // toggles the storm (APSStormActor::ToggleStorm, key N)
	Lightning  // one strike (APSStormActor::Strike, key L)
};

/** A button of the weather row; forwards OnClicked to the panel. Not focusable (see UPSParamSlider). */
UCLASS()
class PARAMETRICSCENESRUNTIME_API UPSWeatherButton : public UButton
{
	GENERATED_BODY()
public:
	/** Constructor: InitIsFocusable(false). Nothing to tune. */
	UPSWeatherButton();

	/** Storm toggle or lightning. */
	EPSWeatherButton Kind = EPSWeatherButton::Storm;
	/** Owner panel. */
	TWeakObjectPtr<UPSPanelWidget> Panel;

	/** Bound to OnClicked: UPSPanelWidget::PressWeather(Kind). Nothing to tune. */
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
	float PanelWidth = PSPanelStyle::Width;

	/** Panel position in the viewport, pixels from the top-left corner (the sample: 16, 16). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel")
	FVector2D PanelPosition = FVector2D(PSPanelStyle::PositionX, PSPanelStyle::PositionY);

	/** Colours (sRGB, as in the sample): panel background (alpha = 1 - BackgroundTransparency 0.08), text, statistics text, button, slider accent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel|Colors")
	FColor BackgroundColor = FColor(23, 27, 28, PSPanelStyle::BackgroundAlpha);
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

	/** Storm actor of the weather row (T13; empty = Controller->Storm, then the first APSStormActor of the level). Without one the weather buttons are disabled. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Links")
	TObjectPtr<APSStormActor> Storm;

	/** Show the weather row (Storm toggle + Lightning) under the parameters (T13). Manually changeable: false gives the Roblox-sized panel. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel")
	bool bShowWeather = true;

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

	/** A weather button was pressed (T13): Storm -> Storm->ToggleStorm(), Lightning -> Storm->Strike(); the row is refreshed. Works during the preview and on a baked scene. */
	void PressWeather(EPSWeatherButton Kind);

	/** Text the storm button should show: "Storm: on" / "Storm: off". */
	FString MakeStormText() const;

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
	/** The weather buttons (storm, lightning); empty when bShowWeather is false. */
	const TArray<TObjectPtr<UPSWeatherButton>>& GetWeatherButtons() const { return WeatherButtons; }
	/** Text currently shown on the storm button. */
	FString GetStormButtonText() const;

	/** The storm test calls RefreshStats (late link of a storm actor spawned after the panel). */
	friend class FPSStormPreviewTest;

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
	UPROPERTY(Transient) TArray<TObjectPtr<UPSWeatherButton>> WeatherButtons;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StormButtonText;
	/** Last storm state shown on the row (-1 = not yet written): the button style is rewritten only when it changes. */
	int32 ShownStorm = -1;
	/** Writes the storm button text / accent colour and enables the buttons (storm actor present; lightning only while the storm is on). */
	void RefreshWeather();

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
