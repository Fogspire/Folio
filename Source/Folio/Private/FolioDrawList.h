#pragma once

#include "CoreMinimal.h"
#include "FolioRmlUi.h"
#include "FolioUIShader.h"
#include "Rendering/RenderingCommon.h"
#include "Engine/Texture.h"
#include "UObject/StrongObjectPtr.h"


/**
 * One recorded draw, in the neutral form both replays read.
 *
 * Vertex data is copied rather than referenced: RmlUi may release its own compiled geometry at any
 * point, and a recording outlives the call that made it by definition.
 */
struct FFolioDraw
{
	enum class EKind : uint8 { Geometry, Field, MaskSet, MaskSetInverse, MaskIntersect };

	EKind Kind = EKind::Geometry;
	TArray<FFolioUIVertex> Vertices;
	TArray<uint32> Indices;
	TStrongObjectPtr<UTexture> Texture;

	/** Whether this geometry tests the stencil, and on which side. */
	bool bMasked = false;
	bool bMaskInverted = false;

	/** Sample wrapped rather than clamped, for the one decorator that runs its coordinates past 1. */
	bool bTiles = false;

	/**
	 * The texture's alpha is straight, so the shader premultiplies the sample before it is blended.
	 *
	 * True only for a texture the game registered. Everything Folio decodes or generates is
	 * premultiplied on the way in, which is what the blend state expects.
	 */
	bool bStraightAlpha = false;

	/** The shader's MsdfField and MsdfEffect, packed by whoever recorded it. */
	FVector4f Field = FVector4f::Zero();
	FVector4f Effect = FVector4f::Zero();

	/**
	 * The scissor this draw is clipped to, in the recording's own space. Empty for none.
	 *
	 * `overflow: hidden` is a scissor, and the screen path hands it to Slate as a clip zone. A
	 * recording has no Slate to hand it to, so it travels with the draw and is set on the command
	 * list as the draw is replayed. Without this an offscreen document ignores clipping entirely,
	 * which shows up as content spilling out of anything that scrolls.
	 */
	FIntRect Scissor = FIntRect(0, 0, 0, 0);
};

/**
 * A document's draw calls, recorded on the game thread for something else to replay.
 *
 * Extracted from the layer stack because two things now need it. A render layer replays into an
 * offscreen target with an orthographic transform; a world-space document replays into the
 * post-tonemap target with a world-view-projection one. The recording is identical either way - only
 * the transform and the destination differ - so it lives here rather than in either of them.
 *
 * Recording rather than drawing immediately is also what lets a stencil live across many draws: a
 * clip mask is set once and every later draw tests against it, which cannot work if each draw is its
 * own transient graph.
 */
class FFolioDrawList
{
public:
	/**
	 * Records a triangle list. Positions are in the recording's own 2D space: each vertex plus the offset, then
	 * through the transform when there is one.
	 */
	void AddTriangles(const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices,
		UTexture* Texture, FVector2f Offset, bool bMasked, bool bMaskInverted, bool bTiles = false,
		bool bStraightAlpha = false, const FSlateRenderTransform* Transform = nullptr);

	/** The scissor applied to everything recorded from now on. An empty rect clears it. */
	void SetScissor(const FIntRect& InScissor) { Scissor = InScissor; }

	/**
	 * Records text, whose texture is a distance field rather than an image.
	 *
	 * Unpremultiplied on the way in, because decoding sRGB on a premultiplied colour raises the
	 * product to a power rather than the colour and leaves a dark rim around every glyph.
	 */
	void AddField(const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices,
		UTexture* Texture, FVector2f Offset, FVector4f Field, FVector4f Effect,
		bool bMasked, bool bMaskInverted, const FSlateRenderTransform* Transform = nullptr);

	/** The same, against a scissor of its own rather than the one currently set. */
	void AddFieldAt(const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices,
		UTexture* Texture, FVector2f Offset, FVector4f Field, FVector4f Effect,
		bool bMasked, bool bMaskInverted, const FIntRect& InScissor, const FSlateRenderTransform* Transform = nullptr);

	/** Records a clip mask operation, which every later draw tests against. */
	void AddClipMask(Rml::ClipMaskOperation Operation, const TArray<FSlateVertex>& Vertices,
		const TArray<SlateIndex>& Indices, FVector2f Offset, const FSlateRenderTransform* Transform = nullptr);

	/**
	 * Whether a recorded colour is decoded from sRGB on the way in.
	 *
	 * A layer replays into an sRGB target, which encodes on write, so a byte colour has to be decoded
	 * first or it is encoded twice. Scene colour after the tonemapper is already gamma encoded - the
	 * tonemapper applies the output device transform - so the same decode there is one conversion too
	 * many and every colour lands dark and shifted.
	 */
	void SetDecodeSrgb(const bool bDecode) { bDecodeSrgb = bDecode; }
	bool ShouldDecodeSrgb() const { return bDecodeSrgb; }

	/** Empties the list. Recycled draws stay, all of them waiting to be reused again. */
	void Reset()
	{
		if (NumRecycled > 0)
		{
			NumRecycled = Draws.Num();
		}
		else
		{
			Draws.Reset();
		}
		NumUsed = 0;
	}

	/** Draws from a recording nobody reads any more, whose arrays the next draws reuse instead of allocating. */
	void Recycle(TArray<FFolioDraw>&& Old);
	bool IsEmpty() const { return Num() == 0; }
	int32 Num() const { return NumRecycled > 0 ? NumUsed : Draws.Num(); }

	const TArray<FFolioDraw>& GetDraws() const { TrimRecycled(); return Draws; }
	TArray<FFolioDraw>& GetDraws() { TrimRecycled(); return Draws; }

	/** Total triangles across every recorded draw, for reporting rather than for drawing. */
	int32 CountTriangles() const;

	/** Slate's vertex layout into the shader's, with the offset and the transform, if any, folded in. */
	static void Convert(const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices,
		FVector2f Offset, bool bUnpremultiply, bool bDecodeSrgb, FFolioDraw& OutDraw,
		const FSlateRenderTransform* Transform = nullptr);

private:
	FIntRect Scissor = FIntRect(0, 0, 0, 0);

	/** With recycled draws in it, only the first NumUsed are this recording's; the rest are waiting to be reused. */
	mutable TArray<FFolioDraw> Draws;
	mutable int32 NumRecycled = 0;
	int32 NumUsed = 0;

	void TrimRecycled() const
	{
		if (NumRecycled > 0)
		{
			Draws.SetNum(NumUsed, EAllowShrinking::No);
			NumRecycled = 0;
		}
	}
	bool bDecodeSrgb = true;

	/** A new draw at the end of the list, recycled when there is one to recycle. */
	FFolioDraw& StartDraw();
};
