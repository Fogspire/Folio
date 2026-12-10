#pragma once

#include "FolioCore/MsdfTextureSink.h"
#include "FolioCore/MsdfTypes.h"

#include "FolioCore/MsdfCache.h"

#include "MsdfAtlas.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <RmlUi/Core/CallbackTexture.h>
#include <RmlUi/Core/Texture.h>

#include <ft2build.h>
#include FT_FREETYPE_H

namespace Folio
{
	/// One variable axis a font file declares, in design units.
	struct FVariationAxis
	{
		char Tag[5] = { 0, 0, 0, 0, 0 };
		float Minimum = 0.0f;
		float Default = 0.0f;
		float Maximum = 0.0f;
	};

	/// A glyph rasterized by FreeType at one pixel size with hinting, in a coverage atlas.
	///
	/// Positions are whole pixels: Left is from the pen to the bitmap's left edge, Top from the
	/// baseline up to its top edge, as FreeType reports them.
	struct FRasterGlyph
	{
		int Left = 0;
		int Top = 0;
		int Width = 0;
		int Height = 0;
		int AtlasX = 0;
		int AtlasY = 0;
		std::uint16_t Page = 0;
		/// True for a glyph with no ink at this size, such as a space.
		bool bEmpty = false;
	};

	/// The bytes of a font file, shared by every instance cut from it.
	///
	/// FreeType keeps reading the buffer for the life of a face, and a variable file produces one
	/// face per coordinate set, so the data outlives any single face and is reference counted
	/// rather than copied per instance - Inter is close to a megabyte.
	using FFontData = std::shared_ptr<const std::vector<unsigned char>>;

	/// One font file at one fixed set of variation coordinates.
	///
	/// Everything here is size-independent. A face owns a single atlas whose fields serve every
	/// font size it is ever asked for, which is the point of the approach: 13 dp and 96 dp cost
	/// one atlas, not two. Two *weights* are two faces, because the outlines genuinely differ.
	class FFolioFontFace
	{
	public:
		FFolioFontFace(FT_Library Library, FMsdfAtlasSet& InAtlas);
		~FFolioFontFace();

		FFolioFontFace(const FFolioFontFace&) = delete;
		FFolioFontFace& operator=(const FFolioFontFace&) = delete;

		/// Opens the file and applies the coordinates. Passing none leaves the face at whatever
		/// instance the file names as its default.
		bool Load(FFontData Data, int InFaceIndex, const FVariationCoords& Coords);

		/// Axes the file declares. Empty for a static face, or when FreeType was built without
		/// variation support - probed rather than assumed, because that build option is the
		/// difference between a variable font working and silently rendering one instance.
		const std::vector<FVariationAxis>& GetAxes() const { return Axes; }
		bool IsVariable() const { return !Axes.empty(); }
		const FVariationCoords& GetCoords() const { return Coords; }

		/// The file this instance was cut from, for a shaper that reads the tables itself rather
		/// than through FreeType.
		const FFontData& GetData() const { return Data; }
		int GetFaceIndex() const { return FaceIndex; }

		/// Attaches this instance to the store. Cached fields are read on the first glyph request
		/// rather than here, so a face that is registered but never drawn costs nothing.
		void SetCache(IMsdfCacheStore* InStore, std::string InKey);
		/// Writes back anything generated this run. Nothing happens if the cache was complete.
		void FlushCache();

		int GetCacheHits() const { return CacheHits; }
		int GetCacheMisses() const { return CacheMisses; }

		unsigned int GetGlyphIndex(char32_t Codepoint) const;

		/// Generates the field on first request. Null only if the glyph cannot be rendered at all.
		const FGlyphBox* GetOrAppendGlyph(unsigned int GlyphIndex);

		/// Makes the fields of every glyph here the face does not have yet, on several threads, so the GetOrAppendGlyph
		/// that follows finds them. A string in a script seen for the first time otherwise makes its glyphs one at a
		/// time, at a few milliseconds each.
		void PrepareGlyphs(const std::vector<unsigned int>& GlyphIndices);

