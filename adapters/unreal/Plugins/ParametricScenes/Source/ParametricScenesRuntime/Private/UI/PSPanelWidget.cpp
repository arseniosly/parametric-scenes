// Size panel, see Public/UI/PSPanelWidget.h. Source of the behaviour: the panel, rebuild() and the dirty / 0.12 s throttle of
// adapters/roblox/src/client/main.client.ts and scene.constrain of packages/scene-well (W <= floor(2 * (D / 2 - 28.4))).
#include "UI/PSPanelWidget.h"

#include "Adapter/PSSceneActor.h"
#include "Scenes/PSWellSanctuary.h"
#include "View/PSGameMode.h"
#include "View/PSViewController.h"
#include "Weather/PSStorm.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/ButtonSlot.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/SizeBoxSlot.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/PlatformTime.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSPanel, Log, All);

namespace
{
	// Unicode: minus sign U+2212 for the button, middle dot U+00B7 in the statistics (the sample uses the same characters). Manually changeable.
	const TCHAR* const kMinusText = TEXT("−");
	const TCHAR* const kPlusText = TEXT("+");
	const TCHAR* const kStatsSeparator = TEXT(" · ");

	// Brightness factors of the button states (Normal x1, Hovered x kHoverBrighten, Pressed x kPressDarken, Disabled alpha kDisabledAlpha). Our addition: Roblox buttons have no
	// states. Manually changeable.
	constexpr float kHoverBrighten = 1.35f;
	constexpr float kPressDarken = 0.75f;
	constexpr float kDisabledAlpha = 0.45f;

