#include "BenchScreens.h"

#include "BenchModels.h"
#include "Blueprint/WidgetTree.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/GridPanel.h"
#include "Components/GridSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "FolioWidget.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
	FLinearColor Hex(const TCHAR* Text)
	{
		return FLinearColor(FColor::FromHex(Text));
	}

	/** Slate font sizes are points at 96 DPI; the recipes are written in pixels at 1080p. */
	FSlateFontInfo Font(const TCHAR* Typeface, const float Pixels)
	{
		static UFont* Roboto = LoadObject<UFont>(nullptr, TEXT("/Engine/EngineFonts/Roboto.Roboto"));
		return FSlateFontInfo(Roboto, FMath::RoundToInt(Pixels * 0.75f), FName(Typeface));
	}

	UTextBlock* Text(UWidgetTree* Tree, const TCHAR* Value, const FSlateFontInfo& InFont, const TCHAR* Colour)
	{
		UTextBlock* Block = Tree->ConstructWidget<UTextBlock>();
		Block->SetText(FText::FromString(Value));
		Block->SetFont(InFont);
		Block->SetColorAndOpacity(FSlateColor(Hex(Colour)));
		return Block;
	}

	UImage* Rounded(UWidgetTree* Tree, const FLinearColor& Colour, const float Radius)
	{
		UImage* Image = Tree->ConstructWidget<UImage>();
		Image->SetBrush(FSlateRoundedBoxBrush(Colour, Radius));
		return Image;
	}

	/** A width-by-one texture running between two colours, for the gradients UMG has no brush for. */
	UTexture2D* MakeGradient(const FColor From, const FColor To, const bool bVertical)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(BenchScreens::MakeGradient);

		constexpr int32 Steps = 256;
		UTexture2D* Texture = UTexture2D::CreateTransient(bVertical ? 1 : Steps, bVertical ? Steps : 1, PF_B8G8R8A8);
		Texture->SRGB = true;
		Texture->Filter = TF_Bilinear;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;

		FColor* Texels = static_cast<FColor*>(Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
		for (int32 Index = 0; Index < Steps; ++Index)
		{
			const float Alpha = float(Index) / float(Steps - 1);
			Texels[Index] = FColor(
				uint8(FMath::Lerp(float(From.R), float(To.R), Alpha)),
				uint8(FMath::Lerp(float(From.G), float(To.G), Alpha)),
				uint8(FMath::Lerp(float(From.B), float(To.B), Alpha)),
				uint8(FMath::Lerp(float(From.A), float(To.A), Alpha)));
		}
		Texture->GetPlatformData()->Mips[0].BulkData.Unlock();
		Texture->UpdateResource();
		return Texture;
	}

	UImage* GradientImage(UWidgetTree* Tree, UTexture2D* Texture)
	{
		UImage* Image = Tree->ConstructWidget<UImage>();
		FSlateBrush Brush;
		Brush.SetResourceObject(Texture);
		Brush.DrawAs = ESlateBrushDrawType::Image;
		Image->SetBrush(Brush);
		return Image;
	}
}

// --- Folio -----------------------------------------------------------------------------------------

void UBenchFolioScreen::NativeOnInitialized()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BenchFolioScreen::NativeOnInitialized);

	Super::NativeOnInitialized();
	Document = WidgetTree->ConstructWidget<UFolioWidget>();
	WidgetTree->RootWidget = Document;
}

void UBenchFolioScreen::Setup(const FString& DocumentPath, const FString& ModelName, UObject* Model,
	const bool bInteractive, const EFolioUpdateThread UpdateThread)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BenchFolioScreen::Setup);

	Document->bInteractive = bInteractive;
	Document->UpdateThread = UpdateThread;
	if (Model)
	{
		Document->BindViewModel(ModelName, Model, /*bPollEveryFrame*/ true);
	}
	Document->DocumentPath = FFolioDocumentPath(DocumentPath);
}

// --- UMG pause -------------------------------------------------------------------------------------

