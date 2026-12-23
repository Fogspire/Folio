#pragma once

#include "FolioCore/FolioGradient.h"

#include "FolioCore/FolioEdgeSkirt.h"
#include "FolioCore/FolioShaderEffects.h"
#include "FolioColourShader.h"
#include "FolioMaskShader.h"
#include "FolioDrawList.h"
#include "FolioLayerStack.h"
#include "FolioRmlUi.h"

#include "FolioCore/MsdfTextureSink.h"

#include "Rendering/DrawElements.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"

class UTexture2D;

/**
 * RmlUi's renderer, expressed as Slate draw elements.
 *
 * RmlUi emits a vertex array, an index array and a texture handle, which maps almost exactly
 * onto FSlateDrawElement::MakeCustomVerts. Going through Slate rather than raw RHI means the
 * UI composites correctly with everything else Slate draws, needs no fullscreen render target,
 * and keeps text crisp.
 *
 * The interface is stateful in a way Slate is not: RmlUi calls it during its own render pass
 * and expects scissor, transform and layer state to persist between calls. BeginFrame installs
 * the element list and geometry that the following calls draw into, and EndFrame clears them.
 */
class FFolioRenderInterface final : public Rml::RenderInterface, public Folio::IMsdfTextureSink
{
public:
	FFolioRenderInterface();
	virtual ~FFolioRenderInterface() override;

	/**
	 * Installs the Slate state that the following RmlUi render calls draw into.
	 *
	 * Alpha multiplies every vertex the frame emits, which is how a caller fades a whole document from
	 * outside it. RCSS `opacity` cannot do this job: it is an inherited property rather than a group, so
	 * a child that sets its own overrides the parent instead of multiplying with it, and any document
	 * with a fade of its own would ignore the one being asked for.
	 */
	void BeginFrame(FSlateWindowElementList& InElementList, const FGeometry& InGeometry, int32 InLayerId,
		FIntPoint InContextSize, float InAlpha = 1.0f);

	/**
	 * What one document's paint handed to Slate, kept so an unchanged document can hand it over again
	 * without RmlUi walking and drawing it. Owned by whoever paints the document.
	 */
	struct FPaintRecord
	{
		struct FOp
		{
			enum class EKind : uint8 { Verts, PushClip, PopClip } Kind = EKind::Verts;
			FSlateResourceHandle Resource;
			const FSlateShaderResourceProxy* Proxy = nullptr;
			int32 LayerOffset = 0;
			ESlateDrawEffect Effect = ESlateDrawEffect::None;
			ESlateBatchDrawFlag Flags = ESlateBatchDrawFlag::None;
			TArray<FSlateVertex> Vertices;
			TArray<SlateIndex> Indices;
			FSlateRect Clip;
		};

		TArray<FOp> Ops;
		int32 MaxLayerOffset = 0;

		/** What the paint depended on. A replay is only the same picture when all of it matches. */
		uint64 Revision = 0;
		uint64 TextureEpoch = 0;
		/**
		 * The revision the previous paint saw. A document still at it has gone a frame without updating and
		 * is worth recording; one that updates every frame would only pay for copies it never hands over.
		 */
		uint64 LastPaintRevision = ~uint64(0);
		FSlateRenderTransform Transform;
		FIntPoint ContextSize = FIntPoint::ZeroValue;
		float Alpha = 1.0f;
		bool bValid = false;

		void Reset()
		{
			Ops.Reset();
			MaxLayerOffset = 0;
			bValid = false;
		}
	};

	/**
	 * Records the Slate output of the frame BeginFrame opens into Record, alongside drawing it. The record
	 * comes out invalid if the frame drew anything that cannot be handed over again: a layer composite or a
	 * blur, whose targets are only good for this frame.
	 */
	void RecordPaint(FPaintRecord* Record, uint64 Revision);

	/** Whether Record still shows what painting a document at this revision, geometry and alpha would. */
	bool CanReplay(const FPaintRecord& Record, uint64 Revision, const FGeometry& InGeometry, FIntPoint InContextSize,
		float InAlpha) const;

	/** Hands a valid record to Slate again at LayerId. Returns the highest layer it used. */
	int32 ReplayPaint(const FPaintRecord& Record, FSlateWindowElementList& OutElementList, int32 InLayerId) const;

	/**
	 * Records the following render calls into a draw list instead of drawing them.
	 *
	 * What a world-space document needs: the same geometry, in the same neutral form the layer path
	 * already replays with RHI, but with no Slate to emit into and no screen to emit onto. The transform
	 * and the destination are the recorder's business, not this interface's.
	 *
	 * Layer effects are unavailable while recording. A layer is an offscreen target composited back into
	 * whatever is below it, and there is nothing below a recording - so box-shadow, filter and
	 * backdrop-filter are dropped rather than silently producing something wrong. That is the trade the
	 * direct paths make, and it is why a document needing them uses a render target instead.
	 */
	/** bQuiet: a screen document trying the recording, which falls back on its own when it is lossy, so no warning. */
	void BeginRecording(FFolioDrawList& InDrawList, FIntPoint InContextSize, bool bQuiet = false);

