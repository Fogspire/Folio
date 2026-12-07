#include "FolioMarkerLayer.h"

#include "FolioDocumentHost.h"
#include "FolioInvalidation.h"
#include "FolioMarkerDocument.h"
#include "FolioModule.h"
#include "FolioRenderInterface.h"
#include "FolioSettings.h"
#include "FolioThreading.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

#include <RmlUi/Core/Context.h>

struct FFolioMarkerPaint
{
	FFolioRenderInterface::FPaintRecord Record;
};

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
