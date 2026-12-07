#pragma once

#include "FolioCore/FolioCoreAPI.h"

#include "FolioCore/MsdfTextureSink.h"
#include "FolioCore/MsdfTypes.h"

#include <memory>
#include <string>
#include <vector>

#include "FolioCore/MsdfCache.h"

#include <RmlUi/Core/FontEngineInterface.h>

namespace Folio
{
	class FFolioFontFace;

	/// Shared bytes of a font file. Declared in FolioFontFace.h.
	using FFontData = std::shared_ptr<const std::vector<unsigned char>>;

	/// Asked about every glyph of a string as it is turned into quads, so a caller can fade,
	/// move or drop individual characters without giving up shaping, kerning or ligatures.
	///
	/// RmlUi's own text path has no route to this: a string is one colour, and its geometry is
	/// generated once and cached, so per-character state that changes every frame cannot reach
	/// it. Anything wanting that renders the laid-out lines itself through GenerateStringPainted.
	class IGlyphPainter
	{
	public:
		virtual ~IGlyphPainter() = default;

		/// CharIndex counts codepoints from the start of the string being generated. Every glyph
		/// of a cluster reports the same one, so a ligature or an attached mark is never half
		/// revealed.
		///
		/// Alpha multiplies whatever colour the pass is drawing with, which is what makes an
		/// outline or a shadow fade with the glyph it decorates rather than staying behind. Offset
		/// is in pixels and moves the glyph alone, leaving the pen where the shaper put it.
		///
		/// Returning false drops the glyph entirely, which is cheaper than drawing it clear.
		virtual bool PaintGlyph(unsigned int CharIndex, float& OutAlpha, Rml::Vector2f& OutOffset) const = 0;

		/// A character to draw in this one's place, centred on its advance, or 0 for the real one.
		/// Layout is untouched: the pen still moves by the real glyph's advance. A substitute the
		/// face has no glyph for draws nothing.
		virtual char32_t SubstituteGlyph(unsigned int /*CharIndex*/) const { return 0; }

		/// True when PaintGlyph may return a nonzero offset. Glyphs that move by fractions of a
		/// pixel cannot be pixel-grid bitmaps, so the string is drawn from distance fields instead.
		virtual bool MovesGlyphs() const { return false; }
	};

	/// Replaces RmlUi's FreeType font engine with one that renders from multi-channel distance
	/// fields, so text stays sharp at any size, any DPI and under any transform scale.
	///
	/// Install it with Rml::SetFontEngineInterface before Rml::Initialise. Both builds set
	/// RMLUI_FONT_ENGINE to none, which makes Initialise fail loudly if that is forgotten rather
	/// than falling back to something that silently draws nothing.
	class FOLIOCORE_API FFolioFontEngine final : public Rml::FontEngineInterface
	{
	public:
		explicit FFolioFontEngine(IMsdfTextureSink& InSink, const FMsdfAtlasParams& InParams = {}, int InPageSize = 1024);

		/// The engine the host built, or null before it has. Rml::GetFontEngineInterface() would
		/// answer the same question, except that it reads a global belonging to whichever module
		/// asks and only one of them ever set it.
		static FFolioFontEngine* Get();

		/// Installs the field cache. Fields survive between runs, which matters because generating
		/// one costs a few milliseconds and a screen can want hundreds. Set it before loading any
		/// face; the store must outlive the engine.
		void SetCacheStore(IMsdfCacheStore* Store);

		/// False when FreeType would not start, in which case every face load fails and nothing
		/// renders. Worth checking at startup rather than inferring it from the silence.
		bool IsValid() const;
		~FFolioFontEngine() override;

		FFolioFontEngine(const FFolioFontEngine&) = delete;
		FFolioFontEngine& operator=(const FFolioFontEngine&) = delete;

		/// Rml::Shutdown calls this, not ReleaseFontResources, and then checks that no callback
		/// texture survived it.
		void Shutdown() override;

		bool LoadFontFace(const Rml::String& FileName, int FaceIndex, bool bFallbackFace,
			Rml::Style::FontWeight Weight) override;
		bool LoadFontFace(Rml::Span<const Rml::byte> Data, int FaceIndex, const Rml::String& Family,
			Rml::Style::FontStyle Style, Rml::Style::FontWeight Weight, bool bFallbackFace) override;

