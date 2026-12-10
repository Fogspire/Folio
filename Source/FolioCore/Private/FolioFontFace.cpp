// FreeType-only; a target without it compiles FolioFontEngineNull.cpp instead.
#if FOLIO_WITH_FREETYPE

#include "FolioFontFace.h"

#include "FolioCore/FolioHost.h"

#include "MsdfGlyphGenerator.h"

#include "FolioCore/FolioTrace.h"

#include <algorithm>
#include <cstring>

#include <RmlUi/Core/Log.h>
#include <RmlUi/Core/RenderManager.h>

#include FT_MULTIPLE_MASTERS_H
#include FT_TRUETYPE_TABLES_H

namespace Folio
{
	namespace
	{
		/// FreeType reports axis bounds and takes coordinates as 16.16 fixed point.
		float FromFixed(FT_Fixed Value) { return float(Value) / 65536.0f; }
		FT_Fixed ToFixed(float Value) { return FT_Fixed(double(Value) * 65536.0 + 0.5); }

		void TagToString(FT_ULong Tag, char OutTag[5])
		{
			OutTag[0] = char((Tag >> 24) & 0xFF);
			OutTag[1] = char((Tag >> 16) & 0xFF);
			OutTag[2] = char((Tag >> 8) & 0xFF);
			OutTag[3] = char(Tag & 0xFF);
			OutTag[4] = '\0';
		}
	}

	FFolioFontFace::FFolioFontFace(FT_Library InLibrary, FMsdfAtlasSet& InAtlas)
		: Library(InLibrary)
		, Atlas(InAtlas)
	{
	}

	FFolioFontFace::~FFolioFontFace()
	{
		if (Face != nullptr)
		{
			FT_Done_Face(Face);
		}
	}

	bool FFolioFontFace::Load(FFontData InData, int InFaceIndex, const FVariationCoords& InCoords)
	{
		FOLIO_TRACE_SCOPE("Folio/LoadFaceInstance");

		Data = std::move(InData);
		FaceIndex = InFaceIndex;
		if (!Data || Data->empty())
		{
			return false;
		}

		if (const FT_Error Error = FT_New_Memory_Face(Library, Data->data(), FT_Long(Data->size()), FaceIndex, &Face))
		{
			LogError(Format("FolioMsdf: FreeType refused the face, error %d, %zu bytes, index %d", int(Error), Data->size(), FaceIndex));
			Face = nullptr;
			return false;
		}

		// Only outline faces can produce a distance field. A bitmap-only face has nothing to
		// measure a distance to.
		if (Face->units_per_EM == 0 || (Face->face_flags & FT_FACE_FLAG_SCALABLE) == 0)
		{
			LogError(Format("FolioMsdf: face is not scalable, upem %d, flags %ld", int(Face->units_per_EM), long(Face->face_flags)));
			return false;
		}

		ReadAxes();
		if (!InCoords.empty() && !ApplyCoords(InCoords))
		{
			return false;
		}

		// After the coordinates, because a variable face's metrics move with its axes.
		ReadMetrics();
		return true;
	}

	void FFolioFontFace::ReadAxes()
	{
		Axes.clear();
		if ((Face->face_flags & FT_FACE_FLAG_MULTIPLE_MASTERS) == 0)
		{
			return;
		}

		FT_MM_Var* Var = nullptr;
		if (FT_Get_MM_Var(Face, &Var) != 0 || Var == nullptr)
		{
			// A FreeType built without TT_CONFIG_OPTION_GX_VAR_SUPPORT fails here rather than at
			// link time, so a variable file quietly becomes its default instance.
			return;
		}

		for (FT_UInt Index = 0; Index < Var->num_axis; ++Index)
		{
			FVariationAxis Axis;
			TagToString(Var->axis[Index].tag, Axis.Tag);
			Axis.Minimum = FromFixed(Var->axis[Index].minimum);
			Axis.Default = FromFixed(Var->axis[Index].def);
			Axis.Maximum = FromFixed(Var->axis[Index].maximum);
			Axes.push_back(Axis);
		}

		FT_Done_MM_Var(Library, Var);
	}

