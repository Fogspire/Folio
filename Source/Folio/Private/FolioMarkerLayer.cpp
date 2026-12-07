#include "FolioMarkerLayer.h"

#include "FolioDocumentHost.h"
#include "FolioInvalidation.h"
#include "FolioMarkerDocument.h"
#include "FolioModule.h"
#include "FolioRenderInterface.h"
#include "FolioScreenElement.h"
#include "FolioSettings.h"
#include "FolioThreading.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

#include <RmlUi/Core/Context.h>

struct FFolioMarkerPaint
{
	FFolioRenderInterface::FPaintRecord Record;

	/** folio.Paint.SingleElement: the marker's draws in window space, and what they were placed for. */
	Folio::FScreenDrawsPtr Placed;
	uint64 PlacedRevision = 0;
	FSlateRenderTransform PlacedTransform;
	FIntPoint PlacedSize = FIntPoint::ZeroValue;
	float PlacedOpacity = -1.0f;
	int32 LossyCount = 0;
};

namespace
{
	/** Exact, where FSlateRenderTransform's own == allows a small difference. */
	bool IsSameMarkerTransform(const FSlateRenderTransform& Left, const FSlateRenderTransform& Right)
	{
		float A0, A1, A2, A3, B0, B1, B2, B3;
		Left.GetMatrix().GetMatrix(A0, A1, A2, A3);
		Right.GetMatrix().GetMatrix(B0, B1, B2, B3);
		return A0 == B0 && A1 == B1 && A2 == B2 && A3 == B3 && Left.GetTranslation() == Right.GetTranslation();
	}
}

TSharedPtr<SFolioMarkerLayer> FFolioMarkerLayer::Layer;
TWeakObjectPtr<UWorld> FFolioMarkerLayer::AttachedTo;

void SFolioMarkerLayer::Construct(const FArguments&)
{
	// Nothing here takes input: a marker is a label on the world, and letting one swallow a click
	// under the cursor would be a bug that only appears when a nameplate happens to be in the way.
	SetVisibility(EVisibility::HitTestInvisible);
	SetCanTick(false);
}

int32 SFolioMarkerLayer::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	const FSlateRect& CullingRect, FSlateWindowElementList& OutDrawElements, const int32 LayerId,
	const FWidgetStyle& InWidgetStyle, const bool bParentEnabled) const
{
	FOLIO_RML_SCOPE();

	const UWorld* Painting = World.Get();
	if (!Painting)
	{
		return LayerId;
	}

	FFolioRenderInterface* Renderer = FFolioModule::Get().GetRenderInterface();
	if (!Renderer)
	{
		return LayerId;
	}

	// Gathered rather than painted straight from the live list, because the paint order is the sort
	// order and registration order is arbitrary.
	TArray<const UFolioMarkerDocument::FPlacement*> Visible;
	Visible.Reserve(UFolioMarkerDocument::GetLive().Num());

	for (const UFolioMarkerDocument* Marker : UFolioMarkerDocument::GetLive())
	{
		if (!Marker || Marker->GetWorld() != Painting)
		{
			continue;
		}

		if (const UFolioMarkerDocument::FPlacement* Placement = Marker->GetPlacement())
		{
			if (Placement->Host && Placement->Host->GetContext())
			{
				Visible.Add(Placement);
			}
		}
	}

	Visible.StableSort([](const UFolioMarkerDocument::FPlacement& A, const UFolioMarkerDocument::FPlacement& B)
	{
		return A.SortOrder < B.SortOrder;
	});

	int32 Highest = LayerId;

	static const IConsoleVariable* Replay = IConsoleManager::Get().FindConsoleVariable(TEXT("folio.Paint.Replay"));
	const bool bReplay = Folio::InvalidationEnabled() && (!Replay || Replay->GetBool());

	static const IConsoleVariable* Single = IConsoleManager::Get().FindConsoleVariable(TEXT("folio.Paint.SingleElement"));
	if (Single && Single->GetBool() && IsInGameThread()
		&& PaintSingleElement(Visible, AllottedGeometry, CullingRect, OutDrawElements, LayerId, bReplay))
	{
		return LayerId;
	}

	for (const UFolioMarkerDocument::FPlacement* Placement : Visible)
	{
		// The document is laid out at its authored size and placed by a transform, rather than laid
		// out at its scaled size. A scaled layout would reflow the text at every distance, so a
		// nameplate would rewrap as the player walked towards it.
		const FGeometry Marker = AllottedGeometry.MakeChild(
			FVector2f(Placement->Size),
			FSlateLayoutTransform(Placement->Scale, FVector2f(Placement->Position)));

		const FIntPoint ContextSize(
			FMath::Max(1, FMath::RoundToInt(Placement->Size.X)),
			FMath::Max(1, FMath::RoundToInt(Placement->Size.Y)));

		if (!Placement->Paint.IsValid())
		{
			Placement->Paint = MakeShared<FFolioMarkerPaint>();
		}

		// A marker that has not updated, standing where it stood, is the picture it was last frame.
		const uint64 Revision = Placement->Host->GetRenderRevision();
		int32 MarkerHighest;
		if (bReplay && Renderer->CanReplay(Placement->Paint->Record, Revision, Marker, ContextSize, Placement->Opacity))
		{
			MarkerHighest = Renderer->ReplayPaint(Placement->Paint->Record, OutDrawElements, Highest);
		}
		else
		{
			Renderer->BeginFrame(OutDrawElements, Marker, Highest, ContextSize, Placement->Opacity);
			const bool bSettling = Placement->Paint->Record.LastPaintRevision == Revision;
			Renderer->RecordPaint(bSettling ? &Placement->Paint->Record : nullptr, Revision);
			Placement->Host->GetContext()->Render();
			Renderer->EndFrame();
			MarkerHighest = Renderer->GetMaxLayerId();
		}
		Placement->Paint->Record.LastPaintRevision = Revision;

		// One above the last, so the next marker cannot interleave with this one. Sharing a layer
		// would let two overlapping plates draw through each other in geometry order.
		Highest = FMath::Max(Highest, MarkerHighest) + 1;
	}

	return Highest;
}