	// A text block: size in Roblox pixels (converted to points by PSPanelStyle::FontSize), colour, weight. Font: the engine's Roboto (Regular / Bold), the closest to Gotham /
	// GothamBold that ships with Unreal (a difference from the sample, see spec). Manually changeable: the typeface names.
	UTextBlock* MakeText(UWidgetTree* Tree, const FString& Text, float SizePx, const FLinearColor& Color, bool bBold)
	{
		UTextBlock* T = Tree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		T->SetText(FText::FromString(Text));
		FSlateFontInfo Font = T->GetFont();
		Font.Size = PSPanelStyle::FontSize(SizePx);
		Font.TypefaceFontName = FName(bBold ? TEXT("Bold") : TEXT("Regular"));
		T->SetFont(Font);
		T->SetColorAndOpacity(FSlateColor(Color));
		T->SetAutoWrapText(false);
		T->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis); // a text longer than its column is cut with "..." instead of running into the next column
		return T;
	}

	// A fixed cell of the Roblox layout: a canvas child at (X, Y) of size (W, H) that CLIPS its content and centres it vertically (TextLabel default TextYAlignment = Center).
	// Content wider than the cell never reaches the neighbour column. Manually changeable: the alignment of the content.
	USizeBox* AddCell(UWidgetTree* Tree, UCanvasPanel* Canvas, UWidget* Content, float X, float Y, float W, float H, EHorizontalAlignment HAlign)
	{
		USizeBox* Cell = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Cell->SetClipping(EWidgetClipping::ClipToBounds);
		if (USizeBoxSlot* S = Cast<USizeBoxSlot>(Cell->AddChild(Content)))
		{
			S->SetHorizontalAlignment(HAlign);
			S->SetVerticalAlignment(VAlign_Center);
		}
		UCanvasPanelSlot* CS = Canvas->AddChildToCanvas(Cell);
		CS->SetAutoSize(false);
		CS->SetPosition(FVector2D(X, Y));
		CS->SetSize(FVector2D(W, H));
		return Cell;
	}

	// Rounded box brush of the style: colour, corner radius.
	FSlateRoundedBoxBrush RoundBrush(const FLinearColor& C, float Radius)
	{
		return FSlateRoundedBoxBrush(C, Radius);
	}

	// A colour scaled in brightness (alpha kept).
	FLinearColor Scaled(const FLinearColor& C, float F, float Alpha = -1.f)
	{
		return FLinearColor(FMath::Min(C.R * F, 1.f), FMath::Min(C.G * F, 1.f), FMath::Min(C.B * F, 1.f), Alpha < 0.f ? C.A : Alpha);
	}

	// Roblox button look: filled rounded box (UICorner 8), no border; hovered brighter, pressed darker, disabled faded. Padding 0 so the text centres in the 32 x 32 square.
	FButtonStyle MakeButtonStyle(const FLinearColor& Base)
	{
		FButtonStyle St;
		St.SetNormal(RoundBrush(Base, PSPanelStyle::ButtonCornerRadius));
		St.SetHovered(RoundBrush(Scaled(Base, kHoverBrighten), PSPanelStyle::ButtonCornerRadius));
		St.SetPressed(RoundBrush(Scaled(Base, kPressDarken), PSPanelStyle::ButtonCornerRadius));
		St.SetDisabled(RoundBrush(Scaled(Base, 1.f, kDisabledAlpha), PSPanelStyle::ButtonCornerRadius));
		St.SetNormalPadding(FMargin(0.f));
		St.SetPressedPadding(FMargin(0.f));
		return St;
	}

	// Thin quiet slider look: a 2-unit bar in the button colour and a small round handle (tinted by SetSliderHandleColor).
	FSliderStyle MakeSliderStyle(const FLinearColor& Bar)
	{
		FSliderStyle St;
		const FSlateRoundedBoxBrush BarBrush(Bar, PSPanelStyle::SliderBarThickness * 0.5f);
		const FSlateRoundedBoxBrush Thumb(FLinearColor::White, PSPanelStyle::SliderThumb * 0.5f, FVector2f(PSPanelStyle::SliderThumb, PSPanelStyle::SliderThumb));
		St.SetNormalBarImage(BarBrush).SetHoveredBarImage(BarBrush).SetDisabledBarImage(BarBrush);
		St.SetNormalThumbImage(Thumb).SetHoveredThumbImage(Thumb).SetDisabledThumbImage(Thumb);
		St.SetBarThickness(PSPanelStyle::SliderBarThickness);
		return St;
	}

	// Snaps v to Min + k * Step and clamps to [Min, Max].
	double Snap(const FPSParamDef& D, double V)
	{
		if (D.Step > 0.0) V = D.Min + FMath::RoundToDouble((V - D.Min) / D.Step) * D.Step;
		return FMath::Clamp(V, D.Min, D.Max);
	}
}

// ---------------------------------------------------------------- slider / button

// Constructor: the slider does not take keyboard focus (then 1/2/3/T/P/V/R keep working after a click on it).
UPSParamSlider::UPSParamSlider()
{
	IsFocusable = false;
}

// OnValueChanged -> the panel (a user drag; SetValue from code does not fire it).
void UPSParamSlider::HandleValue(float NewValue)
{
	if (UPSPanelWidget* P = Panel.Get()) P->UserSetSlider(ParamIndex, NewValue);
}

// Constructor: the button does not take keyboard focus.
UPSStepButton::UPSStepButton()
{
	InitIsFocusable(false);
}

// OnClicked -> the panel: a step of Sign x Step x 4.
void UPSStepButton::HandleClick()
{
	if (UPSPanelWidget* P = Panel.Get()) P->StepParam(ParamIndex, Sign);
}

// Constructor: the weather button does not take keyboard focus.
UPSWeatherButton::UPSWeatherButton()
{
	InitIsFocusable(false);
}

// OnClicked -> the panel: storm toggle or lightning (T13). Nothing to tune.
void UPSWeatherButton::HandleClick()
{
	if (UPSPanelWidget* P = Panel.Get()) P->PressWeather(Kind);
}

// ---------------------------------------------------------------- panel

// Constructor: nothing to tune.
UPSPanelWidget::UPSPanelWidget(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
}

