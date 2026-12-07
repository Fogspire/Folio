#pragma once

#include "FolioColourShader.h"

#include "CoreMinimal.h"
#include "FolioDrawList.h"
#include "FolioLayerPasses.h"
#include "FolioRmlUi.h"
#include "FolioUIShader.h"
#include "Rendering/RenderingCommon.h"
#include "UObject/StrongObjectPtr.h"

class UTexture;
class UTextureRenderTarget2D;

/**
 * RmlUi's render layers, as render targets with a stencil buffer.
 *
 * A layer is an offscreen surface that geometry is drawn into and then read back: it is what
 * box-shadow, filter, backdrop-filter and mask-image are all built on. Slate has nothing like
 * it reachable through MakeCustomVerts, so the layer path leaves Slate and draws with RHI.
 *
 * It draws with RHI rather than FCanvas because of clip masks. An outer box-shadow must not
 * paint inside the element it belongs to, which RmlUi expresses as ClipMaskOperation
 * ::SetInverse - "everywhere except this shape". A clipping rectangle cannot say that, and
 * FCanvas exposes no stencil state. Without it the shadow paints over its own element's
 * interior and darkens it by exactly the shadow's own alpha, which is the bug this replaced.
 *
 * Draws are recorded on the game thread as RmlUi issues them, then replayed on the render
 * thread in one pass per layer. Recording is what lets the stencil live for a whole layer: a
 * mask is set once and every later draw tests against it, which cannot work if each draw is
 * its own transient graph.
 */
namespace Folio
{
	/**
	 * Draws recorded geometry with the command list's current render targets. Scissors arrive in the space the
	 * geometry was recorded in and are mapped by Scale and Offset, then kept inside Bounds. With bAlwaysScissor
	 * a draw with no scissor of its own is still held to Bounds. With bSequentialMasks every mask takes a
	 * stencil value of its own and an intersection narrows it, so masks set earlier in the list do not leak into later ones. bSlateGamma blends a texture the way Slate's own shader does, for drawing into Slate's output.
	 */
	void DrawRecorded(FRHICommandList& RHICmdList, const FFolioUIParameters& Parameters, const TArray<FFolioDraw>& Draws,
		const FIntRect& Viewport, FVector2f ScissorScale, FVector2f ScissorOffset, const FIntRect& ScissorBounds,
		bool bAlwaysScissor, bool bSequentialMasks = false, bool bSlateGamma = false);
	void DrawRecorded(FRHICommandList& RHICmdList, const FFolioUIParameters& Parameters, TConstArrayView<const FFolioDraw*> Draws,
		const FIntRect& Viewport, FVector2f ScissorScale, FVector2f ScissorOffset, const FIntRect& ScissorBounds,
		bool bAlwaysScissor, bool bSequentialMasks = false, bool bSlateGamma = false);
}

class FFolioLayerStack
{
public:
	FFolioLayerStack();
	~FFolioLayerStack();

	/**
	 * How many samples per pixel each way every layer from here on is allocated at.
	 *
	 * Supersampling. The document keeps laying out in its own pixels and the geometry is recorded in
	 * them; only the target is denser, and the replay's transform stretches the one onto the other. So
	 * a layout is identical at every sample count and only the rasterisation is finer, which is the
	 * whole point - and the font atlas, the text metrics and the hit testing never move.
	 */
	void SetResolutionScale(int32 InScale) { Scale = FMath::Max(1, InScale); }

	/** Size is the document's, not the target's: the scale above is applied here. */
	bool Push(FIntPoint Size, FIntPoint Origin = FIntPoint::ZeroValue);

	/**
	 * Whether a layer the document pushed is open.
	 *
	 * A surface's target is on the stack too, and it is the destination rather than a layer of the
	 * document: the first layer over it is still the document's first, and has to be sized and placed
	 * like one or SaveLayerAsTexture reads a target the size of the whole screen.
	 */
	bool HasDocumentLayer() const;

	/**
	 * Pushes a layer matching the current one's geometry.
	 *
	 * Every layer in a stack shares one space: geometry is recorded against the bottom layer's origin,
	 * and compositing draws a quad over the whole target. So a nested layer sized differently is not a
	 * smaller view of the same picture, it is a different picture - and mask-image is where that shows,
	 * since the mask and what it masks are sampled at the same coordinate.
	 */
	bool PushMatchingTop();

	/**
	 * Pushes a layer that resolves into a target the caller owns, rather than one from the pool.
	 *
	 * What a render-target surface needs: the destination outlives the frame and is sampled by a material,
	 * so it must not go back to the pool to be handed to the next layer and cleared.
	 */
	bool PushInto(class UTextureRenderTarget2D* Target, FIntPoint ClipSize = FIntPoint::ZeroValue);