	bool FFolioFontFace::ApplyCoords(const FVariationCoords& InCoords)
	{
		if (Axes.empty())
		{
			return true;
		}

		// The call takes a value for every axis in order, so start from the file's own defaults
		// and overwrite only the axes the caller named.
		std::vector<FT_Fixed> Values;
		Values.reserve(Axes.size());
		for (const FVariationAxis& Axis : Axes)
		{
			float Value = Axis.Default;
			for (const FVariationAxisValue& Wanted : InCoords)
			{
				if (std::strcmp(Wanted.Tag, Axis.Tag) == 0)
				{
					Value = Wanted.Value < Axis.Minimum ? Axis.Minimum
						: (Wanted.Value > Axis.Maximum ? Axis.Maximum : Wanted.Value);
					break;
				}
			}
			Values.push_back(ToFixed(Value));
		}

		if (FT_Set_Var_Design_Coordinates(Face, FT_UInt(Values.size()), Values.data()) != 0)
		{
			return false;
		}

		Coords = InCoords;
		return true;
	}

	void FFolioFontFace::ReadMetrics()
	{
		const float EmScale = 1.0f / float(Face->units_per_EM);

		AscentEm = float(Face->ascender) * EmScale;
		DescentEm = -float(Face->descender) * EmScale;
		LineSpacingEm = float(Face->height) * EmScale;
		UnderlinePositionEm = -float(Face->underline_position) * EmScale;
		UnderlineThicknessEm = float(Face->underline_thickness) * EmScale;

		XHeightEm = 0.0f;
		if (const TT_OS2* Os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(Face, FT_SFNT_OS2)))
		{
			// version 0xFFFF marks a synthesised table, whose sxHeight is not meaningful.
			if (Os2->version != 0xFFFF && Os2->sxHeight > 0)
			{
				XHeightEm = float(Os2->sxHeight) * EmScale;
			}
		}
		if (XHeightEm <= 0.0f)
		{
			if (const unsigned int XGlyph = FT_Get_Char_Index(Face, U'x'))
			{
				if (FT_Load_Glyph(Face, XGlyph, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING) == 0)
				{
					XHeightEm = float(Face->glyph->metrics.height) * EmScale;
				}
			}
		}