// Builds the tree in the layout of the Roblox ScreenGui (all numbers: PSPanelStyle): SizeBox(width x height) > Border(rounded, dark) > CanvasPanel with absolute cells:
// title, statistics, and per parameter a row { label, value, - , + } plus our slider in the gap under the row. Every text sits in a clipping cell, so a long label can
// never run into the value. Slider min / max / step = ParamDef. Manually changeable: PSPanelStyle (header), colours and width on the widget.
void UPSPanelWidget::BuildUI()
{
	if (bBuilt || !WidgetTree) return;
	bBuilt = true;

	using namespace PSPanelStyle;
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	Defs = Def.Params;
	Params = PSDefaults(Def);
	const FLinearColor Text = FLinearColor::FromSRGBColor(TextColor);
	const FLinearColor Stats = FLinearColor::FromSRGBColor(StatsColor);
	const FLinearColor Btn = FLinearColor::FromSRGBColor(ButtonColor);
	const FLinearColor Accent = FLinearColor::FromSRGBColor(AccentColor);
	const float Dx = PanelWidth - Width; // a wider / narrower panel moves the right-hand columns and stretches the label / slider, the left ones stay (Roblox: fixed pixels)

	USizeBox* Root = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PanelRoot"));
	Root->SetWidthOverride(PanelWidth);
	Root->SetHeightOverride(PanelHeight(Defs.Num(), bShowWeather));
	UBorder* Back = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("PanelBack"));
	Back->SetBrush(RoundBrush(FLinearColor::FromSRGBColor(BackgroundColor), CornerRadius));
	Back->SetPadding(FMargin(0.f));
	Root->AddChild(Back);
	UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("PanelCanvas"));
	Back->SetContent(Canvas);

	TitleText = MakeText(WidgetTree, Def.Title.ToUpper(), TitleSizePx, Text, true);
	AddCell(WidgetTree, Canvas, TitleText, PadX, TitleY, PanelWidth - 2.f * PadX, TitleHeight, HAlign_Fill);
	StatsText = MakeText(WidgetTree, FString(), StatsSizePx, Stats, false);
	AddCell(WidgetTree, Canvas, StatsText, PadX, StatsY, PanelWidth - 2.f * PadX, StatsHeight, HAlign_Fill);

	Sliders.Reset();
	Buttons.Reset();
	ValueLabels.Reset();
	for (int32 I = 0; I < Defs.Num(); I++)
	{
		const FPSParamDef& D = Defs[I];
		const float Y = FirstRowY + I * RowPitch;

		AddCell(WidgetTree, Canvas, MakeText(WidgetTree, D.Label, TextSizePx, Text, false), PadX, Y, LabelWidth + Dx, RowHeight, HAlign_Fill);

		UTextBlock* Value = MakeText(WidgetTree, FString(), ValueSizePx, Text, true);
		AddCell(WidgetTree, Canvas, Value, ValueX + Dx, Y, ValueWidth, RowHeight, HAlign_Left);
		ValueLabels.Add(Value);

		for (const int32 Sign : { -1, 1 })
		{
			UPSStepButton* B = WidgetTree->ConstructWidget<UPSStepButton>(UPSStepButton::StaticClass());
			B->ParamIndex = I;
			B->Sign = Sign;
			B->Panel = this;
			B->SetStyle(MakeButtonStyle(Btn));
			B->AddChild(MakeText(WidgetTree, Sign < 0 ? kMinusText : kPlusText, ButtonSizePx, Text, true));
			if (UButtonSlot* BS = Cast<UButtonSlot>(B->GetContentSlot()))
			{
				BS->SetHorizontalAlignment(HAlign_Center);
				BS->SetVerticalAlignment(VAlign_Center);
				BS->SetPadding(FMargin(0.f));
			}
			B->OnClicked.AddDynamic(B, &UPSStepButton::HandleClick);
			Buttons.Add(B);
			UCanvasPanelSlot* CS = Canvas->AddChildToCanvas(B);
			CS->SetAutoSize(false);
			CS->SetPosition(FVector2D((Sign < 0 ? MinusX : PlusX) + Dx, Y));
			CS->SetSize(FVector2D(ButtonSide, ButtonSide));
		}

		UPSParamSlider* S = WidgetTree->ConstructWidget<UPSParamSlider>(UPSParamSlider::StaticClass());
		S->ParamIndex = I;
		S->Panel = this;
		S->SetMinValue(static_cast<float>(D.Min));
		S->SetMaxValue(static_cast<float>(D.Max));
		S->SetStepSize(static_cast<float>(D.Step));
		S->MouseUsesStep = true; // the mouse drag snaps to the step too (UserSetSlider snaps again for exactness)
		S->SetValue(static_cast<float>(Params.FindRef(D.Key)));
		S->SetWidgetStyle(MakeSliderStyle(Btn));
		S->SetSliderBarColor(FLinearColor::White);
		S->SetSliderHandleColor(Accent);
		S->OnValueChanged.AddDynamic(S, &UPSParamSlider::HandleValue);
		Sliders.Add(S);
		UCanvasPanelSlot* SS = Canvas->AddChildToCanvas(S);
		SS->SetAutoSize(false);
		SS->SetPosition(FVector2D(PadX, Y + SliderOffsetY));
		SS->SetSize(FVector2D(PanelWidth - PadX - SliderRightMargin, SliderHeight));
	}

	// T13: the weather row (two equal buttons in the style of - / +; the storm button turns to the accent colour while the storm is on, see RefreshWeather)
	WeatherButtons.Reset();
	StormButtonText = nullptr;
	ShownStorm = -1;
	if (bShowWeather)
	{
		const float Y = FirstRowY + Defs.Num() * RowPitch;
		const float BW = (PanelWidth - 2.f * PadX - WeatherGap) * 0.5f;
		for (const EPSWeatherButton Kind : { EPSWeatherButton::Storm, EPSWeatherButton::Lightning })
		{
			UPSWeatherButton* B = WidgetTree->ConstructWidget<UPSWeatherButton>(UPSWeatherButton::StaticClass());
			B->Kind = Kind;
			B->Panel = this;
			B->SetStyle(MakeButtonStyle(Btn));
			UTextBlock* T = MakeText(WidgetTree, Kind == EPSWeatherButton::Storm ? MakeStormText() : FString(TEXT("Lightning")), WeatherTextSizePx, Text, true);
			B->AddChild(T);
			if (Kind == EPSWeatherButton::Storm) StormButtonText = T;
			if (UButtonSlot* BS = Cast<UButtonSlot>(B->GetContentSlot()))
			{
				BS->SetHorizontalAlignment(HAlign_Center);
				BS->SetVerticalAlignment(VAlign_Center);
				BS->SetPadding(FMargin(0.f));
			}
			B->OnClicked.AddDynamic(B, &UPSWeatherButton::HandleClick);
			WeatherButtons.Add(B);
			UCanvasPanelSlot* CS = Canvas->AddChildToCanvas(B);
			CS->SetAutoSize(false);
			CS->SetPosition(FVector2D(PadX + (Kind == EPSWeatherButton::Storm ? 0.f : BW + WeatherGap), Y));
			CS->SetSize(FVector2D(BW, RowHeight));
		}
	}

	WidgetTree->RootWidget = Root;
	RefreshWidgets();
	RefreshStats();
}