	/** Whether the last recording left out something it cannot hold: a layer effect, a backdrop filter or a blur. */
	bool WasRecordingLossy() const { return bRecordingLossy; }

	/**
	 * Renders the following calls into an offscreen target rather than to a screen or a recording.
	 *
	 * What a document needs to reach a mesh with its effects intact: a base layer stands in for Slate, so
	 * box-shadow, filter, backdrop-filter and mask-image all work exactly as they do on screen, and the
	 * whole document composites as one surface. The cost is the resample the direct paths avoid.
	 *
	 * Paired with EndSurface, which resolves the layer and hands over its target.
	 *
	 * @param InContextSize   The document's own size in pixels, which is the space its geometry is in.
	 * @param Target          Where it lands. Larger than the context by Supersample, each way.
	 * @param InSupersample   Samples per pixel each way. The layout does not change; the raster does.
	 * @param bInDeferFields  Hold text back for the caller to draw at the screen's own resolution.
	 *                        Only a caller that goes on to call DrawDeferredFields may ask for this.
	 */
	bool BeginSurface(FIntPoint InContextSize, class UTextureRenderTarget2D* Target,
		int32 InSupersample = 1, bool bInDeferFields = false);

	/** Resolves the surface into the target it was given. */
	void EndSurface();

	struct FCompiledGeometry
	{
		/** Positions are RmlUi-local; the render transform is applied per draw. */
		TArray<FSlateVertex> Vertices;
		TArray<SlateIndex> Indices;

		/**
		 * The texture coordinates run outside the unit square.
		 *
		 * Only meaningful on the texture path, where `image(src repeat)` is the one thing that
		 * produces it and it means the sampler has to wrap. A gradient's geometry carries pixel
		 * offsets rather than coordinates, so this is true there too and means nothing.
		 */
		bool bTiles = false;

		/** A background's or border's antialiasing skirt, placed per draw under a transform that distorts it. */
		std::vector<Folio::EdgeSkirt::FVertex> Skirt;
	};

	/** Geometry RmlUi holds a handle to, with what ProjectKept last made of it and where: most of a tilted screen stands still. */
	struct FHeldGeometry : FCompiledGeometry
	{
		mutable FCompiledGeometry Projected;
		mutable Rml::Matrix4f ProjectedBy;
		mutable Rml::Vector2f ProjectedAt;
		mutable bool bProjected = false;
	};

	/** One glyph run, kept in the document's own space until there is a screen to put it on. */
	struct FDeferredField
	{
		/** Positions with the run's translation and any RCSS transform already folded in. */
		FCompiledGeometry Run;

		/** The field page, resolved to a material only if this run reaches Slate. */
		Rml::TextureHandle Page = 0;

		/** What the run covers, for deciding whether a later draw lands on top of it. */
		FSlateRect Bounds;

		/** The clip in force when the run arrived, which is not the one in force when it is put back. */
		FIntRect Scissor;
		bool bScissored = false;
	};

	/**
	 * Draws the text a supersampled surface held back, straight to Slate at the screen's resolution.
	 *
	 * Supersampling is a target the document is drawn into and scaled down, and a resample is exactly
	 * what glyphs do not want: they are distance fields, sharp at any size already, and the round trip
	 * through a denser target only softens them. So a glyph run drawn into the bottom of a surface is
	 * held back instead and drawn here, where one document pixel is one screen pixel and the result is
	 * the same text an unsupersampled document draws.
	 *
	 * Geometry is in document pixels, so the geometry handed over is the one the direct path uses.
	 *
	 * @return The highest Slate layer used, which is the caller's own when there was nothing to draw.
	 *
	 * @param OutRetain Takes the runs rather than dropping them, for a caller that will repaint the
	 *                  same document without re-rendering it. Pass them back to DrawFieldRuns.
	 */
	int32 DrawDeferredFields(FSlateWindowElementList& InElementList, const FGeometry& InGeometry,
		int32 InLayerId, TArray<FDeferredField>* OutRetain = nullptr);

	/**
	 * Draws runs a caller kept from an earlier surface, for a frame that reuses the target it made.
	 *
	 * A supersampled document that has not changed does not need rendering again - the target still
	 * holds it - but the text was never in the target, so it has to be drawn every frame.
	 */
	int32 DrawFieldRuns(const TArray<FDeferredField>& Runs, FSlateWindowElementList& InElementList,
		const FGeometry& InGeometry, int32 InLayerId);

	/** How many glyph runs are waiting for DrawDeferredFields. */
	int32 NumDeferredFields() const { return DeferredFields.Num(); }