bool SFolioMarkerLayer::PaintSingleElement(TConstArrayView<const UFolioMarkerDocument::FPlacement*> Visible,
	const FGeometry& AllottedGeometry, const FSlateRect& CullingRect, FSlateWindowElementList& OutDrawElements,
	const int32 LayerId, const bool bReplay) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Folio_MarkersSingleElement);

	FFolioRenderInterface* Renderer = FFolioModule::Get().GetRenderInterface();
	TArray<Folio::FScreenDrawsPtr> Lists;
	Lists.Reserve(Visible.Num());

	for (const UFolioMarkerDocument::FPlacement* Placement : Visible)
	{
		const FGeometry Marker = AllottedGeometry.MakeChild(
			FVector2f(Placement->Size),
			FSlateLayoutTransform(Placement->Scale, FVector2f(Placement->Position)));
		const FSlateRenderTransform& ToWindow = Marker.GetAccumulatedRenderTransform();
		float A, B, C, D;
		ToWindow.GetMatrix().GetMatrix(A, B, C, D);
		if (B != 0.0f || C != 0.0f)
		{
			return false;
		}

		const FIntPoint ContextSize(
			FMath::Max(1, FMath::RoundToInt(Placement->Size.X)),
			FMath::Max(1, FMath::RoundToInt(Placement->Size.Y)));

		if (!Placement->Paint.IsValid())
		{
			Placement->Paint = MakeShared<FFolioMarkerPaint>();
		}
		FFolioMarkerPaint& Paint = *Placement->Paint;
		if (Paint.LossyCount >= 3)
		{
			return false;
		}

		const uint64 Revision = Placement->Host->GetRenderRevision();
		const bool bReuse = bReplay && Paint.Placed.IsValid() && Paint.PlacedRevision == Revision
			&& Paint.PlacedSize == ContextSize && Paint.PlacedOpacity == Placement->Opacity
			&& IsSameMarkerTransform(Paint.PlacedTransform, ToWindow);
		if (!bReuse)
		{
			FFolioDrawList List;
			List.SetDecodeSrgb(false);
			Renderer->BeginRecording(List, ContextSize, /*bQuiet*/ true);
			Placement->Host->GetContext()->Render();
			const bool bLossy = Renderer->WasRecordingLossy();
			Renderer->EndFrame();

			// The whole layer goes back to the per-draw path, which draws what this recording could not hold.
			if (bLossy)
			{
				++Paint.LossyCount;
				Paint.Placed.Reset();
				return false;
			}
			Paint.LossyCount = 0;

			Folio::PlaceDraws(List.GetDraws(), FVector2f(A, D), FVector2f(ToWindow.GetTranslation()), Placement->Opacity);
			Paint.Placed = MakeShared<const TArray<FFolioDraw>, ESPMode::ThreadSafe>(MoveTemp(List.GetDraws()));
			Paint.PlacedRevision = Revision;
			Paint.PlacedSize = ContextSize;
			Paint.PlacedOpacity = Placement->Opacity;
			Paint.PlacedTransform = ToWindow;
		}
		Lists.Add(Paint.Placed);
	}

	// The per-draw record is stale once this path has drawn instead of it.
	for (const UFolioMarkerDocument::FPlacement* Placement : Visible)
	{
		Placement->Paint->Record.bValid = false;
	}

	TSharedPtr<ICustomSlateElement, ESPMode::ThreadSafe> Element = MakeShared<Folio::FScreenElement, ESPMode::ThreadSafe>(
		MoveTemp(Lists), FVector2f(1.0f, 1.0f), FVector2f::ZeroVector, CullingRect);
	Folio::HoldScreenElement(Element);
	FSlateDrawElement::MakeCustom(OutDrawElements, LayerId, Element);
	return true;
}

void FFolioMarkerLayer::EnsureAttached(const UWorld* World)
{
	if (!World || !World->IsGameWorld())
	{
		return;
	}

	UGameViewportClient* Viewport = World->GetGameViewport();
	if (!Viewport)
	{
		return;
	}

	if (Layer.IsValid() && AttachedTo.Get() == World)
	{
		return;
	}

	Detach();

	Layer = SNew(SFolioMarkerLayer);
	Layer->SetWorld(const_cast<UWorld*>(World));
	AttachedTo = const_cast<UWorld*>(World);

	Viewport->AddViewportWidgetContent(Layer.ToSharedRef(), GetDefault<UFolioSettings>()->MarkerLayerZOrder);
}

void FFolioMarkerLayer::Detach()
{
	if (!Layer.IsValid())
	{
		return;
	}

	if (const UWorld* World = AttachedTo.Get())
	{
		if (UGameViewportClient* Viewport = World->GetGameViewport())
		{
			Viewport->RemoveViewportWidgetContent(Layer.ToSharedRef());
		}
	}

	Layer.Reset();
	AttachedTo.Reset();
}