	/**
	 * Takes back a detached target its holder has finished with. A target the layer cache still holds goes
	 * back when the cache drops it instead.
	 */
	void ReturnDetached(UTextureRenderTarget2D* Target);

	/** Resolves the layer and returns its target to the pool. */
	void Pop();

	bool IsEmpty() const { return Stack.IsEmpty(); }
	int32 Num() const { return Stack.Num(); }

	/** Records a draw the caller has already assembled, for a path the helpers below do not fit. */
	void AddDraw(FFolioDraw&& Draw);

	/** Records a triangle list. Positions are in layer space. */
	void DrawTriangles(const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices,
		UTexture* Texture, FVector2f Offset, bool bTiles = false, bool bStraightAlpha = false);

	/**
	 * Records text, whose texture is a distance field rather than an image.
	 *
	 * Field and Effect are the shader's MsdfField and MsdfEffect, packed by the caller so the
	 * layer stack does not have to know what a glyph atlas is.
	 */
	void DrawField(const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices,
		UTexture* Texture, FVector2f Offset, FVector4f Field, FVector4f Effect);

	/**
	 * Records text with a scissor and no mask, rather than the layer's current state.
	 *
	 * For a glyph run that was held back and is being put back: it belongs where it arrived, and by the
	 * time something is found to be drawing over it the clip in force is the coverer's.
	 *
	 * DepthFromTop picks the layer: zero is the top, and one is the layer a composite is about to draw
	 * into, which is where text that composite is going to cover belongs.
	 */
	void DrawFieldClipped(const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices,
		UTexture* Texture, FVector2f Offset, FVector4f Field, FVector4f Effect, const FIntRect& Scissor,
		int32 DepthFromTop = 0);

	/**
	 * Records a clip mask operation, which every later draw tests against, in whichever layer it lands.
	 *
	 * RmlUi's clip mask is render state, not a layer's: its GL3 renderer shares one stencil between every
	 * layer. A box-shadow sets the mask while its blur layer is on top and relies on the blurred composite
	 * into the layer below being clipped by it, so a layer that draws or composites under a mask it does not
	 * hold yet has the mask replayed into its own stencil first.
	 */
	void SetClipMask(Rml::ClipMaskOperation Operation, const TArray<FSlateVertex>& Vertices,
		const TArray<SlateIndex>& Indices, FVector2f Offset);

	void EnableClipMask(bool bEnable);

	/** The recording the top layer is filling, so a scissor can be set on it. Null when empty. */
	FFolioDrawList* CurrentDrawList();

	/** Where the top layer sits, which is the origin geometry is recorded against. */
	FIntPoint CurrentOrigin() const { return Stack.IsEmpty() ? FIntPoint::ZeroValue : Stack.Last().Origin; }

	/**
	 * What the top layer has actually drawn, in the document's own pixels.
	 *
	 * Not the same as the region it covers: a layer is allocated to the scissor, and with nothing
	 * clipping that is the whole context - so a drop shadow on one card would otherwise read as
	 * covering the screen. Empty when it has drawn nothing.
	 */
	FSlateRect CurrentContentRect() const;

	/** Whether draws recorded into the top layer are testing a stencil. */
	bool CurrentHasClipMask() const { return !Stack.IsEmpty() && bMaskEnabled; }

	/** Resolves the current layer and composites it into the one below. */
	void CompositeDown(bool bBlend, float BlurSigma,
		TArrayView<const Folio::FColourFilter> Colour = {}, UTextureRenderTarget2D* Mask = nullptr,
		TConstArrayView<Folio::FLayerPass> Passes = {});

	/**
	 * Resolves the current layer, hands its target to the caller and replaces it.
	 *
	 * SaveLayerAsTexture needs this: RmlUi keeps the result as a texture with its own
	 * lifetime, so the target cannot return to the pool while the layer is still in use.
	 *
	 * So does compositing the bottom layer, whose destination is Slate rather than another
	 * target: Slate reads the texture at the end of the frame, long after the pool would have
	 * handed it to the next layer and cleared it.
	 */
	UTextureRenderTarget2D* DetachCurrent(float BlurSigma = 0.0f,
		TArrayView<const Folio::FColourFilter> Colour = {}, UTextureRenderTarget2D* Mask = nullptr,
		FIntPoint* OutOrigin = nullptr, TConstArrayView<Folio::FLayerPass> Passes = {});

	/** Whether a pass that animates ran since the last call, so the document has to draw again next frame. */
	bool TakeAnimatedPassDrawn()
	{
		const bool bDrawn = bAnimatedPassDrawn;
		bAnimatedPassDrawn = false;
		return bDrawn;
	}