		bHasEllipsis = FT_Get_Char_Index(Face, 0x2026) != 0;
	}

	unsigned int FFolioFontFace::GetGlyphIndex(char32_t Codepoint) const
	{
		return Face != nullptr ? FT_Get_Char_Index(Face, FT_ULong(Codepoint)) : 0;
	}

	void FFolioFontFace::SetCache(IMsdfCacheStore* InStore, std::string InKey)
	{
		CacheStore = InStore;
		CacheKey = std::move(InKey);
	}

	void FFolioFontFace::LoadCache()
	{
		FOLIO_TRACE_SCOPE("Folio/ReadGlyphCache");

		bCacheLoaded = true;
		if (CacheStore == nullptr || CacheKey.empty())
		{
			return;
		}

		std::vector<unsigned char> CacheData;
		if (!CacheStore->Read(CacheKey, CacheData))
		{
			return;
		}

		std::vector<FCachedGlyph> Cached;
		if (!DeserializeGlyphCache(CacheData, Atlas.GetAtlas().GetParams(), Cached))
		{
			return;
		}

		// Everything the cache holds goes in at once. It was all drawn last run, so it is very
		// likely wanted again, and packing is cheap next to generating.
		for (FCachedGlyph& Glyph : Cached)
		{
			if (Insert(Glyph) != nullptr)
			{
				++CacheHits;
				FOLIO_TRACE_COUNTER_ADD("Folio/GlyphsFromCache", 1);
				// Kept so a flush rewrites the whole instance. The file is one blob, so writing
				// only what is new would drop everything the cache already held.
				CacheGlyphs.push_back(std::move(Glyph));
			}
		}
	}

	void FFolioFontFace::FlushCache()
	{
		// Nothing new means the file on disk already says exactly this.
		if (CacheStore == nullptr || CacheKey.empty() || !bCacheDirty || CacheGlyphs.empty())
		{
			return;
		}

		FOLIO_TRACE_SCOPE("Folio/WriteGlyphCache");
		CacheStore->Write(CacheKey, SerializeGlyphCache(CacheGlyphs, Atlas.GetAtlas().GetParams()));
		bCacheDirty = false;
	}

	const FGlyphBox* FFolioFontFace::Insert(const FCachedGlyph& Glyph)
	{
		FMsdfGlyphBitmap Bitmap;
		Bitmap.Width = Glyph.Width;
		Bitmap.Height = Glyph.Height;
		Bitmap.Rgba = Glyph.Rgba;
		Bitmap.PlaneLeft = Glyph.PlaneLeft;
		Bitmap.PlaneBottom = Glyph.PlaneBottom;
		Bitmap.PlaneRight = Glyph.PlaneRight;
		Bitmap.PlaneTop = Glyph.PlaneTop;
		Bitmap.bEmpty = Glyph.bEmpty;

		FGlyphBox Box;
		if (!Atlas.GetAtlas().Add(Bitmap, Glyph.AdvanceEm, Box))
		{
			return nullptr;
		}

		++Version;
		return &Glyphs.emplace(Glyph.GlyphIndex, Box).first->second;
	}

	const FGlyphBox* FFolioFontFace::GetOrAppendGlyph(unsigned int GlyphIndex)
	{
		if (!bCacheLoaded)
		{
			LoadCache();
		}

		if (const auto Found = Glyphs.find(GlyphIndex); Found != Glyphs.end())
		{
			return &Found->second;
		}

		if (Face == nullptr)
		{
			return nullptr;
		}

		FCachedGlyph Generated;
		Generated.GlyphIndex = GlyphIndex;
		GetGlyphAdvanceEm(Face, GlyphIndex, Generated.AdvanceEm);

		FMsdfGlyphBitmap Bitmap;
		if (!GenerateGlyphMsdf(Face, GlyphIndex, Atlas.GetAtlas().GetParams(), Bitmap))
		{
			return nullptr;
		}

		Generated.PlaneLeft = Bitmap.PlaneLeft;
		Generated.PlaneBottom = Bitmap.PlaneBottom;
		Generated.PlaneRight = Bitmap.PlaneRight;
		Generated.PlaneTop = Bitmap.PlaneTop;
		Generated.Width = Bitmap.Width;
		Generated.Height = Bitmap.Height;
		Generated.bEmpty = Bitmap.bEmpty;
		Generated.Rgba = Bitmap.Rgba;

		const FGlyphBox* Box = Insert(Generated);
		if (Box != nullptr)
		{
			++CacheMisses;
			FOLIO_TRACE_COUNTER_ADD("Folio/GlyphsGenerated", 1);
			CacheGlyphs.push_back(std::move(Generated));
			bCacheDirty = true;
		}
		return Box;
	}

	void FFolioFontFace::PrepareGlyphs(const std::vector<unsigned int>& GlyphIndices)
	{
		// Below this the threads cost more than they save.
		constexpr std::size_t MinGlyphs = 4;

		if (!bCacheLoaded)
		{
			LoadCache();
		}
		if (Face == nullptr || GlyphIndices.size() < MinGlyphs)
		{
			return;
		}

		std::vector<unsigned int> Missing;
		for (const unsigned int GlyphIndex : GlyphIndices)
		{
			if (Glyphs.find(GlyphIndex) == Glyphs.end() && std::find(Missing.begin(), Missing.end(), GlyphIndex) == Missing.end())
			{
				Missing.push_back(GlyphIndex);
			}
		}
		if (Missing.size() < MinGlyphs)
		{
			return;
		}

		FOLIO_TRACE_SCOPE("Folio/PrepareGlyphs");

		struct FJob
		{
			FCachedGlyph Generated;
			void* Shape = nullptr;
			FMsdfGlyphBitmap Bitmap;
			bool bGenerated = false;
		};
		std::vector<FJob> Jobs(Missing.size());
		for (std::size_t Index = 0; Index < Missing.size(); ++Index)
		{
			FJob& Job = Jobs[Index];
			Job.Generated.GlyphIndex = Missing[Index];
			GetGlyphAdvanceEm(Face, Missing[Index], Job.Generated.AdvanceEm);
			Job.Shape = LoadGlyphShape(Face, Missing[Index]);
		}

		const FMsdfAtlasParams& Params = Atlas.GetAtlas().GetParams();
		const double UnitsPerEm = double(Face->units_per_EM);
		const auto Generate = [&Jobs, &Params, UnitsPerEm](const int Index)
		{
			FJob& Job = Jobs[std::size_t(Index)];
			if (Job.Shape != nullptr)
			{
				Job.bGenerated = GenerateShapeMsdf(Job.Shape, UnitsPerEm, Params, Job.Bitmap);
			}
		};
		if (IFolioHost* Host = GetHost())
		{
			Host->ParallelFor(int(Jobs.size()), Generate);
		}
		else
		{
			for (int Index = 0; Index < int(Jobs.size()); ++Index)
			{
				Generate(Index);
			}
		}

		// Packed in the order asked for, as GetOrAppendGlyph would have, so the atlas comes out the same.
		for (FJob& Job : Jobs)
		{
			FreeGlyphShape(Job.Shape);
			if (!Job.bGenerated)
			{
				continue;
			}

			FCachedGlyph& Generated = Job.Generated;
			Generated.PlaneLeft = Job.Bitmap.PlaneLeft;
			Generated.PlaneBottom = Job.Bitmap.PlaneBottom;
			Generated.PlaneRight = Job.Bitmap.PlaneRight;
			Generated.PlaneTop = Job.Bitmap.PlaneTop;
			Generated.Width = Job.Bitmap.Width;
			Generated.Height = Job.Bitmap.Height;
			Generated.bEmpty = Job.Bitmap.bEmpty;
			Generated.Rgba = std::move(Job.Bitmap.Rgba);

			if (Insert(Generated) != nullptr)
			{
				++CacheMisses;
				FOLIO_TRACE_COUNTER_ADD("Folio/GlyphsGenerated", 1);
				CacheGlyphs.push_back(std::move(Generated));
				bCacheDirty = true;
			}
		}
	}

	const FRasterGlyph* FFolioFontFace::GetOrRasterGlyph(const unsigned int GlyphIndex, const int PixelSize,
		FMsdfAtlas& CoverageAtlas)
	{
		const std::uint64_t Key = (std::uint64_t(std::uint32_t(PixelSize)) << 32) | GlyphIndex;
		if (const auto Found = RasterGlyphs.find(Key); Found != RasterGlyphs.end())
		{
			return &Found->second;
		}

		FOLIO_TRACE_SCOPE("Folio/RasterGlyph");

		if (Face == nullptr || PixelSize <= 0)
		{
			return nullptr;
		}

		if (RasterSize != PixelSize)
		{
			if (FT_Set_Pixel_Sizes(Face, 0, FT_UInt(PixelSize)) != 0)
			{
				return nullptr;
			}
			RasterSize = PixelSize;
		}

		// Forced through the autohinter so every face hints the same way whatever bytecode it
		// carries, and in light mode, which moves outlines vertically only.
		if (FT_Load_Glyph(Face, GlyphIndex, FT_LOAD_TARGET_LIGHT | FT_LOAD_FORCE_AUTOHINT) != 0
			|| FT_Render_Glyph(Face->glyph, FT_RENDER_MODE_NORMAL) != 0)
		{
			return nullptr;
		}

		const FT_GlyphSlot Slot = Face->glyph;
		const FT_Bitmap& Bitmap = Slot->bitmap;

		FRasterGlyph Glyph;
		Glyph.Left = Slot->bitmap_left;
		Glyph.Top = Slot->bitmap_top;
		Glyph.Width = int(Bitmap.width);
		Glyph.Height = int(Bitmap.rows);
		Glyph.bEmpty = Glyph.Width == 0 || Glyph.Height == 0 || Bitmap.pixel_mode != FT_PIXEL_MODE_GRAY;

		if (!Glyph.bEmpty)
		{
			int Page = 0;
			if (!CoverageAtlas.AddCoverage(Bitmap.buffer, Glyph.Width, Glyph.Height, Bitmap.pitch, Page, Glyph.AtlasX, Glyph.AtlasY))
			{
				return nullptr;
			}
			Glyph.Page = std::uint16_t(Page);
		}

		FOLIO_TRACE_COUNTER_ADD("Folio/GlyphsRasterized", 1);
		return &RasterGlyphs.emplace(Key, Glyph).first->second;
	}

	float FFolioFontFace::GetKerningEm(unsigned int LeftGlyph, unsigned int RightGlyph) const
	{
		if (Face == nullptr || LeftGlyph == 0 || RightGlyph == 0 || !FT_HAS_KERNING(Face))
		{
			return 0.0f;
		}

		FT_Vector Kerning{};
		if (FT_Get_Kerning(Face, LeftGlyph, RightGlyph, FT_KERNING_UNSCALED, &Kerning) != 0)
		{
			return 0.0f;
		}

		return float(Kerning.x) / float(Face->units_per_EM);
	}

	Rml::Texture FFolioFontFace::GetPageTexture(Rml::RenderManager& RenderManager, int Page)
	{
		return Atlas.GetPageTexture(RenderManager, Page);
	}

	Rml::Texture FFolioFontFace::GetEffectTexture(Rml::RenderManager& RenderManager, const int Page,
		const FMsdfEffectParams& Effect)
	{
		return Atlas.GetEffectTexture(RenderManager, Page, Effect);
	}
}

#endif
