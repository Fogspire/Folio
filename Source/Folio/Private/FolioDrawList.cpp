#include "FolioDrawList.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Engine/Texture.h"

namespace
{
	FLinearColor ToLinear(const FColor& Color, const bool bDecodeSrgb)
	{
		// The target is sRGB, so the shader's output is encoded on write. Passing the byte values through
		// as though they were linear encodes them a second time, which turns a #1f1f28 panel into
		// (98,98,110) - exactly LinearToSRGB(31/255) * 255. Decoding first makes the round trip land back
		// on the original value.
		//
		// The real sRGB curve, not a pow(2.2) approximation: the curve has a linear toe, and
		// approximating it lands #1f1f28 on (22,22,34) instead of (31,31,40). UI colours are dark, which
		// is precisely where the two disagree most.
		// Not decoded when the destination is already encoded, which is the case after the tonemapper.
		constexpr float ByteToUnit = 1.0f / 255.0f;
		FLinearColor Linear = bDecodeSrgb
			? FLinearColor::FromSRGBColor(Color)
			: FLinearColor(Color.R * ByteToUnit, Color.G * ByteToUnit, Color.B * ByteToUnit, 1.0f);

		// Alpha is coverage, not a colour, and must not be decoded.
		Linear.A = Color.A * ByteToUnit;
		return Linear;
	}
}

void FFolioDrawList::Convert(const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices,
	const FVector2f Offset, const bool bUnpremultiply, const bool bDecodeSrgb, FFolioDraw& OutDraw,
	const FSlateRenderTransform* Transform)
{
	const int32 FirstVertex = OutDraw.Vertices.Num();
	OutDraw.Vertices.SetNumUninitialized(FirstVertex + Vertices.Num(), EAllowShrinking::No);
	FFolioUIVertex* Written = OutDraw.Vertices.GetData() + FirstVertex;
	for (const FSlateVertex& Vertex : Vertices)
	{
		FColor Color = Vertex.Color;

		// ToLinear decodes sRGB, which is only meaningful for a straight colour: a premultiplied one
		// raises the product to a power rather than the colour, and every partially covered pixel comes
		// out too dark. Harmless for an image, which is opaque wherever it matters, and a dark rim
		// around every glyph where it is not.
		if (bUnpremultiply && Color.A != 0 && Color.A != 255)
		{
			const float Alpha = float(Color.A) / 255.0f;
			Color.R = uint8(FMath::Clamp(FMath::RoundToInt(float(Color.R) / Alpha), 0, 255));
			Color.G = uint8(FMath::Clamp(FMath::RoundToInt(float(Color.G) / Alpha), 0, 255));
			Color.B = uint8(FMath::Clamp(FMath::RoundToInt(float(Color.B) / Alpha), 0, 255));
		}

		FFolioUIVertex& Out = *Written++;
		Out.Position = FVector2f(Vertex.Position) + Offset;
		if (Transform)
		{
			Out.Position = FVector2f(TransformPoint(*Transform, Out.Position));
		}
		Out.UV = FVector2f(Vertex.TexCoords[0], Vertex.TexCoords[1]);
		Out.Color = ToLinear(Color, bDecodeSrgb);
	}

	const uint32 Base = uint32(FirstVertex);
	if (sizeof(SlateIndex) == sizeof(uint32) && Base == 0)
	{
		OutDraw.Indices.Append(reinterpret_cast<const uint32*>(Indices.GetData()), Indices.Num());
	}
	else
	{
		const int32 FirstIndex = OutDraw.Indices.Num();
		OutDraw.Indices.SetNumUninitialized(FirstIndex + Indices.Num(), EAllowShrinking::No);
		uint32* Out = OutDraw.Indices.GetData() + FirstIndex;
		for (const SlateIndex Index : Indices)
		{
			*Out++ = Base + static_cast<uint32>(Index);
		}
	}
}

FFolioDraw& FFolioDrawList::StartDraw()
{
	if (NumUsed >= NumRecycled)
	{
		TrimRecycled();
		return Draws.AddDefaulted_GetRef();
	}

	// Reused in place: a recycled draw keeps the capacity of its vertex and index arrays, which is the point.
	FFolioDraw& Draw = Draws[NumUsed++];
	Draw.Kind = FFolioDraw::EKind::Geometry;
	Draw.Vertices.Reset();
	Draw.Indices.Reset();
	Draw.Texture.Reset();
	Draw.bMasked = false;
	Draw.bMaskInverted = false;
	Draw.bTiles = false;
	Draw.bStraightAlpha = false;
	Draw.Field = FVector4f::Zero();
	Draw.Effect = FVector4f::Zero();
	Draw.Scissor = FIntRect(0, 0, 0, 0);
	return Draw;
}