	void Reset();

	/** Layers resolved from scratch and reused from the cache since the last call, for stats and tests. */
	struct FCacheStats
	{
		int32 Rendered = 0;
		int32 Reused = 0;
	};
	FCacheStats TakeCacheStats();

private:
	struct FLayer
	{
		TStrongObjectPtr<UTextureRenderTarget2D> Target;
		FIntPoint Size = FIntPoint::ZeroValue;

		/** Where the layer sits in the space below it, for the quad that composites it down. */
		FIntPoint Origin = FIntPoint::ZeroValue;

		/**
		 * The space the recorded geometry is in, when that is not the target's own size.
		 *
		 * A surface renders a document into a target larger than the document, so the replay scales rather
		 * than the layout. Unset means the two are the same, which is every other layer.
		 */
		FIntPoint ClipSize = FIntPoint::ZeroValue;
		FFolioDrawList Draws;

		bool bClipMaskEnabled = false;
		bool bClipMaskInverted = false;

		/** Which of the stack's masks this layer's stencil holds; zero for none. */
		uint32 MaskVersion = 0;

		/** Set for a target the caller owns, which Pop resolves but does not pool. */
		bool bCallerOwned = false;

		/**
		 * Set once this layer's target is being sampled by a composite quad in the layer below.
		 *
		 * Its lifetime then belongs to that layer, not to this one: popping is what RmlUi does after a
		 * composite, and returning the target to the pool there hands it straight back to the next
		 * sibling, which clears it. The pending quad is left sampling whatever that sibling drew.
		 */
		bool bHandedOff = false;

		/**
		 * Targets this layer's own draws sample, released once it has resolved.
		 *
		 * Every layer composited into this one is in here. Holding them is what makes a document with
		 * more than one filtered element work at all - without it only the last one is correct, and it
		 * looks like the others were never drawn.
		 */
		TArray<TStrongObjectPtr<UTextureRenderTarget2D>> Sampled;
	};

	/**
	 * Gives a layer its target, which is not allocated until the layer is about to resolve.
	 *
	 * By then the draws are known, so when bMayShrink is set the target covers only what they reach plus
	 * Margin, rather than the whole region the layer was pushed for. A layer with no clip is pushed the
	 * size of the context, so without this a 60dp masked ring costs a full-screen target, a clear, a
	 * replay and a mask pass, every frame it changes.
	 */
	void Prepare(FLayer& Layer, float Margin, bool bMayShrink, bool bWide = false);

	/** Grows a tightened layer rect to a size the pool is likely to hold already, inside the document. */
	static FIntRect RoundUpForPool(const FIntRect& Covered, FIntPoint Document);

	/** The document pixels a layer covers, in the space below it. */
	static FIntRect DocumentRectOf(const FLayer& Layer);

	/** Maps a source's target pixels to a mask's UVs, for masks and sources that no longer share a space. */
	FVector4f MaskTransformFor(const FIntRect& Source, float SourceScale, UTextureRenderTarget2D* Mask) const;

	/** One operation of the current clip mask, its offset in document space so any layer can replay it. */
	struct FMaskOperation
	{
		Rml::ClipMaskOperation Operation = Rml::ClipMaskOperation::Set;
		TArray<FSlateVertex> Vertices;
		TArray<SlateIndex> Indices;
		FVector2f Offset = FVector2f::ZeroVector;
	};
	TArray<FMaskOperation> MaskOperations;
	bool bMaskEnabled = false;
	bool bMaskInverted = false;
	uint32 MaskVersion = 0;

	/** Brings a layer's stencil and mask flags up to the current clip mask before something draws into it. */
	void SyncMask(FLayer& Layer);

	/** Gives a layer the place and size of a finished result it is being replaced by. */
	void TakeRectOf(FLayer& Layer, UTextureRenderTarget2D* Result) const;

	/** The same without the layer, for a target that is a step in a composite rather than a layer. */
	UTextureRenderTarget2D* Obtain(FIntPoint Size, bool bWide = false);

	void Release(UTextureRenderTarget2D* Target);

	/** The document pixels a layer covers, which is its target's size unless it is supersampled. */
	static FIntPoint DocumentSizeOf(const FLayer& Layer);

	/** How many target pixels one of the layer's document pixels is, each way. */
	static float ScaleOf(const FLayer& Layer);

	/** Replays a layer's recorded draws into its target, then clears the recording. */
	void Resolve(FLayer& Layer);

