// Size panel, see Public/UI/PSPanelWidget.h. Source of the behaviour: the panel, rebuild() and the dirty / 0.12 s throttle of
// adapters/roblox/src/client/main.client.ts and scene.constrain of packages/scene-well (W <= floor(2 * (D / 2 - 28.4))).
#include "UI/PSPanelWidget.h"

#include "Adapter/PSSceneActor.h"
#include "Scenes/PSWellSanctuary.h"
#include "View/PSGameMode.h"
#include "View/PSViewController.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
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
	// Text sizes (the sample: title 18 bold, text 15, statistics 13, buttons 20), button side and spacing, slate units. Manually changeable.
	constexpr int32 kTitleSize = 18;
	constexpr int32 kTextSize = 15;
	constexpr int32 kStatsSize = 13;
	constexpr int32 kButtonTextSize = 20;
	constexpr float kButtonSide = 32.f;
	constexpr float kValueWidth = 44.f;
	constexpr float kPanelPadding = 14.f;
	constexpr float kRowGap = 8.f;
	constexpr float kCornerRadius = 8.f;
	constexpr float kStatsTopPadding = 2.f;      // gap above the statistics line
	constexpr float kValueRightPadding = 8.f;    // gap between the value label and the - button
	constexpr float kPlusLeftPadding = 6.f;      // gap between the - and + buttons
	constexpr float kSliderTopPadding = 4.f;     // gap between the label line and the slider
	// Unicode: minus sign U+2212 for the button, middle dot U+00B7 in the statistics (the sample uses the same characters).
	const TCHAR* const kMinusText = TEXT("−");
	const TCHAR* const kPlusText = TEXT("+");
	const TCHAR* const kStatsSeparator = TEXT(" · ");

	// A text block with the given size, colour and weight.
	UTextBlock* MakeText(UWidgetTree* Tree, const FString& Text, int32 Size, const FLinearColor& Color, bool bBold)
	{
		UTextBlock* T = Tree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		T->SetText(FText::FromString(Text));
		FSlateFontInfo Font = T->GetFont();
		Font.Size = Size;
		if (bBold) Font.TypefaceFontName = FName(TEXT("Bold"));
		T->SetFont(Font);
		T->SetColorAndOpacity(FSlateColor(Color));
		return T;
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

// ---------------------------------------------------------------- panel

// Constructor: nothing to tune.
UPSPanelWidget::UPSPanelWidget(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
}

// Builds the tree: SizeBox(width) > Border(rounded, dark) > VerticalBox { title, statistics, per parameter { HBox { label, value, - , + }, slider } }.
// Slider min / max / step = ParamDef. Manually changeable: layout constants at the top of the file, colours and width on the widget.
void UPSPanelWidget::BuildUI()
{
	if (bBuilt || !WidgetTree) return;
	bBuilt = true;

	const FPSSceneDef& Def = PSWell::GetSceneDef();
	Defs = Def.Params;
	Params = PSDefaults(Def);
	const FLinearColor Text = FLinearColor::FromSRGBColor(TextColor);
	const FLinearColor Stats = FLinearColor::FromSRGBColor(StatsColor);
	const FLinearColor Btn = FLinearColor::FromSRGBColor(ButtonColor);
	const FLinearColor Accent = FLinearColor::FromSRGBColor(AccentColor);

	USizeBox* Root = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PanelRoot"));
	Root->SetWidthOverride(PanelWidth);
	UBorder* Back = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("PanelBack"));
	FSlateBrush Brush;
	Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
	Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	Brush.OutlineSettings.CornerRadii = FVector4(kCornerRadius, kCornerRadius, kCornerRadius, kCornerRadius);
	Brush.TintColor = FSlateColor(FLinearColor::FromSRGBColor(BackgroundColor));
	Back->SetBrush(Brush);
	Back->SetPadding(FMargin(kPanelPadding));
	Root->AddChild(Back);
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PanelColumn"));
	Back->SetContent(Column);

	TitleText = MakeText(WidgetTree, Def.Title.ToUpper(), kTitleSize, Text, true);
	Column->AddChild(TitleText);
	StatsText = MakeText(WidgetTree, FString(), kStatsSize, Stats, false);
	Cast<UVerticalBoxSlot>(Column->AddChild(StatsText))->SetPadding(FMargin(0.f, kStatsTopPadding, 0.f, kRowGap));

	Sliders.Reset();
	Buttons.Reset();
	ValueLabels.Reset();
	for (int32 I = 0; I < Defs.Num(); I++)
	{
		const FPSParamDef& D = Defs[I];
		UVerticalBox* Row = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
		Cast<UVerticalBoxSlot>(Column->AddChild(Row))->SetPadding(FMargin(0.f, kRowGap, 0.f, 0.f));
		UHorizontalBox* Line = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
		Row->AddChild(Line);

		UTextBlock* Label = MakeText(WidgetTree, D.Label, kTextSize, Text, false);
		UHorizontalBoxSlot* LS = Cast<UHorizontalBoxSlot>(Line->AddChild(Label));
		LS->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		LS->SetVerticalAlignment(VAlign_Center);

		UTextBlock* Value = MakeText(WidgetTree, FString(), kTextSize, Text, true);
		Value->SetMinDesiredWidth(kValueWidth);
		Value->SetJustification(ETextJustify::Right);
		UHorizontalBoxSlot* VS = Cast<UHorizontalBoxSlot>(Line->AddChild(Value));
		VS->SetVerticalAlignment(VAlign_Center);
		VS->SetPadding(FMargin(0.f, 0.f, kValueRightPadding, 0.f));
		ValueLabels.Add(Value);

		for (const int32 Sign : { -1, 1 })
		{
			UPSStepButton* B = WidgetTree->ConstructWidget<UPSStepButton>(UPSStepButton::StaticClass());
			B->ParamIndex = I;
			B->Sign = Sign;
			B->Panel = this;
			B->SetBackgroundColor(Btn);
			B->AddChild(MakeText(WidgetTree, Sign < 0 ? kMinusText : kPlusText, kButtonTextSize, Text, true));
			B->OnClicked.AddDynamic(B, &UPSStepButton::HandleClick);
			Buttons.Add(B);
			USizeBox* Side = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
			Side->SetWidthOverride(kButtonSide);
			Side->SetHeightOverride(kButtonSide);
			Side->AddChild(B);
			Cast<UHorizontalBoxSlot>(Line->AddChild(Side))->SetPadding(FMargin(Sign < 0 ? 0.f : kPlusLeftPadding, 0.f, 0.f, 0.f));
		}

		UPSParamSlider* S = WidgetTree->ConstructWidget<UPSParamSlider>(UPSParamSlider::StaticClass());
		S->ParamIndex = I;
		S->Panel = this;
		S->SetMinValue(static_cast<float>(D.Min));
		S->SetMaxValue(static_cast<float>(D.Max));
		S->SetStepSize(static_cast<float>(D.Step));
		S->MouseUsesStep = true; // the mouse drag snaps to the step too (UserSetSlider snaps again for exactness)
		S->SetValue(static_cast<float>(Params.FindRef(D.Key)));
		S->SetSliderBarColor(Btn);
		S->SetSliderHandleColor(Accent);
		S->OnValueChanged.AddDynamic(S, &UPSParamSlider::HandleValue);
		Cast<UVerticalBoxSlot>(Row->AddChild(S))->SetPadding(FMargin(0.f, kSliderTopPadding, 0.f, 0.f));
		Sliders.Add(S);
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

// Writes the statistics label when the text changed (and the enabled state of the controls).
void UPSPanelWidget::RefreshStats()
{
	RefreshEnabled();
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