void FFolioDrawList::Recycle(TArray<FFolioDraw>&& Old)
{
	if (!Draws.IsEmpty() || Old.IsEmpty())
	{
		return;
	}
	Draws = MoveTemp(Old);
	NumRecycled = Draws.Num();
	NumUsed = 0;
}

void FFolioDrawList::AddTriangles(const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices,
	UTexture* Texture, const FVector2f Offset, const bool bMasked, const bool bMaskInverted,
	const bool bTiles, const bool bStraightAlpha, const FSlateRenderTransform* Transform)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioDrawList_AddTriangles);

	if (Indices.Num() < 3 || !Texture)
	{
		return;
	}

	FFolioDraw& Draw = StartDraw();
	Draw.Kind = FFolioDraw::EKind::Geometry;
	Draw.Texture.Reset(Texture);
	Draw.bMasked = bMasked;
	Draw.bMaskInverted = bMaskInverted;
	Draw.bTiles = bTiles;
	Draw.bStraightAlpha = bStraightAlpha;
	Convert(Vertices, Indices, Offset, /*bUnpremultiply*/ false, bDecodeSrgb, Draw, Transform);

	Draw.Scissor = Scissor;
}

void FFolioDrawList::AddField(const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices,
	UTexture* Texture, const FVector2f Offset, const FVector4f Field, const FVector4f Effect,
	const bool bMasked, const bool bMaskInverted, const FSlateRenderTransform* Transform)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioDrawList_AddField);

	AddFieldAt(Vertices, Indices, Texture, Offset, Field, Effect, bMasked, bMaskInverted, Scissor, Transform);
}

void FFolioDrawList::AddFieldAt(const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices,
	UTexture* Texture, const FVector2f Offset, const FVector4f Field, const FVector4f Effect,
	const bool bMasked, const bool bMaskInverted, const FIntRect& InScissor, const FSlateRenderTransform* Transform)
{
	if (Indices.Num() < 3 || !Texture)
	{
		return;
	}

	FFolioDraw& Draw = StartDraw();
	Draw.Kind = FFolioDraw::EKind::Field;
	Draw.Texture.Reset(Texture);
	Draw.bMasked = bMasked;
	Draw.bMaskInverted = bMaskInverted;
	Draw.Field = Field;
	Draw.Effect = Effect;
	Convert(Vertices, Indices, Offset, /*bUnpremultiply*/ true, bDecodeSrgb, Draw, Transform);

	Draw.Scissor = InScissor;
}

void FFolioDrawList::AddClipMask(const Rml::ClipMaskOperation Operation,
	const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices, const FVector2f Offset,
	const FSlateRenderTransform* Transform)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioDrawList_AddClipMask);

	if (Indices.Num() < 3)
	{
		return;
	}

	FFolioDraw& Draw = StartDraw();
	switch (Operation)
	{
	case Rml::ClipMaskOperation::Set:
		Draw.Kind = FFolioDraw::EKind::MaskSet;
		break;

	case Rml::ClipMaskOperation::SetInverse:
		// The whole reason this path draws with RHI. An outer box-shadow masks its own element out of
		// itself, and only a stencil can express the complement of a shape.
		Draw.Kind = FFolioDraw::EKind::MaskSetInverse;
		break;

	case Rml::ClipMaskOperation::Intersect:
		Draw.Kind = FFolioDraw::EKind::MaskIntersect;
		break;
	}

	Convert(Vertices, Indices, Offset, /*bUnpremultiply*/ false, bDecodeSrgb, Draw, Transform);
	Draw.Scissor = Scissor;
}

int32 FFolioDrawList::CountTriangles() const
{
	int32 Total = 0;
	TrimRecycled();
	for (const FFolioDraw& Draw : Draws)
	{
		if (Draw.Kind == FFolioDraw::EKind::Geometry || Draw.Kind == FFolioDraw::EKind::Field)
		{
			Total += Draw.Indices.Num() / 3;
		}
	}
	return Total;
}