void UBenchUmgPause::NativeOnInitialized()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BenchUmgPause::NativeOnInitialized);

	Super::NativeOnInitialized();

	UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>();
	WidgetTree->RootWidget = Root;

	// The scrim, heavier on the panel side.
	UTexture2D* Shade = MakeGradient(FColor(10, 10, 14, 0xd9), FColor(10, 10, 14, 0x59), false);
	Gradients.Add(Shade);
	UCanvasPanelSlot* ShadeSlot = Root->AddChildToCanvas(GradientImage(WidgetTree, Shade));
	ShadeSlot->SetAnchors(FAnchors(0, 0, 1, 1));
	ShadeSlot->SetOffsets(FMargin(0));

	// The panel: rounded, outlined, lit from the top.
	UBorder* Panel = WidgetTree->ConstructWidget<UBorder>();
	Panel->SetBrush(FSlateRoundedBoxBrush(Hex(TEXT("1f1f28")), 12.0f, Hex(TEXT("3a3a48")), 1.0f));
	Panel->SetPadding(FMargin(0));
	UCanvasPanelSlot* PanelSlot = Root->AddChildToCanvas(Panel);
	PanelSlot->SetAnchors(FAnchors(0, 0.5f));
	PanelSlot->SetAlignment(FVector2D(0, 0.5));
	PanelSlot->SetPosition(FVector2D(96, 0));
	PanelSlot->SetSize(FVector2D(520, 0));
	PanelSlot->SetAutoSize(true);

	UOverlay* PanelLayers = WidgetTree->ConstructWidget<UOverlay>();
	Panel->SetContent(PanelLayers);

	UTexture2D* Lit = MakeGradient(FColor(255, 255, 255, 0x0f), FColor(255, 255, 255, 0), true);
	Gradients.Add(Lit);
	UOverlaySlot* LitSlot = PanelLayers->AddChildToOverlay(GradientImage(WidgetTree, Lit));
	LitSlot->SetHorizontalAlignment(HAlign_Fill);
	LitSlot->SetVerticalAlignment(VAlign_Fill);

	USizeBox* Width = WidgetTree->ConstructWidget<USizeBox>();
	Width->SetWidthOverride(520);
	PanelLayers->AddChildToOverlay(Width);

	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>();
	Width->SetContent(Column);

	// Head: the title and the accent rule under it.
	UVerticalBox* Head = WidgetTree->ConstructWidget<UVerticalBox>();
	Column->AddChildToVerticalBox(Head)->SetPadding(FMargin(40, 44, 40, 28));
	Head->AddChildToVerticalBox(Text(WidgetTree, TEXT("Paused"), Font(TEXT("Bold"), 60), TEXT("e8e8f0")));
	USizeBox* RuleBox = WidgetTree->ConstructWidget<USizeBox>();
	RuleBox->SetWidthOverride(56);
	RuleBox->SetHeightOverride(4);
	RuleBox->SetContent(Rounded(WidgetTree, Hex(TEXT("f0c674")), 2.0f));
	UVerticalBoxSlot* RuleSlot = Head->AddChildToVerticalBox(RuleBox);
	RuleSlot->SetPadding(FMargin(0, 20, 0, 0));
	RuleSlot->SetHorizontalAlignment(HAlign_Left);

	// The menu. The first item is focused: accent bar, wash and a step to the right.
	UTexture2D* Wash = MakeGradient(FColor(0xf0, 0xc6, 0x74, 0x40), FColor(0xf0, 0xc6, 0x74, 0), false);
	Gradients.Add(Wash);
	const TCHAR* const Labels[] = { TEXT("Resume"), TEXT("Settings"), TEXT("Restart Checkpoint"), TEXT("Quit to Menu") };
	UVerticalBox* Menu = WidgetTree->ConstructWidget<UVerticalBox>();
	Column->AddChildToVerticalBox(Menu)->SetPadding(FMargin(0, 0, 40, 36));
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const bool bFocused = Index == 0;
		const bool bQuiet = Index == 3;

		UOverlay* Item = WidgetTree->ConstructWidget<UOverlay>();
		UVerticalBoxSlot* ItemSlot = Menu->AddChildToVerticalBox(Item);
		ItemSlot->SetPadding(FMargin(0, Index == 0 ? 0 : (bQuiet ? 26 : 6), 0, 0));

		if (bFocused)
		{
			UOverlaySlot* WashSlot = Item->AddChildToOverlay(GradientImage(WidgetTree, Wash));
			WashSlot->SetHorizontalAlignment(HAlign_Fill);
			WashSlot->SetVerticalAlignment(VAlign_Fill);

			USizeBox* Bar = WidgetTree->ConstructWidget<USizeBox>();
			Bar->SetWidthOverride(4);
			UImage* BarFill = WidgetTree->ConstructWidget<UImage>();
			BarFill->SetColorAndOpacity(Hex(TEXT("f0c674")));
			Bar->SetContent(BarFill);
			UOverlaySlot* BarSlot = Item->AddChildToOverlay(Bar);
			BarSlot->SetHorizontalAlignment(HAlign_Left);
			BarSlot->SetVerticalAlignment(VAlign_Fill);
			Item->SetRenderTranslation(FVector2D(10, 0));
		}

		UTextBlock* Label = Text(WidgetTree, Labels[Index],
			bQuiet ? Font(TEXT("Regular"), 22) : Font(TEXT("Bold"), 28),
			bFocused ? TEXT("ffffff") : TEXT("a8a8b8"));
		UOverlaySlot* LabelSlot = Item->AddChildToOverlay(Label);
		LabelSlot->SetPadding(FMargin(40, 16, 28, 16));
	}

	// Footer: two key prompts on a sunken strip.
	UBorder* Foot = WidgetTree->ConstructWidget<UBorder>();
	Foot->SetBrush(FSlateRoundedBoxBrush(Hex(TEXT("0e0e13")), FVector4(0, 0, 12, 12), Hex(TEXT("3a3a48")), 1.0f));
	Foot->SetPadding(FMargin(40, 20));
	Column->AddChildToVerticalBox(Foot);
	UHorizontalBox* Prompts = WidgetTree->ConstructWidget<UHorizontalBox>();
	Foot->SetContent(Prompts);
	const TCHAR* const Keys[][2] = { { TEXT("Enter"), TEXT("Select") }, { TEXT("Esc"), TEXT("Resume") } };
	for (int32 Index = 0; Index < 2; ++Index)
	{
		UBorder* Cap = WidgetTree->ConstructWidget<UBorder>();
		Cap->SetBrush(FSlateRoundedBoxBrush(Hex(TEXT("e8e8f0")), 7.0f, Hex(TEXT("8d8da0")), 2.0f));
		Cap->SetPadding(FMargin(10, 2, 10, 4));
		Cap->SetContent(Text(WidgetTree, Keys[Index][0], Font(TEXT("Bold"), 15), TEXT("14141c")));
		UHorizontalBoxSlot* CapSlot = Prompts->AddChildToHorizontalBox(Cap);
		CapSlot->SetPadding(FMargin(Index == 0 ? 0 : 28, 0, 8, 0));
		CapSlot->SetVerticalAlignment(VAlign_Center);

		UHorizontalBoxSlot* LabelSlot = Prompts->AddChildToHorizontalBox(
			Text(WidgetTree, Keys[Index][1], Font(TEXT("Regular"), 18), TEXT("c8c8d4")));
		LabelSlot->SetVerticalAlignment(VAlign_Center);
	}
}

