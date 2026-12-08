#include "FolioScreenElement.h"

#include "FolioLayerStack.h"

#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RenderGraphBuilder.h"
#include "RenderUtils.h"
#include "RHIStaticStates.h"
#include "GlobalRenderResources.h"

namespace
{
	TArray<TPair<uint64, TSharedPtr<Folio::FScreenElement, ESPMode::ThreadSafe>>> HeldScreenElements;

	/**
	 * Released recordings' draws, kept for their arrays' capacity: one list per busy document a frame, and one per
	 * changing marker, so a hundred nameplates need a hundred. Held to a byte budget rather than a count.
	 */
	TArray<TPair<TArray<FFolioDraw>, SIZE_T>> RecycledDraws;
	SIZE_T RecycledBytes = 0;
	constexpr SIZE_T MaxRecycledBytes = 4 * 1024 * 1024;

	SIZE_T DrawsBytes(const TArray<FFolioDraw>& Draws)
	{
		SIZE_T Bytes = Draws.GetAllocatedSize();
		for (const FFolioDraw& Draw : Draws)
		{
			Bytes += Draw.Vertices.GetAllocatedSize() + Draw.Indices.GetAllocatedSize();
		}
		return Bytes;
	}

	TAutoConsoleVariable<bool> CVarPaintSingleElement(
		TEXT("folio.Paint.SingleElement"), true,
		TEXT("Records each screen document, and the markers together, and hands Slate one element that draws them on "
			"the render thread, instead of one element per draw. Off draws through one Slate element per draw."),
		ECVF_Default);
}

bool Folio::IsSingleElementEnabled()
{
	static const IConsoleVariable* HdrOutput = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.EnableHDROutput"));
	return CVarPaintSingleElement.GetValueOnGameThread() && !(HdrOutput && HdrOutput->GetInt() != 0);
}

Folio::FScreenElement::FScreenElement(TArray<FScreenDrawsPtr>&& InLists, const FVector2f InScale, const FVector2f InOffset,
	const FSlateRect& InClip)
	: Lists(MoveTemp(InLists)), Scale(InScale), Offset(InOffset), Clip(InClip)
{
	for (const FScreenDrawsPtr& List : Lists)
	{
		for (const FFolioDraw& Draw : *List)
		{
			Draws.Add(&Draw);
			bNeedsStencil = bNeedsStencil || Draw.bMasked
				|| (Draw.Kind != FFolioDraw::EKind::Geometry && Draw.Kind != FFolioDraw::EKind::Field);
		}
	}
}

void Folio::FScreenElement::Draw_RenderThread(FRDGBuilder& GraphBuilder, const FDrawPassInputs& Inputs)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Folio_ScreenElement);

	FRDGTextureRef Output = Inputs.OutputTexture;
	if (!Output || Draws.IsEmpty())
	{
		return;
	}

	const FIntPoint Size = Output->Desc.Extent;
	const FVector2f At = Offset + Inputs.ElementsOffset;
	FIntRect Bounds(FMath::FloorToInt(Clip.Left + Inputs.ElementsOffset.X), FMath::FloorToInt(Clip.Top + Inputs.ElementsOffset.Y),
		FMath::CeilToInt(Clip.Right + Inputs.ElementsOffset.X), FMath::CeilToInt(Clip.Bottom + Inputs.ElementsOffset.Y));
	Bounds.Clip(FIntRect(FIntPoint::ZeroValue, Size));
	if (Bounds.Area() <= 0)
	{
		return;
	}

	FFolioUIParameters* Parameters = GraphBuilder.AllocParameters<FFolioUIParameters>();
	Parameters->UISampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Parameters->UITexture = GWhiteTexture->TextureRHI;
	Parameters->ClipTransform = FVector4f(2.0f * Scale.X / Size.X, -2.0f * Scale.Y / Size.Y,
		2.0f * At.X / Size.X - 1.0f, 1.0f - 2.0f * At.Y / Size.Y);
	Parameters->RenderTargets[0] = FRenderTargetBinding(Output, ERenderTargetLoadAction::ELoad);
	if (bNeedsStencil)
	{
		const FRDGTextureDesc StencilDesc = FRDGTextureDesc::Create2D(Size, PF_DepthStencil,
			FClearValueBinding::DepthZero, TexCreate_DepthStencilTargetable);
		FRDGTextureRef Stencil = GraphBuilder.CreateTexture(StencilDesc, TEXT("FolioScreenStencil"));
		Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(Stencil,
			ERenderTargetLoadAction::ENoAction, ERenderTargetLoadAction::EClear,
			FExclusiveDepthStencil::DepthNop_StencilWrite);
	}

	GraphBuilder.AddPass(RDG_EVENT_NAME("FolioScreen"), Parameters, ERDGPassFlags::Raster | ERDGPassFlags::NeverCull,
		[Parameters, Size, At, Bounds, Scale = Scale, Draws = &Draws](FRHICommandList& RHICmdList)
		{
			Folio::DrawRecorded(RHICmdList, *Parameters, *Draws, FIntRect(FIntPoint::ZeroValue, Size), Scale, At, Bounds,
				/*bAlwaysScissor*/ true, /*bSequentialMasks*/ true, /*bSlateGamma*/ true);
		});
}