// Native initialization: the tree is built here (CreateWidget runs this when the widget has a player context).
void UPSPanelWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	BuildUI();
}

// Construct (added to the screen): the tree if it is still missing, links, values from the scene.
void UPSPanelWidget::NativeConstruct()
{
	BuildUI();
	Super::NativeConstruct();
	ResolveLinks();
	SyncFromScene();
}

// Destruct: unbinds the controller events.
void UPSPanelWidget::NativeDestruct()
{
	Unbind();
	Super::NativeDestruct();
}

// Every frame: the throttle step with the real clock and the statistics label (changes with the preview flag).
void UPSPanelWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	TickRebuild(FPlatformTime::Seconds());
	RefreshStats();
}

// Finds the scene and the controller in the level (only the empty links) and binds the controller events.
void UPSPanelWidget::ResolveLinks()
{
	UWorld* W = GetWorld();
	if (!W) return;
	if (!Scene)
		for (TActorIterator<APSSceneActor> It(W); It; ++It) { Scene = *It; break; }
	if (!Controller)
		for (TActorIterator<APSViewController> It(W); It; ++It) { Controller = *It; break; }
	if (!Storm && Controller) Storm = Controller->Storm;
	if (!Storm)
		for (TActorIterator<APSStormActor> It(W); It; ++It) { Storm = *It; break; }
	if (Controller)
	{
		Unbind();
		Controller->OnParamsReset.AddUObject(this, &UPSPanelWidget::OnControllerReset);
		Controller->OnParamsChanged.AddUObject(this, &UPSPanelWidget::OnControllerReset);
		Controller->OnCameraMode.AddUObject(this, &UPSPanelWidget::OnCameraMode);
	}
}