// --- UMG party frames ------------------------------------------------------------------------------

void UBenchUmgParty::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	WidgetTree->RootWidget = WidgetTree->ConstructWidget<UCanvasPanel>();
}

void UBenchUmgParty::Setup(UBenchPartyModel* InModel, const bool bInTween)
{
	Model = InModel;
	bTween = bInTween;
	Build();
	Apply();
}

void UBenchUmgParty::Build()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BenchUmgParty::Build);

	UCanvasPanel* Root = Cast<UCanvasPanel>(WidgetTree->RootWidget);
	UGridPanel* Grid = WidgetTree->ConstructWidget<UGridPanel>();
	UCanvasPanelSlot* GridSlot = Root->AddChildToCanvas(Grid);
	GridSlot->SetPosition(FVector2D(12, 12));
	GridSlot->SetAutoSize(true);

	constexpr float FrameWidth = 176.0f;
	constexpr float BarWidth = FrameWidth - 16.0f;

	Members.SetNum(Model->Members.Num());
	for (int32 Index = 0; Index < Model->Members.Num(); ++Index)
	{
		const FBenchPartyMember& Data = Model->Members[Index];
		FBenchUmgMember& Out = Members[Index];

		const bool bAlive = Data.State == TEXT("alive");
		const bool bFar = bAlive && !Data.bInRange;
		const bool bDim = bFar || Data.State == TEXT("offline");

		UBorder* Frame = WidgetTree->ConstructWidget<UBorder>();
		const FLinearColor Edge = Data.bTarget ? Hex(TEXT("e8e8f0")) : FLinearColor::Transparent;
		Frame->SetBrush(FSlateRoundedBoxBrush(Hex(TEXT("121218e6")), 6.0f, Edge, 2.0f));
		Frame->SetPadding(FMargin(8, 6));
		UGridSlot* FrameSlot = Grid->AddChildToGrid(Frame, Index / 5, Index % 5);
		FrameSlot->SetPadding(FMargin(0, 0, 8, 8));

		USizeBox* Width = WidgetTree->ConstructWidget<USizeBox>();
		Width->SetWidthOverride(BarWidth);
		Frame->SetContent(Width);
		UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>();
		Width->SetContent(Column);

		// Top row: role mark, name, value.
		USizeBox* TopHeight = WidgetTree->ConstructWidget<USizeBox>();
		TopHeight->SetMinDesiredHeight(22);
		UHorizontalBox* Top = WidgetTree->ConstructWidget<UHorizontalBox>();
		TopHeight->SetContent(Top);
		Column->AddChildToVerticalBox(TopHeight);

		USizeBox* RoleBox = WidgetTree->ConstructWidget<USizeBox>();
		RoleBox->SetWidthOverride(16);
		RoleBox->SetHeightOverride(16);
		RoleBox->SetContent(Rounded(WidgetTree, Hex(bDim ? TEXT("6a6a78") : TEXT("c8c8d4")), 3.0f));
		UHorizontalBoxSlot* RoleSlot = Top->AddChildToHorizontalBox(RoleBox);
		RoleSlot->SetPadding(FMargin(0, 0, 6, 0));
		RoleSlot->SetVerticalAlignment(VAlign_Center);

		UTextBlock* Name = Text(WidgetTree, *Data.Name, Font(TEXT("Bold"), 15), bDim ? TEXT("8a8a99") : TEXT("e8e8f0"));
		Name->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
		UHorizontalBoxSlot* NameSlot = Top->AddChildToHorizontalBox(Name);
		NameSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		NameSlot->SetVerticalAlignment(VAlign_Center);

		const TCHAR* ValueColour = Data.State == TEXT("dead") ? TEXT("ff8a82") : bDim ? TEXT("8a8a99") : TEXT("c8c8d4");
		const TCHAR* ValueText = Data.State == TEXT("dead") ? TEXT("Dead") : Data.State == TEXT("offline") ? TEXT("Offline") : TEXT("");
		Out.Value = Text(WidgetTree, ValueText, Font(TEXT("Bold"), 14), ValueColour);
		UHorizontalBoxSlot* ValueSlot = Top->AddChildToHorizontalBox(Out.Value);
		ValueSlot->SetPadding(FMargin(6, 0, 0, 0));
		ValueSlot->SetVerticalAlignment(VAlign_Center);

		// Health: track, fill, and the incoming heal starting where the fill ends.
		const TCHAR* Track = Data.State == TEXT("dead") ? TEXT("3a1f22") : Data.State == TEXT("offline") ? TEXT("26262e") : TEXT("2a2a33");
		USizeBox* HealthBox = WidgetTree->ConstructWidget<USizeBox>();
		HealthBox->SetHeightOverride(14);
		UOverlay* Health = WidgetTree->ConstructWidget<UOverlay>();
		Health->SetClipping(EWidgetClipping::ClipToBounds);
		HealthBox->SetContent(Health);
		Column->AddChildToVerticalBox(HealthBox)->SetPadding(FMargin(0, 3, 0, 0));

		auto AddFill = [this](UOverlay* Parent, const FLinearColor& Colour, const float Radius)
		{
			UImage* Fill = Rounded(WidgetTree, Colour, Radius);
			UOverlaySlot* FillSlot = Parent->AddChildToOverlay(Fill);
			FillSlot->SetHorizontalAlignment(HAlign_Fill);
			FillSlot->SetVerticalAlignment(VAlign_Fill);
			Fill->SetRenderTransformPivot(FVector2D(0, 0.5));
			return Fill;
		};
		AddFill(Health, Hex(Track), 3.0f);
		// Rounded like their track. The recipe clips its fills to the track's rounded shape, which UMG cannot do without a
		// material, so this is the nearest a C++ UMG HUD gets: the ends round as the track's do.
		Out.HealthFill = AddFill(Health, Hex(bFar ? TEXT("2f5a39") : TEXT("3fae55")), 3.0f);
		Out.Incoming = AddFill(Health, Hex(bFar ? TEXT("46624c") : TEXT("9be3a8")), 3.0f);
		Out.Incoming->SetVisibility(bAlive ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);

		// Resource.
		const TCHAR* ResourceColour = Data.ResourceKind == TEXT("energy") ? (bFar ? TEXT("6a6236") : TEXT("f2d24b"))
			: Data.ResourceKind == TEXT("rage") ? (bFar ? TEXT("6a3337") : TEXT("e0424a"))
			: (bFar ? TEXT("34466a") : TEXT("4f8dff"));
		USizeBox* ResourceBox = WidgetTree->ConstructWidget<USizeBox>();
		ResourceBox->SetHeightOverride(5);
		UOverlay* Resource = WidgetTree->ConstructWidget<UOverlay>();
		Resource->SetClipping(EWidgetClipping::ClipToBounds);
		ResourceBox->SetContent(Resource);
		Column->AddChildToVerticalBox(ResourceBox)->SetPadding(FMargin(0, 3, 0, 0));
		AddFill(Resource, Hex(TEXT("2a2a33")), 2.0f);
		Out.ResourceFill = AddFill(Resource, Hex(ResourceColour), 2.0f);
	}

	bBuilt = true;
}