void Folio::FScreenElement::ReleaseDraws()
{
	for (FScreenDrawsPtr& List : Lists)
	{
		// Unique means nothing reads these draws any more: no marker keeps them and the render thread is done.
		if (List.IsUnique())
		{
			const SIZE_T Bytes = DrawsBytes(*List);
			if (RecycledBytes + Bytes <= MaxRecycledBytes)
			{
				RecycledBytes += Bytes;
				RecycledDraws.Emplace(MoveTemp(*List), Bytes);
			}
		}
	}
	Lists.Reset();
	Draws.Reset();
}

TArray<FFolioDraw> Folio::TakeRecycledDraws()
{
	check(IsInGameThread());
	if (RecycledDraws.IsEmpty())
	{
		return TArray<FFolioDraw>();
	}
	TPair<TArray<FFolioDraw>, SIZE_T> Taken = RecycledDraws.Pop(EAllowShrinking::No);
	RecycledBytes -= Taken.Value;
	return MoveTemp(Taken.Key);
}

void Folio::HoldScreenElement(const TSharedPtr<FScreenElement, ESPMode::ThreadSafe>& Element)
{
	check(IsInGameThread());

	HeldScreenElements.RemoveAll([](const auto& Held)
	{
		if (GFrameCounter - Held.Key <= 3)
		{
			return false;
		}
		if (Held.Value.IsUnique())
		{
			Held.Value->ReleaseDraws();
		}
		return true;
	});
	for (auto& Held : HeldScreenElements)
	{
		if (Held.Value == Element)
		{
			Held.Key = GFrameCounter;
			return;
		}
	}
	HeldScreenElements.Emplace(GFrameCounter, Element);
}

void Folio::PlaceDraws(TArray<FFolioDraw>& Draws, const FVector2f Scale, const FVector2f Offset, const float Opacity)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Folio_PlaceDraws);

	for (FFolioDraw& Draw : Draws)
	{
		const bool bColour = Draw.Kind == FFolioDraw::EKind::Geometry || Draw.Kind == FFolioDraw::EKind::Field;
		for (FFolioUIVertex& Vertex : Draw.Vertices)
		{
			Vertex.Position = Vertex.Position * Scale + Offset;
		}

		// Geometry colours are premultiplied, so the whole colour fades; a field's colour is straight, so only its alpha.
		if (bColour && Opacity < 1.0f)
		{
			for (FFolioUIVertex& Vertex : Draw.Vertices)
			{
				if (Draw.Kind == FFolioDraw::EKind::Geometry)
				{
					Vertex.Color *= Opacity;
				}
				else
				{
					Vertex.Color.A *= Opacity;
				}
			}
		}

		if (Draw.Scissor.Area() > 0)
		{
			Draw.Scissor = FIntRect(
				FMath::FloorToInt(Draw.Scissor.Min.X * Scale.X + Offset.X), FMath::FloorToInt(Draw.Scissor.Min.Y * Scale.Y + Offset.Y),
				FMath::CeilToInt(Draw.Scissor.Max.X * Scale.X + Offset.X), FMath::CeilToInt(Draw.Scissor.Max.Y * Scale.Y + Offset.Y));
			// An empty scissor means none at all, so one that scaled down to nothing keeps a pixel.
			Draw.Scissor.Max.X = FMath::Max(Draw.Scissor.Max.X, Draw.Scissor.Min.X + 1);
			Draw.Scissor.Max.Y = FMath::Max(Draw.Scissor.Max.Y, Draw.Scissor.Min.Y + 1);
		}
	}
}
