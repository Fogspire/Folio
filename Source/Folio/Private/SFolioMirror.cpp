#include "SFolioMirror.h"

#include "FolioDocumentHost.h"
#include "FolioThreading.h"
#include "SFolioCanvas.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/GarbageCollection.h"

namespace
{
	/**
	 * Holds off garbage collection off the game thread, where a frame may create textures and render
	 * targets. Taken before the RmlUi lock: a collection on the game thread destroys canvases, which takes
	 * that lock, so the other order deadlocks.
	 */
	struct FMirrorScope
	{
		FMirrorScope()
		{
			if (!IsInGameThread())
			{
				GC.Emplace();
			}
		}

		TOptional<FGCScopeGuard> GC;
	};
}

void SFolioMirror::Construct(const FArguments& InArgs)
{
	Source = InArgs._Source;
	OnTick = InArgs._OnTick;
	bTickDataModels = InArgs._TickDataModels;
}

void SFolioMirror::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioMirror::Tick);

	if (!Source.IsValid())
	{
		return;
	}

	FMirrorScope Scope;
	FOLIO_RML_SCOPE();
	OnTick.ExecuteIfBound();

	// The canvas polls its models itself on the game thread.
	if (bTickDataModels && !IsInGameThread())
	{
		Source->GetHost().TickDataModels();
	}

	Source->Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
}

int32 SFolioMirror::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& CullingRect,
	FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FWidgetStyle& InWidgetStyle,
	const bool bParentEnabled) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioMirror::OnPaint);

	if (!Source.IsValid())
	{
		return LayerId;
	}

	FMirrorScope Scope;
	FOLIO_RML_SCOPE();
	return Source->OnPaint(Args, AllottedGeometry, CullingRect, OutDrawElements, LayerId, InWidgetStyle,
		bParentEnabled);
}

FVector2D SFolioMirror::ComputeDesiredSize(const float LayoutScaleMultiplier) const
{
	return Source.IsValid() ? Source->ComputeDesiredSize(LayoutScaleMultiplier) : FVector2D::ZeroVector;
}