// Links by hand (tests): rebinds and reads the scene values.
void UPSPanelWidget::SetLinks(APSSceneActor* InScene, APSViewController* InController)
{
	Unbind();
	Scene = InScene;
	Controller = InController;
	if (Controller && Controller->Storm) Storm = Controller->Storm;
	if (Controller)
	{
		Controller->OnParamsReset.AddUObject(this, &UPSPanelWidget::OnControllerReset);
		Controller->OnParamsChanged.AddUObject(this, &UPSPanelWidget::OnControllerReset);
		Controller->OnCameraMode.AddUObject(this, &UPSPanelWidget::OnCameraMode);
	}
	SyncFromScene();
}

// Removes the bindings made by ResolveLinks / SetLinks.
void UPSPanelWidget::Unbind()
{
	if (Controller)
	{
		Controller->OnParamsReset.RemoveAll(this);
		Controller->OnParamsChanged.RemoveAll(this);
		Controller->OnCameraMode.RemoveAll(this);
	}
}

// Clamp every value to [Min, Max], then the scene Constrain (the only rule of Well Sanctuary: W <= floor(2 * (D / 2 - 28.4))).
void UPSPanelWidget::ApplyConstrain()
{
	for (const FPSParamDef& D : Defs)
		if (double* V = Params.Find(D.Key)) *V = FMath::Clamp(*V, D.Min, D.Max);
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	if (Def.Constrain) Def.Constrain(Params);
}

// A value from code: clamp, Constrain, refresh ALL sliders / labels (W may have moved), mark the rebuild.
bool UPSPanelWidget::SetParam(const FString& Key, double Value)
{
	if (!Params.Contains(Key)) return false;
	Params.Add(Key, Value);
	ApplyConstrain();
	RefreshWidgets();
	Throttle.MarkDirty();
	return true;
}

// Current value of a parameter.
double UPSPanelWidget::GetParam(const FString& Key) const
{
	const double* V = Params.Find(Key);
	return V ? *V : 0.0;
}

// Button step (the sample: P[key] = clamp(P[key] + sign * step * 4, min, max)). Blocked while the preview runs and while the scene is baked.
void UPSPanelWidget::StepParam(int32 Index, int32 Sign)
{
	if (!Defs.IsValidIndex(Index)) return;
	if (Controller && Controller->bPreviewing) return;
	if (IsSceneBaked()) return;
	const FPSParamDef& D = Defs[Index];
	SetParam(D.Key, GetParam(D.Key) + Sign * D.Step * ButtonStepFactor);
}

// Slider drag: snap to the step and set; during the preview and while the scene is baked the user edit is dropped and the slider goes back to the value.
void UPSPanelWidget::UserSetSlider(int32 Index, float SliderValue)
{
	if (bSyncing || !Defs.IsValidIndex(Index)) return; // bSyncing: echo of our own SetValue (RefreshWidgets), not a user drag
	if ((Controller && Controller->bPreviewing) || IsSceneBaked()) { RefreshWidgets(); return; }
	const FPSParamDef& D = Defs[Index];
	SetParam(D.Key, Snap(D, SliderValue));
}