namespace
{
	/**
	 * A tween restarted whenever its target moves, from wherever it is shown now: what a CSS transition does when
	 * the property changes mid-flight, and what a UMG widget easing a bar in its tick does.
	 */
	float StepTween(FBenchUmgTween& Tween, const float Target, const float DeltaSeconds)
	{
		constexpr float Duration = 0.15f;
		if (Target != Tween.To)
		{
			Tween.From = Tween.Shown;
			Tween.To = Target;
			Tween.Elapsed = 0.0f;
		}
		Tween.Elapsed = FMath::Min(Tween.Elapsed + DeltaSeconds, Duration);
		const float Alpha = Tween.Elapsed / Duration;
		const float Eased = 1.0f - FMath::Pow(1.0f - Alpha, 3.0f);
		Tween.Shown = FMath::Lerp(Tween.From, Tween.To, Eased);
		return Tween.Shown;
	}
}

void UBenchUmgParty::Apply(const float DeltaSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BenchUmgParty::Apply);

	if (!bBuilt)
	{
		return;
	}

	constexpr float BarWidth = 176.0f - 16.0f;
	for (int32 Index = 0; Index < Members.Num(); ++Index)
	{
		const FBenchPartyMember& Data = Model->Members[Index];
		FBenchUmgMember& Out = Members[Index];

		const float Health = bTween ? StepTween(Out.Health, Data.Health, DeltaSeconds) : Data.Health;
		Out.HealthFill->SetRenderScale(FVector2D(Health, 1.0));

		FWidgetTransform Heal;
		Heal.Translation = FVector2D(Data.Health * BarWidth, 0.0);
		Heal.Scale = FVector2D(Data.Incoming, 1.0);
		Out.Incoming->SetRenderTransform(Heal);

		const float ResourceTarget = Data.State == TEXT("alive") ? Data.Resource : 0.0f;
		const float Resource = bTween ? StepTween(Out.Resource, ResourceTarget, DeltaSeconds) : ResourceTarget;
		Out.ResourceFill->SetRenderScale(FVector2D(Resource, 1.0));

		// Only on change, the way a careful UMG HUD does it: SetText invalidates layout every time.
		if (Data.State == TEXT("alive") && Out.ShownText != Data.HealthText)
		{
			Out.ShownText = Data.HealthText;
			Out.Value->SetText(FText::FromString(Data.HealthText));
		}
	}
}