		Rml::FontFaceHandle GetFontFaceHandle(const Rml::String& Family, Rml::Style::FontStyle Style,
			Rml::Style::FontWeight Weight, int Size) override;

		/// Drives opsz from the size in dp, which is what an optical size means, so text set at
		/// 16dp keeps one design and one set of advances at every dp ratio.
		Rml::FontFaceHandle GetFontFaceHandle(const Rml::String& Family, Rml::Style::FontStyle Style,
			Rml::Style::FontWeight Weight, int Size, float DpRatio) override;

		Rml::FontEffectsHandle PrepareFontEffects(Rml::FontFaceHandle Handle,
			const Rml::FontEffectList& FontEffects) override;

		/// Resolves lengths written in dp against DpRatio, and in em against the face's size.
		Rml::FontEffectsHandle PrepareFontEffects(Rml::FontFaceHandle Handle,
			const Rml::FontEffectList& FontEffects, float DpRatio) override;

		const Rml::FontMetrics& GetFontMetrics(Rml::FontFaceHandle Handle) override;

		int GetStringWidth(Rml::FontFaceHandle Handle, Rml::StringView String,
			const Rml::TextShapingContext& TextShapingContext, Rml::Character PriorCharacter) override;

		/// The same width before it is rounded. Advances accumulate in fractional pixels, so a line
		/// measured at twice the dp ratio is exactly twice as wide and breaks in the same places.
		float GetStringWidthExact(Rml::FontFaceHandle Handle, Rml::StringView String,
			const Rml::TextShapingContext& TextShapingContext, Rml::Character PriorCharacter) override;

		/// Where a caret sits before each byte of a single-direction run, measured from the run's
		/// start edge: the left for left to right, the right for right to left. Taken from the
		/// shaped glyphs, so a joined Arabic letter measures as it is drawn, and a ligature's
		/// advance is shared between the characters it stands for.
		void GetCaretOffsets(Rml::FontFaceHandle Handle, Rml::StringView String,
			const Rml::TextShapingContext& TextShapingContext, Rml::Vector<float>& OutOffsets) override;

		/// The Unicode Bidirectional Algorithm over a paragraph, for RmlUi's line layout and text
		/// input. Null when nothing in it can move.
		Rml::UniquePtr<Rml::BidiParagraph> AnalyseBidi(Rml::StringView Text, Rml::Style::Direction Direction) override;

		int GenerateString(Rml::RenderManager& RenderManager, Rml::FontFaceHandle FaceHandle,
			Rml::FontEffectsHandle FontEffectsHandle, Rml::StringView String, Rml::Vector2f Position,
			Rml::ColourbPremultiplied Colour, float Opacity,
			const Rml::TextShapingContext& TextShapingContext, Rml::TexturedMeshList& MeshList) override;

		/// GenerateString with a say in every glyph. The width returned is the string's, unchanged
		/// by whatever the painter did, so a line still measures the same whether it is half faded
		/// in or not and text never moves as it appears.
		int GenerateStringPainted(Rml::RenderManager& RenderManager, Rml::FontFaceHandle FaceHandle,
			Rml::FontEffectsHandle FontEffectsHandle, Rml::StringView String, Rml::Vector2f Position,
			Rml::ColourbPremultiplied Colour, float Opacity, const Rml::TextShapingContext& TextShapingContext,
			const IGlyphPainter& Painter, Rml::TexturedMeshList& MeshList);

		int GetVersion(Rml::FontFaceHandle Handle) override;

		void ReleaseFontResources() override;

		/// Registers a variable font file under a family name with some axes pinned.
		///
		/// GetFontFaceHandle only receives family, style, weight and size, so an axis RCSS cannot
		/// express has to be baked into a family: register "Inter Condensed" with wdth at 75 and
		/// markup then asks for it by name. wght and opsz need none of this - they are driven from
		/// font-weight and font-size directly.
		bool RegisterVariableFace(const Rml::String& FileName, const Rml::String& Family,
			Rml::Style::FontStyle Style, const FVariationCoords& PinnedAxes, bool bFallbackFace = false);