// The throttle step: when due, the current values go to the scene and the scene is redrawn (Scene->Rebuild constrains again and writes W back).
bool UPSPanelWidget::TickRebuild(double Now)
{
	Throttle.MinInterval = RebuildInterval;
	if (Controller && Controller->bPreviewing) { Throttle.bDirty = false; return false; } // the preview owns the scene: its rebuilds come from the controller (same 0.12 s throttle)
	if (IsSceneBaked()) { Throttle.bDirty = false; return false; } // the baked actors are the picture: nothing to redraw (a pending edit is dropped)
	if (!Throttle.ShouldRebuild(Now)) return false;
	if (!Scene) ResolveLinks();
	if (!Scene)
	{
		Throttle.bDirty = true; // nothing to draw into yet: try again after the interval, the value is not lost
		return false;
	}
	Scene->H = Params.FindRef(TEXT("H"));
	Scene->D = Params.FindRef(TEXT("D"));
	Scene->W = Params.FindRef(TEXT("W"));
	Scene->Rebuild();
	Params.Add(TEXT("W"), Scene->W);
	RebuildCount++;
	RefreshWidgets();
	RefreshStats();
	return true;
}

// Takes H / D / W from the scene (after the key R), constrains and refreshes. Nothing is rebuilt: the scene already shows these values.
void UPSPanelWidget::SyncFromScene()
{
	if (!Scene) return;
	Params.Add(TEXT("H"), Scene->H);
	Params.Add(TEXT("D"), Scene->D);
	Params.Add(TEXT("W"), Scene->W);
	ApplyConstrain();
	RefreshWidgets();
	RefreshStats();
}

// Key R or a preview rebuild reached the scene: the sliders follow (OnParamsReset / OnParamsChanged).
void UPSPanelWidget::OnControllerReset()
{
	SyncFromScene();
}

// Free camera (P): the mouse must look around, so the cursor is hidden and the panel is not clickable; any scripted view brings the cursor back.
void UPSPanelWidget::OnCameraMode(bool bScripted)
{
	APSPlayerController* PC = InputOwner.Get();
	if (!PC) PC = Cast<APSPlayerController>(GetOwningPlayer());
	if (PC) PC->SetUIInteractive(bScripted);
}

// Sliders and value labels from Params (the value is shown rounded, like the sample). SetValue broadcasts OnValueChanged, so the guard bSyncing blocks the echo.
void UPSPanelWidget::RefreshWidgets()
{
	TGuardValue<bool> Guard(bSyncing, true);
	for (int32 I = 0; I < Defs.Num(); I++)
	{
		const double V = Params.FindRef(Defs[I].Key);
		if (Sliders.IsValidIndex(I) && Sliders[I]) Sliders[I]->SetValue(static_cast<float>(V));
		if (ValueLabels.IsValidIndex(I) && ValueLabels[I]) ValueLabels[I]->SetText(FText::FromString(FString::FromInt(FMath::RoundToInt(V))));
	}
}

// "N parts · X ms[ · PREVIEW]"; a baked scene shows "... · BAKED" (the numbers are those of the last ISM rebuild).
FString UPSPanelWidget::MakeStatsText() const
{
	const int32 Parts = Scene ? Scene->LastPartCount : 0;
	const int32 Ms = Scene ? FMath::RoundToInt(Scene->LastRebuildMs) : 0;
	const TCHAR* Tag = TEXT("");
	if (IsSceneBaked()) Tag = TEXT("BAKED");
	else if (Controller && Controller->bPreviewing) Tag = TEXT("PREVIEW");
	return FString::Printf(TEXT("%d parts%s%d ms%s"), Parts, kStatsSeparator, Ms, Tag[0] ? *(FString(kStatsSeparator) + Tag) : TEXT(""));
}

// True when the linked scene is baked (Scene->bBaked): the panel then does nothing.
bool UPSPanelWidget::IsSceneBaked() const
{
	return Scene && Scene->bBaked;
}