	/**
	 * What a layer will look like once resolved and filtered, as one number.
	 *
	 * Built from everything that decides the result: its size and place, every recorded draw's
	 * vertices, indices, texture, state and scissor, and the filters and mask about to run over it. Two
	 * layers with the same print are the same picture, so the second need not be drawn - which is what
	 * lets a document with one animating element stop paying for every other layer in it each frame.
	 *
	 * False when the result cannot be known from the recording: a draw samples a render target the
	 * game updates behind Folio's back, such as a scene capture, so the same recording can be a
	 * different picture next frame.
	 */
	bool PrintOf(const FLayer& Layer, float BlurSigma, TArrayView<const Folio::FColourFilter> Colour,
		UTextureRenderTarget2D* Mask, TConstArrayView<Folio::FLayerPass> Passes, uint64& OutPrint);

	/** The margin a layer is grown by when it is shrunk to what it drew: room for the blur and the passes. */
	static float MarginFor(float BlurSigma, TConstArrayView<Folio::FLayerPass> Passes);

	/** Runs the passes over a finished layer, and notes whether one animates. */
	void RunPasses(UTextureRenderTarget2D* Target, TConstArrayView<Folio::FLayerPass> Passes, float PixelScale);

	/** What one draw of a traced layer was, broken down so a miss can say which part changed. */
	struct FTracedDraw
	{
		uint64 Texture = 0;
		uint64 State = 0;
		uint64 Positions = 0;
		uint64 UVs = 0;
		uint64 Colours = 0;
		uint64 Indices = 0;
		FString TextureName;
	};

	/** One layer's print in parts, kept per layer in paint order while folio.Layers.CacheTrace runs. */
	struct FTracedLayer
	{
		uint64 Place = 0;
		uint64 Filters = 0;
		uint64 Mask = 0;
		FIntPoint Size = FIntPoint::ZeroValue;
		FIntPoint Origin = FIntPoint::ZeroValue;
		TArray<FTracedDraw> Draws;

		/** Why the layer cannot be cached at all, when it cannot. */
		FString Uncacheable;
	};

	/** Starts this frame's trace, rolling the last frame's over to compare against. */
	void BeginTraceFrame();

	/** Logs why a layer was drawn rather than reused: what differs from the layer in the same place last frame. */
	void TraceMiss(const FTracedLayer& Now, int32 Slot) const;

	TArray<FTracedLayer> TracedNow;
	TArray<FTracedLayer> TracedBefore;
	uint64 TracedFrame = 0;

	/** A finished layer from an earlier frame with this print, or null. Marks it used this frame. */
	UTextureRenderTarget2D* FindCached(uint64 Print);

	/** Keeps a finished layer for later frames. Pooled is whether it goes back to the pool when dropped. */
	void AddCached(uint64 Print, UTextureRenderTarget2D* Result, bool bPooled);

	/** Drops what has not been used for a couple of frames. Cheap enough to call on every lookup. */
	void TrimCache();

	/** A layer whose cached result is being used instead: its draws are thrown away and what it sampled freed. */
	void Discard(FLayer& Layer);

	/** Records the quad that draws a finished layer into the one below it, and keeps its target alive until then. */
	void AddCompositeQuad(FLayer& Source, UTextureRenderTarget2D* Composited);

	struct FCached
	{
		TStrongObjectPtr<UTextureRenderTarget2D> Result;
		uint64 LastUsedFrame = 0;

		/** A composited result came from the pool and goes back to it; a detached one belongs to its caller. */
		bool bPooled = false;
	};

	TMap<uint64, FCached> Cache;

	/** Every result the cache holds, so Release never hands one back to the pool while it is still wanted. */
	TSet<UTextureRenderTarget2D*> Cached;

	/** The print of each finished layer, so a draw or a mask that samples one can be printed by content. */
	TMap<UTextureRenderTarget2D*, uint64> PrintsOfResults;

	/** The document pixels each finished layer covers, which is not the layer's own region once shrunk. */
	TMap<UTextureRenderTarget2D*, FIntRect> ResultRects;

	uint64 TrimmedFrame = 0;
	FCacheStats Stats;

	/** Resolves, then returns every target the layer sampled to the pool. */
	void ResolveAndRecycle(FLayer& Layer);

	TArray<FLayer> Stack;

	/** A free target, and when it went back, so the pool can drop the longest idle first. */
	struct FPooled
	{
		TStrongObjectPtr<UTextureRenderTarget2D> Target;
		uint64 ReleasedFrame = 0;
	};

	TArray<FPooled> Pool;

	/** What the pool's targets hold, in bytes. */
	int64 PoolBytes = 0;

	/** Drops idle targets, longest idle first, until the pool fits folio.Layers.PoolBudgetMB. */
	void TrimPool();

	/** What a target of this size costs in the format layers are allocated in now. */
	static int64 BytesOf(const UTextureRenderTarget2D* Target);

	bool bAnimatedPassDrawn = false;

	int32 Scale = 1;
};