	void EndFrame();

	/** True while render calls are being recorded rather than drawn. */
	bool IsRecording() const { return DrawList != nullptr; }

	/** True while render calls are going to an offscreen surface of our own rather than to Slate. */
	bool IsSurface() const { return bSurface; }

	/** Highest Slate layer used this frame, so the caller can continue above the document. */
	int32 GetMaxLayerId() const { return MaxLayerId; }

	/**
	 * Whether a shader filter that animates drew since the last call.
	 *
	 * The document's own state has not changed, so nothing else would schedule another frame for it.
	 */
	bool TakeAnimatedFilterDrawn()
	{
		const bool bDrawn = bAnimatedBackdropDrawn || Layers.TakeAnimatedPassDrawn();
		bAnimatedBackdropDrawn = false;
		return bDrawn;
	}

	/** Layers drawn and reused from the cache since the last call. */
	FFolioLayerStack::FCacheStats TakeLayerCacheStats() { return Layers.TakeCacheStats(); }

	/**
	 * Drops cached textures whose file has changed since it was read, so a re-baked atlas or a
	 * repainted sprite appears without restarting the editor.
	 *
	 * RmlUi caches a texture by its source path and never looks at the file again, which is
	 * right for a game and wrong for authoring. Releasing through RmlUi rather than dropping our
	 * own entry is what matters: the document's decorators hold Rml::Texture references, and
	 * those re-request a handle on next use only if RmlUi's own cache let go of it.
	 *
	 * @param bForce Release everything, changed or not.
	 * @return How many were released.
	 */
	int32 ReloadChangedTextures(bool bForce = false);

	//
	// Geometry.
	//
	// Compiled geometry is not optional in 6.x and is the whole performance argument over
	// UMG: RmlUi tessellates once and hands back a handle, and re-uploading that every frame
	// throws the advantage away. Vertex and index data stay valid until ReleaseGeometry, so
	// the conversion into Slate's vertex layout is done once here rather than per frame.
	//
	virtual Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> Vertices,
		Rml::Span<const int> Indices) override;
	virtual void RenderGeometry(Rml::CompiledGeometryHandle Handle, Rml::Vector2f Translation,
		Rml::TextureHandle Texture) override;
	virtual void ReleaseGeometry(Rml::CompiledGeometryHandle Handle) override;

	//
	// Textures.
	//
	virtual Rml::TextureHandle LoadTexture(Rml::Vector2i& OutDimensions, const Rml::String& Source) override;
	virtual Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> Source, Rml::Vector2i Dimensions) override;
	virtual void ReleaseTexture(Rml::TextureHandle Handle) override;

	//
	// Clipping and transforms.
	//
	//
	// Distance-field atlases.
	//
	// The font engine builds its pages through here and hands the resulting handles to RmlUi, so
	// a page arrives back at RenderGeometry looking like any other texture. Recognising it is what
	// selects the field material without RmlUi having to know the difference.
	//
	virtual Folio::FMsdfHandle CreateAtlasPage(Folio::FMsdfPoint Size, const Folio::FMsdfAtlasParams& Params) override;
	virtual void UploadAtlasRegion(Folio::FMsdfHandle Page, Folio::FMsdfRect Region, const unsigned char* Rgba, int Stride) override;

	/** A cleared distance-field page texture. Game thread. */
	static UTexture2D* MakeAtlasTexture(FIntPoint Size);

	/** Writes BGRA texels into a page and its mip, and takes ownership of Bgra. Game thread. */
	static void WriteAtlasRegion(UTexture2D* Texture, Folio::FMsdfRect Region, uint8* Bgra);
	virtual Folio::FMsdfHandle CreateEffectAlias(Folio::FMsdfHandle Page, const Folio::FMsdfEffectParams& Effect) override;
	virtual void ReleaseAtlasHandle(Folio::FMsdfHandle Handle) override;
	virtual Folio::FMsdfHandle CreateCoveragePage(Folio::FMsdfPoint Size) override;
	virtual void UploadCoverageRegion(Folio::FMsdfHandle Page, Folio::FMsdfRect Region, const unsigned char* Coverage, int Stride) override;

	virtual void EnableScissorRegion(bool bEnable) override;
	virtual void SetScissorRegion(Rml::Rectanglei Region) override;
	virtual void SetTransform(const Rml::Matrix4f* Transform) override;

	//
	// Clip masks.
	//
	// Slate clips with a quad rather than a stencil, so a mask is reduced to the bounds of
	// the geometry that defined it. That is exact for the rectangles this is used for, and an
	// over-estimate for a rounded one: a border-radius corner clips square. Recorded in
	// NOTES.md rather than hidden, because it is visible on a rotated rounded element.
	//
	virtual void EnableClipMask(bool bEnable) override;
	virtual void RenderToClipMask(Rml::ClipMaskOperation Operation, Rml::CompiledGeometryHandle Geometry,
		Rml::Vector2f Translation) override;

	//
	// Layers.
	//
	// Slate has no offscreen target reachable from MakeCustomVerts, so a layer is a render target
	// of our own that draws are recorded into and replayed with RHI. That is what box-shadow,
	// filter and mask-image read back.
	//
	// backdrop-filter is the exception and cannot work that way: what it reads is the game, the
	// editor viewport and any UMG beneath us, none of which we own. It goes through Slate's
	// post-process element instead, which blurs the backbuffer in place.
	//
	virtual Rml::LayerHandle PushLayer() override;
	virtual void CompositeLayers(Rml::LayerHandle Source, Rml::LayerHandle Destination, Rml::BlendMode BlendMode,
		Rml::Span<const Rml::CompiledFilterHandle> Filters) override;
	virtual void PopLayer() override;
	virtual Rml::TextureHandle SaveLayerAsTexture() override;

	/**
	 * mask-image. RmlUi renders the mask decorators into a layer of their own and asks for it
	 * back as a filter, which is then applied when the masked layer composites.
	 */
	virtual Rml::CompiledFilterHandle SaveLayerAsMaskImage() override;

	virtual Rml::CompiledFilterHandle CompileFilter(const Rml::String& Name,
		const Rml::Dictionary& Parameters) override;
	virtual void ReleaseFilter(Rml::CompiledFilterHandle Filter) override;

	//
	// Shaders: the gradient decorators, and nothing else so far.
	//
	virtual Rml::CompiledShaderHandle CompileShader(const Rml::String& Name,
		const Rml::Dictionary& Parameters) override;
	virtual void RenderShader(Rml::CompiledShaderHandle Shader, Rml::CompiledGeometryHandle Geometry,
		Rml::Vector2f Translation, Rml::TextureHandle Texture) override;
	virtual void ReleaseShader(Rml::CompiledShaderHandle Shader) override;