// Disables the sliders and buttons while the scene is baked, enables them again after Unbake (written only when the state changes).
void UPSPanelWidget::RefreshEnabled()
{
	const bool bEnable = !IsSceneBaked();
	if (bEnable == bControlsEnabled) return;
	bControlsEnabled = bEnable;
	for (UPSParamSlider* S : Sliders) if (S) S->SetIsEnabled(bEnable);
	for (UPSStepButton* B : Buttons) if (B) B->SetIsEnabled(bEnable);
}

// A weather button (T13): Storm -> ToggleStorm (eased), Lightning -> Strike. Not blocked by the preview or the bake (the weather is not a scene parameter). Nothing to tune.
void UPSPanelWidget::PressWeather(EPSWeatherButton Kind)
{
	if (!Storm) ResolveLinks();
	if (!Storm) return;
	if (Kind == EPSWeatherButton::Storm) Storm->ToggleStorm();
	else Storm->Strike();
	RefreshWeather();
}

// "Storm: on" / "Storm: off" from the linked storm actor (off without one). Manually changeable: the wording.
FString UPSPanelWidget::MakeStormText() const
{
	return (Storm && Storm->bStormOn) ? FString(TEXT("Storm: on")) : FString(TEXT("Storm: off"));
}

// The weather row from the storm state: text, accent colour of the storm button while the storm is on (rewritten only when the state changed), buttons enabled
// (no storm actor -> both off; lightning only while the storm is on when the actor wants a storm for a strike). While the storm link is empty the links are looked up
// again on every call (a PS_Storm spawned after the panel, e.g. by the controller at game start, enables the buttons). Manually changeable: the colours (ButtonColor / AccentColor).
void UPSPanelWidget::RefreshWeather()
{
	if (WeatherButtons.Num() < 2) return;
	if (!Storm) ResolveLinks();
	const bool bOn = Storm && Storm->bStormOn;
	if (ShownStorm != (bOn ? 1 : 0))
	{
		ShownStorm = bOn ? 1 : 0;
		const FLinearColor Base = FLinearColor::FromSRGBColor(bOn ? AccentColor : ButtonColor);
		if (WeatherButtons[0]) WeatherButtons[0]->SetStyle(MakeButtonStyle(Base));
		if (StormButtonText) StormButtonText->SetText(FText::FromString(MakeStormText()));
	}
	const bool bHave = Storm != nullptr;
	const bool bStrike = bHave && (bOn || !Storm->bStrikeNeedsStorm);
	if (WeatherButtons[0] && WeatherButtons[0]->GetIsEnabled() != bHave) WeatherButtons[0]->SetIsEnabled(bHave);
	if (WeatherButtons[1] && WeatherButtons[1]->GetIsEnabled() != bStrike) WeatherButtons[1]->SetIsEnabled(bStrike);
}

// Storm button text (tests). Nothing to tune.
FString UPSPanelWidget::GetStormButtonText() const { return StormButtonText ? StormButtonText->GetText().ToString() : FString(); }

// Writes the statistics label when the text changed (and the enabled state of the controls and the weather row).
void UPSPanelWidget::RefreshStats()
{
	RefreshEnabled();
	RefreshWeather();
	if (!StatsText) return;
	const FString S = MakeStatsText();
	if (StatsText->GetText().ToString() != S) StatsText->SetText(FText::FromString(S));
}

// Title text (the scene name in capitals).
FString UPSPanelWidget::GetTitleText() const { return TitleText ? TitleText->GetText().ToString() : FString(); }
// Statistics label text.
FString UPSPanelWidget::GetStatsText() const { return StatsText ? StatsText->GetText().ToString() : FString(); }
// Value label text of a parameter.
FString UPSPanelWidget::GetValueText(int32 Index) const { return ValueLabels.IsValidIndex(Index) && ValueLabels[Index] ? ValueLabels[Index]->GetText().ToString() : FString(); }