		/// Turns OpenType shaping on or off, which is what decides whether ligatures, GPOS
		/// kerning, contextual forms and mark attachment happen at all.
		///
		/// On by default wherever HarfBuzz is available. Off falls back to one glyph per codepoint
		/// kerned from the legacy `kern` table, which is what RmlUi's own engine does. Text will
		/// reflow when this changes, so it is a diagnostic, not a setting to animate.
		void SetComplexShaping(bool bEnabled);

		/// Whether this build has a shaper at all.
		static bool IsComplexShapingAvailable();

		/// Text set at this many physical pixels or fewer is drawn from FreeType's hinted bitmaps
		/// rather than distance fields, where the renderer can draw them one pixel to one pixel.
		/// Zero turns the hinted path off. Layout is unaffected either way: both paths use the
		/// same unhinted advances, so changing this never moves a line break.
		void SetHintingThreshold(float MaxPixels);
		float GetHintingThreshold() const;

		/// One line naming the engine, its faces and what they have cost so far. Behind
		/// uipreview --font-report and the folio.Font.Report console command, so that "is the
		/// distance-field engine actually running" has an answer that is not a debugger.
		std::string GetReport() const;

	private:
		struct FFaceEntry;
		struct FHandle;
		struct FEffectLayer;
		struct FLaidGlyph;
		struct FLayout;

		FFaceEntry* FindFace(const Rml::String& Family, Rml::Style::FontStyle Style, Rml::Style::FontWeight Weight);
		FHandle* ResolveHandle(Rml::FontFaceHandle Handle);
		FFolioFontFace* GetInstance(FFaceEntry& Entry, const FVariationCoords& Coords);

		/// @return A face that can draw this codepoint when the handle's own cannot, or null when
		///	no registered face can either. Answers are remembered on the handle.
		FFolioFontFace* FindGlyphFallback(FHandle& Resolved, char32_t Codepoint);

		/// Shapes a whole string into glyphs in visual order, each with the face it comes from.
		///
		/// Characters are given to faces first, since shaping is per face: a run shaped against a
		/// face with no glyph for half of it cannot be repaired by substitution. Then the bidi
		/// algorithm orders the string's runs, and within each run every stretch of one face and
		/// one script is shaped with the characters around it as context. Cached per handle.
		const FLayout& LayoutString(FHandle& Resolved, Rml::StringView String,
			const Rml::TextShapingContext& TextShapingContext);

		/// Whether a string is drawn from hinted bitmaps rather than fields.
		bool ShouldHint(const FHandle& Resolved, Rml::FontEffectsHandle EffectsHandle,
			const Rml::TextShapingContext& TextShapingContext, const IGlyphPainter* Painter) const;

		/// One pass over a string. Effects are the same glyphs read at a different threshold, so
		/// they run through here too, with Effect naming which alias to sample.
		int AppendPass(Rml::RenderManager& RenderManager, FHandle& Resolved, Rml::StringView String,
			Rml::Vector2f Position, Rml::ColourbPremultiplied Colour,
			const Rml::TextShapingContext& TextShapingContext, const FMsdfEffectParams* Effect,
			const IGlyphPainter* Painter, bool bHinted, Rml::TexturedMeshList& MeshList);

		int GenerateInternal(Rml::RenderManager& RenderManager, Rml::FontFaceHandle FaceHandle,
			Rml::FontEffectsHandle FontEffectsHandle, Rml::StringView String, Rml::Vector2f Position,
			Rml::ColourbPremultiplied Colour, float Opacity, const Rml::TextShapingContext& TextShapingContext,
			const IGlyphPainter* Painter, Rml::TexturedMeshList& MeshList);
		FVariationCoords BuildCoords(const FFaceEntry& Entry, Rml::Style::FontWeight Weight, float OpticalSize) const;
		bool RegisterFace(FFontData Data, int FaceIndex, const Rml::String& Family,
			Rml::Style::FontStyle Style, Rml::Style::FontWeight Weight, bool bFallbackFace,
			const FVariationCoords& PinnedAxes);
		/// Reads a file through RmlUi's file interface, so mounts resolve and a packaged build works.
		FFontData ReadFontFile(const Rml::String& FileName) const;
		void BuildShaper();

		struct FImpl;
		std::unique_ptr<FImpl> Impl;
	};
}