		/// The glyph hinted and rasterized at one pixel size, generated on first request into the
		/// coverage atlas. Null only if FreeType cannot render it or the atlas is full.
		///
		/// Hinting is FreeType's light autohinter: it snaps heights and horizontal stems to the
		/// pixel grid and leaves widths alone, so a glyph still fits the unhinted advance that
		/// layout measured it with.
		const FRasterGlyph* GetOrRasterGlyph(unsigned int GlyphIndex, int PixelSize, FMsdfAtlas& CoverageAtlas);
		int GetRasterGlyphCount() const { return int(RasterGlyphs.size()); }

		/// Kerning between two glyphs in em, from the legacy `kern` table. Modern faces kern
		/// through GPOS, which FreeType does not expose and which needs a shaper.
		float GetKerningEm(unsigned int LeftGlyph, unsigned int RightGlyph) const;

		Rml::Texture GetPageTexture(Rml::RenderManager& RenderManager, int Page);
		Rml::Texture GetEffectTexture(Rml::RenderManager& RenderManager, int Page,
			const FMsdfEffectParams& Effect);

		/// Bumped whenever a glyph is appended. RmlUi rebuilds cached text geometry when the
		/// version it generated against no longer matches.
		int GetVersion() const { return Version; }

		const FMsdfAtlasParams& GetParams() const { return Atlas.GetAtlas().GetParams(); }
		/// Glyphs this face contributed. The pages themselves are shared with every other face.
		int GetGlyphCount() const { return int(Glyphs.size()); }

		/// Face metrics in em, so a handle only has to multiply by its size.
		float GetAscentEm() const { return AscentEm; }
		float GetDescentEm() const { return DescentEm; }
		float GetLineSpacingEm() const { return LineSpacingEm; }
		float GetXHeightEm() const { return XHeightEm; }
		float GetUnderlinePositionEm() const { return UnderlinePositionEm; }
		float GetUnderlineThicknessEm() const { return UnderlineThicknessEm; }
		bool HasEllipsis() const { return bHasEllipsis; }

		FT_Face GetFtFace() const { return Face; }

	private:
		void ReadAxes();
		bool ApplyCoords(const FVariationCoords& InCoords);
		void ReadMetrics();
		void LoadCache();
		/// Packs a field into the shared atlas and records the box.
		const FGlyphBox* Insert(const FCachedGlyph& Glyph);

		FT_Library Library = nullptr;
		FT_Face Face = nullptr;
		FFontData Data;
		int FaceIndex = 0;

		std::vector<FVariationAxis> Axes;
		FVariationCoords Coords;

		FMsdfAtlasSet& Atlas;

		std::unordered_map<unsigned int, FGlyphBox> Glyphs;
		/// Keyed by pixel size in the high half and glyph index in the low.
		std::unordered_map<std::uint64_t, FRasterGlyph> RasterGlyphs;
		/// The pixel size FreeType was last set to, so a run of one size sets it once.
		int RasterSize = 0;

		IMsdfCacheStore* CacheStore = nullptr;
		std::string CacheKey;
		bool bCacheLoaded = false;
		/// Every field this instance holds, loaded or generated, kept so a flush can rewrite the
		/// whole blob. It is the atlas contents a second time, so a face costs roughly twice what
		/// its glyphs occupy on the GPU.
		std::vector<FCachedGlyph> CacheGlyphs;
		bool bCacheDirty = false;
		int CacheHits = 0;
		int CacheMisses = 0;

		int Version = 0;
		bool bHasEllipsis = false;

		float AscentEm = 0.0f;
		float DescentEm = 0.0f;
		float LineSpacingEm = 0.0f;
		float XHeightEm = 0.0f;
		float UnderlinePositionEm = 0.0f;
		float UnderlineThicknessEm = 0.0f;
	};
}