private:
	struct FTexture
	{
		/** Only set for a saved layer, which has to stay a render target. */
		TStrongObjectPtr<UTexture> Texture;
		FSlateBrush Brush;
		FSlateResourceHandle Handle;
		/** Set instead of Texture for pixels we generated; owns its Slate resource. */
		TSharedPtr<struct FSlateDynamicImageBrush> DynamicBrush;

		/**
		 * Drops Handle before DynamicBrush releases its resource. Slate frees a dynamic texture only when no
		 * other handle shares it and never checks again, so a handle outliving the brush leaks the texture.
		 */
		~FTexture() { Handle = FSlateResourceHandle(); }

		/**
		 * The pixels are straight alpha rather than premultiplied.
		 *
		 * True only for a texture the game registered, which is an engine UTexture nobody
		 * premultiplied. Everything decoded or generated here is premultiplied on the way in,
		 * because that is what every blend state downstream expects.
		 */
		bool bStraightAlpha = false;
	};

	FTexture* FindTexture(Rml::TextureHandle Handle);
	/**
	 * Wraps an engine texture as a Folio texture.
	 *
	 * bStraightAlpha says whose pixels these are. A layer Folio rendered into is premultiplied like
	 * everything else it makes; a texture the game handed over is whatever the importer produced,
	 * which is straight.
	 */
	Rml::TextureHandle RegisterTexture(UTexture* Texture, FIntPoint Size, bool bStraightAlpha = false);

	/** Builds a brush over a Slate dynamic image resource, avoiding the UTexture path entirely. */
	static TSharedPtr<struct FSlateDynamicImageBrush> MakeDynamicBrush(const FString& Name, const void* Bgra,
		FIntPoint Size);

	/** Registers decoded bytes as a texture without creating a UObject for them. */
	struct FSpareBake;
	/** Spare, when given, supplies the texture and Slate name to rewrite instead of making new ones. */
	Rml::TextureHandle RegisterPixels(const void* Bgra, FIntPoint Size, FSpareBake* Spare = nullptr);
	static void RewritePixels(UTexture2D* Texture, const void* Bgra, FIntPoint Size);

	/** Registers a baked sheet as a field page if it has a sidecar. Zero if it is ordinary art. */
	Rml::TextureHandle LoadFieldAtlas(const Rml::String& Source, const TArray64<uint8>& Bgra, FIntPoint Size);

	/**
	 * Field pages that came from a file rather than from the font engine.
	 *
	 * A glyph atlas is owned by the font engine and released through ReleaseAtlasHandle. A baked
	 * vector sheet arrives through LoadTexture, so RmlUi owns it and releases it through
	 * ReleaseTexture - which has to know to look somewhere other than the ordinary texture map.
	 */
	TSet<Rml::TextureHandle> FieldAtlasesFromFile;

	/** The texture for a fill pattern path, loaded once. Null when it could not be used. */
	UTexture* ResolveFillTexture(const std::string& Path);
	TMap<FString, TStrongObjectPtr<UTexture>> FillTextures;

	/** Every source LoadTexture has read, against the file's timestamp when it read it. */
	TMap<FString, FDateTime> LoadedTextureTimes;

	/**
	 * When a texture source was last written, or a zero time if it cannot be told.
	 *
	 * A field atlas is two files, so the sidecar's time counts as the atlas's: re-baking writes
	 * both, and reading only the image would miss a change to the field parameters.
	 */
	static FDateTime TextureFileTime(const Rml::String& Source);

	/** Hands a saved layer to RmlUi as an ordinary texture. */
	Rml::TextureHandle RegisterRenderTarget(class UTextureRenderTarget2D* Target);

	/** Composites the bottom layer into a world document's recording, as one quad textured with the result. */
	void RecordLayerComposite(float BlurSigma, TArrayView<const Folio::FColourFilter> Colour,
		class UTextureRenderTarget2D* Mask, TConstArrayView<Folio::FLayerPass> Passes);

	/**
	 * Draws the bottom layer into Slate, which is what sits below it.
	 *
	 * RmlUi's stack always has one more layer than the backend pushes: the one it composites the
	 * first PushLayer into is the screen. Without this a filter at the top of a document resolves
	 * correctly and is then dropped, so the element and everything inside it renders as nothing.
	 */
	void CompositeLayerToSlate(float BlurSigma, TArrayView<const Folio::FColourFilter> Colour = {},
		class UTextureRenderTarget2D* Mask = nullptr, TConstArrayView<Folio::FLayerPass> Passes = {});

	/** backdrop-filter: blur, through Slate's post-process element, which reads the backbuffer. */
	void BlurBackdrop(float Sigma, bool bOutside);

	/** backdrop-filter: shader(...), through a custom Slate element that reads and rewrites the backbuffer. */
	void FilterBackdrop(TArray<Folio::FLayerPass> Passes);

	/** Carried between the two composites backdrop-filter issues, so the clipped one does the work. */
	TArray<Folio::FLayerPass> PendingBackdropPasses;

	bool bAnimatedBackdropDrawn = false;

	/** Backdrop passes Slate has been handed. It holds them weakly, so they live here until drawn. */
	struct FHeldBackdrop
	{
		uint64 Frame = 0;
		TSharedPtr<class ICustomSlateElement, ESPMode::ThreadSafe> Element;
	};
	TArray<FHeldBackdrop> HeldBackdrops;

	/** Carried between the two composites backdrop-filter issues, so the clipped one does the work. */
	float PendingBackdropSigma = 0.0f;
	/** Set when that pending blur is outside-blur, whose region is the viewport minus the element. */
	bool bPendingBackdropOutside = false;

	/** A resolved layer waiting for Slate to read it, which it does at the end of the frame. */
	struct FLayerComposite
	{
		TStrongObjectPtr<class UTextureRenderTarget2D> Target;
		FSlateBrush Brush;
		FSlateResourceHandle Handle;
	};

	/** Held for the frame, because Slate reads the textures after the last draw call is issued. */
	TArray<FLayerComposite> LayerComposites;

	/**
	 * Composited targets of earlier documents, waiting to go back to the pool. Not before the next frame:
	 * Slate draws this frame's composites after every document has rendered, and a target handed to a later
	 * document now would be drawn over first.
	 */
	TArray<TPair<TStrongObjectPtr<class UTextureRenderTarget2D>, uint64>> CompositesToReturn;

	/** Holds this document's composites for return, and returns those from an earlier frame. */
	void RetireLayerComposites();

	/** The 1x1 white texture itself, for the layer path, which draws without Slate. */
	UTexture2D* GetWhiteTexture();

	/** Builds a texture from premultiplied BGRA bytes. */
	static UTexture2D* CreateTexture(const void* Bgra, FIntPoint Size);

	void ApplyClipping();

	/** Hands the scissor to whatever recording is open, for the offscreen paths. */
	void ApplyRecordedScissor();

	/** Draws compiled geometry with an explicit resource, optionally renormalising UVs. */
	/**
	 * The geometry's vertices in document space, with any RCSS transform already applied.
	 *
	 * Returns the compiled vertices untouched when there is no transform, so the common case copies
	 * nothing. The offset comes back separately because a recording and a layer both take one.
	 */
	/** The transform a recorded draw folds into its vertices, so a transformed draw is not copied to place it first. */
	const FSlateRenderTransform* RecordedTransform() const { return bHasTransform ? &RmlTransform : nullptr; }

	const TArray<FSlateVertex>& PositionedVertices(const FCompiledGeometry& Compiled,
		Rml::Vector2f Translation, FVector2f& OutOffset);

	void DrawGeometry(const FCompiledGeometry& Compiled, Rml::Vector2f Translation,
		const FSlateResourceHandle& Resource, const FVector2f UvScale, bool bStraightAlpha = false,
		bool bTiles = false, bool bTextureStraightAlpha = false, FVector2f UvOrigin = FVector2f::ZeroVector);

	/** The texture for a gradient at this size, generated on first use and cached. */
	/** The baked gradient for a box size. Returns the record rather than the Slate handle alone, because
	 *  the recording path needs the UTexture and the Slate path needs the handle. */
	const FTexture* GetGradientTexture(Rml::CompiledShaderHandle Shader, FVector2f BoxOrigin, FVector2f BoxSize);

	Rml::TextureHandle GetTransparentTexture();

	struct FShader
	{
		Folio::FGradient Gradient;
		/** Set instead of the gradient for `decorator: shader(...)`. */
		Folio::FShaderEffect Effect;
		/** The element box, in pixels, as RmlUi reported it when the shader was compiled. */
		FIntPoint Dimensions = FIntPoint(1, 1);
		/** One baked texture per box size the gradient is asked for. A shader paints one geometry, so its box origin never changes. */
		TMap<FIntPoint, Rml::TextureHandle> Baked;
		/** For a gradient, the BakedGradients entries behind Baked, one use each. */
		TArray<uint64> SharedBakes;
	};

	/**
	 * Gradient bakes shared between shader handles, keyed by the gradient's parameters and size.
	 *
	 * RmlUi recompiles a gradient whenever its element's opacity changes (opacity rides on the
	 * vertex colours, so the parameters come out identical). Keyed by handle, every frame of a
	 * fade would bake a new texture, and garbage collection freeing thousands at once stalls the GPU.
	 */
	struct FBakedGradient
	{
		Rml::TextureHandle Texture = 0;
		int32 Users = 0;
		int64 Bytes = 0;
	};
	TMap<uint64, FBakedGradient> BakedGradients;
	/** Bakes no shader holds any more, oldest first, and the bytes they hold between them. */
	TArray<uint64> UnusedGradients;
	int64 UnusedGradientBytes = 0;
	static uint64 GradientKey(const Folio::FGradient& Gradient, FVector2f BoxOrigin, FVector2f BoxSize, FIntPoint TextureSize);
	void ReleaseBakedGradient(uint64 Key);

	/**
	 * An evicted gradient bake's texture and Slate name, kept for the next bake of the same size.
	 *
	 * A gradient whose stops are bound (a filling wheel) bakes every frame. Rewriting a retired texture
	 * keeps those from piling up as garbage, which garbage collection would free in one GPU-stalling burst.
	 */
	struct FSpareBake
	{
		TStrongObjectPtr<UTexture2D> Texture;
		FName Name;
		FIntPoint Size = FIntPoint::ZeroValue;
		uint64 Frame = 0;
	};
	TArray<FSpareBake> SpareBakes;
	/** The spare TakeSpareBake handed out, held until RegisterPixels has used it. */
	FSpareBake TakenSpare;
	void RetireBake(Rml::TextureHandle Handle);
	FSpareBake* TakeSpareBake(FIntPoint Size);

	/** The texture for a shader effect, generated on first use. */
	const FTexture* GetEffectTexture(Rml::CompiledShaderHandle Shader);

	/**
	 * One distance-field page, and the material instance that resolves it.
	 *
	 * The instance carries the page's texture and its field parameters, so a draw is a resource
	 * handle swap rather than a different code path. Effect aliases share the page and differ only
	 * in the parameters, which is why the texture is shared rather than owned.
	 */
	struct FMsdfPage
	{
		TStrongObjectPtr<UTexture2D> Texture;
		Folio::FMsdfAtlasParams Params;
	};

	struct FMsdfBinding
	{
		TSharedPtr<FMsdfPage> Page;
		Folio::FMsdfEffectParams Effect;
		TStrongObjectPtr<class UMaterialInstanceDynamic> Material;
		FSlateBrush Brush;
		FSlateResourceHandle Handle;
	};

	/** The binding for a handle, with no material built. Null if the handle is not a field page. */
	FMsdfBinding* FindMsdfBinding(Rml::TextureHandle Handle);

	/** Builds the material instance for a binding on first draw, so a page that is never drawn
	    costs nothing. Null if the material asset is missing. */
	FMsdfBinding* ResolveMsdfBinding(Rml::TextureHandle Handle);

	/**
	 * Packs a binding into the layer shader's MsdfField and MsdfEffect. bLinearTarget is for a target
	 * that blends in linear light, where hinted coverage needs no gamma correction.
	 */
	static void PackMsdfParameters(const FMsdfBinding& Binding, FVector4f& OutField, FVector4f& OutEffect,
		bool bLinearTarget = false);

	TMap<Rml::TextureHandle, TUniquePtr<FMsdfBinding>> MsdfBindings;
	/** Loaded once on the first field page. */
	TStrongObjectPtr<class UMaterialInterface> MsdfMaterial;
	bool bMsdfMaterialChecked = false;

	TMap<Rml::CompiledGeometryHandle, TUniquePtr<FHeldGeometry>> Geometries;
	TMap<Rml::TextureHandle, TUniquePtr<FTexture>> Textures;
	TMap<Rml::CompiledShaderHandle, TUniquePtr<FShader>> Shaders;

	/** Scissor state saved and restored around a clip mask, which shares the clip stack. */
	TOptional<FSlateRect> ClipMaskRect;

	/** Only the blur is implemented; the rest are recorded so the handles stay paired. */
	struct FFilter
	{
		Rml::String Name;
		float Sigma = 0.0f;
		/** Folio's outside-blur: the element's box is a hole, not the region blurred. */
		bool bOutside = false;
		/** Set for the eight per-texel filters, which run on the resolved layer before the blur. */
		TOptional<Folio::FColourFilter> Colour;

		/** Set for glow, drop-shadow and a game's shader filter, which run as passes of their own after the blur. */
		TOptional<Folio::FLayerPass> Pass;

		/**
		 * The layer a mask-image was drawn into, held until the filter is released.
		 *
		 * A strong reference rather than a pool loan: the filter outlives the layer it came from, and
		 * the pool would otherwise hand this straight to the next layer and clear it.
		 */
		TStrongObjectPtr<UTextureRenderTarget2D> Mask;
	};

	TMap<Rml::CompiledFilterHandle, FFilter> Filters;

	FFolioLayerStack Layers;

	/** Set between BeginSurface and EndSurface, where the bottom layer is the destination. */
	bool bSurface = false;

	//
	// Text held back from a supersampled surface.
	//

	TArray<FDeferredField> DeferredFields;

	/** Set by BeginSurface when the caller will draw the held-back text itself. */
	bool bDeferFields = false;

	/** Whether this draw is one to hold back: text, on the surface itself, with no stencil in play. */
	bool ShouldDeferField() const;

	/** The rectangle a set of vertices covers, in whatever space they are in. */
	static FSlateRect BoundsOf(const TArray<FSlateVertex>& Vertices, FVector2f Offset);

	/**
	 * Puts back any held-back run this draw would land on top of, in the order the runs arrived.
	 *
	 * Held-back text is drawn over the whole surface, so anything the document paints over it would
	 * come out underneath. Every draw into the surface is tested against what is waiting, and a run
	 * that something covers goes back into the layer where it belongs - supersampled, like the rest of
	 * that element. Text nothing covers, which is nearly all of it, stays native.
	 *
	 * DepthFromTop is where the draw doing the covering is going: zero for the surface itself, and one
	 * for a layer compositing down into it.
	 */
	void FlushCoveredFields(const FSlateRect& Bounds, int32 DepthFromTop = 0);

	/**
	 * Takes the glyphs a rectangle covers out of a run, leaving the rest of it held back.
	 *
	 * A run is a whole line, and its bounds are that line's; a card overlapping one word at the end of
	 * it would otherwise put the entire sentence through the target. False when the run is not a plain
	 * list of glyph quads, or when the rectangle covers all of it or none of it, and the caller then
	 * deals with the run whole.
	 */
	bool SplitCoveredGlyphs(FDeferredField& Field, const FSlateRect& Bounds, FDeferredField& OutCovered);

	/** Records one held-back run into the surface at its own clip. */
	void ReturnFieldToLayer(const FDeferredField& Field, int32 DepthFromTop);

	/**
	 * The size a layer is allocated at, and the origin its contents are offset by.
	 *
	 * RmlUi renders into a layer in document coordinates, and the layer only covers the
	 * scissor region, so geometry has to be shifted by the region's top-left to land inside
	 * the target.
	 */
	FIntPoint LayerOrigin = FIntPoint::ZeroValue;

	int32 LayerDepth = 0;

	/**
	 * Where the recording stood when each layer the direct path refused was pushed.
	 *
	 * A refused layer's geometry still reaches the recording, which is what keeps a filtered element
	 * visible rather than dropping it. A mask layer is the one case where that is wrong: its decorators
	 * are not the element, and left in the recording they paint over it.
	 */
	TArray<int32> RecordedLayerMarks;

	Rml::TextureHandle TransparentTexture = 0;

	bool bRecordingLossy = false;
	bool bRecordingQuiet = false;

	/** A screen recording's list while a layer is open: the layer is drawn as a surface's is, offscreen. */
	FFolioDrawList* SuspendedDrawList = nullptr;

	/** A screen recording's clip mask: whether later draws test it, which side, and how many masks it has set. */
	bool bRecordMaskEnabled = false;
	bool bRecordMaskInverted = false;
	int32 RecordMaskSets = 0;

	/** Reused every draw call so a frame of UI does not allocate per element. */
	TArray<FSlateVertex> ScratchVertices;

	/** The record the current frame is copied into, if any, and the Slate layer it started on. */
	FPaintRecord* PaintRecording = nullptr;
	int32 RecordingBaseLayer = 0;

	/** Bumped whenever a texture is released, which a recorded draw may name. */
	uint64 TextureEpoch = 0;

	/** Adds a draw to the record, joining the previous one when Slate would batch them together anyway. */
	void RecordVerts(const FSlateResourceHandle& Resource, ESlateDrawEffect Effect, ESlateBatchDrawFlag Flags,
		const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices);
	void RecordClip(bool bPush, const FSlateRect& Clip);
	void SpoilRecording();

	/**
	 * A 1x1 white texture, for the geometry RmlUi draws with no texture of its own, which is
	 * most of a document: backgrounds, borders and gradients all arrive untextured.
	 */
	const FSlateResourceHandle& GetWhiteHandle();

	TSharedPtr<struct FSlateDynamicImageBrush> WhiteBrush;

	/**
	 * Dynamic brushes released off the game thread, held until it next draws. Slate frees their resource
	 * on the game thread only.
	 */
	TArray<TSharedPtr<struct FSlateDynamicImageBrush>> BrushesForGameThread;
	void KeepBrushForGameThread(Rml::TextureHandle Handle);
	void ReleaseBrushesOnGameThread();
	/** The layer path draws with RHI and needs a real texture, not a Slate resource. */
	TStrongObjectPtr<UTexture2D> WhiteTexture;
	FSlateResourceHandle WhiteHandle;

	FSlateWindowElementList* ElementList = nullptr;

	/**
	 * Where render calls go when there is no Slate to draw into.
	 *
	 * Non-null exactly while recording, which is what every draw path tests to decide where it belongs.
	 */
	FFolioDrawList* DrawList = nullptr;
	FGeometry Geometry;

	/** Needed to size a layer when nothing has set a scissor region. */
	FIntPoint ContextSize = FIntPoint(1, 1);
	int32 LayerId = 0;

	/** Multiplies every vertex the frame emits. One while recording, which has no caller to fade it. */
	float FrameAlpha = 1.0f;
	int32 MaxLayerId = 0;

	bool bScissorEnabled = false;
	bool bClipPushed = false;
	/** The clip on Slate's stack while bClipPushed. */
	FSlateRect PushedClip;
	Rml::Rectanglei ScissorRegion;

	/** RmlUi's current transform when it is affine, as Slate can express it. */
	FSlateRenderTransform RmlTransform;
	bool bHasTransform = false;

	/**
	 * RmlUi's current transform when it has perspective: w varies across the element, as under
	 * perspective() with rotateX or rotateY. Geometry is then projected on the CPU by
	 * ProjectGeometry and drawn as if untransformed, with bHasTransform false.
	 */
	Rml::Matrix4f ProjectiveMatrix;
	bool bProjective = false;

	/**
	 * Geometry with the perspective transform applied, in document space.
	 *
	 * Each triangle is projected through the full matrix with the divide by w. Slate interpolates
	 * texture coordinates and colours linearly in screen space, which under perspective bends a
	 * gradient or an image along the triangle's diagonal; a triangle whose depth varies enough to
	 * show it is subdivided first, so each piece is small enough for linear to be right.
	 */
	void ProjectGeometry(const FCompiledGeometry& Source, Rml::Vector2f Translation, FCompiledGeometry& Out) const;

	/** ProjectGeometry for geometry that outlives the draw: worked out again only when it moved. */
	const FCompiledGeometry& ProjectKept(const FHeldGeometry& Source, Rml::Vector2f Translation) const;

	/** Reused by ProjectGeometry, so a frame does not allocate per transformed element. */
	FCompiledGeometry ProjectedScratch;

	/** RmlUi's current transform as given, and whether it does more than translate. */
	Rml::Matrix4f SkirtMatrix;
	bool bDistorting = false;

	/** Copies Source with its skirt placed for the current transform, so it stays a screen pixel wide. */
	void WidenSkirt(const FCompiledGeometry& Source, Rml::Vector2f Translation, FCompiledGeometry& Out) const;

	/** Reused by WidenSkirt. */
	FCompiledGeometry WidenedScratch;

	/**
	 * A layer opened on Slate's path for a clip mask under a transform, which a clipping quad cannot follow.
	 * Draws go into it with the mask as a stencil until the mask is turned off, then it composites to Slate.
	 */
	bool bClipLayerOpen = false;
	void OpenClipLayer();
	void CloseClipLayer();

	uint64 NextHandle = 1;
};
