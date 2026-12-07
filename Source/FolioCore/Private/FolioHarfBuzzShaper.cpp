#include "FolioShaper.h"

#if FOLIO_WITH_HARFBUZZ

#include "FolioFontFace.h"

#include <hb.h>
#include <hb-ot.h>

namespace Folio
{
	namespace
	{
		/// Full OpenType shaping: ligatures, contextual forms, mark attachment and GPOS kerning,
		/// which is the only kerning a modern face actually ships.
		///
		/// Shaped in font units rather than at a pixel size. The fields the glyphs are drawn from
		/// are size-independent, so the positions are too, and one shaping serves 13 dp and 96 dp
		/// alike. It also means no hinting is involved, which is deliberate and matches how the
		/// advances in the atlas were measured.
		class FHarfBuzzShaper final : public IShaper
		{
		public:
			FHarfBuzzShaper() : Buffer(hb_buffer_create()) {}

			~FHarfBuzzShaper() override
			{
				for (const auto& Entry : Fonts)
				{
					hb_font_destroy(Entry.second.Font);
				}
				hb_buffer_destroy(Buffer);
			}

			const char* GetName() const override { return "harfbuzz"; }

			void Shape(FFolioFontFace& Face, const FShapeItem& Item, const Rml::TextShapingContext& Context,
				FShapedRun& OutGlyphs) override;

		private:
			struct FShapingFont
			{
				hb_font_t* Font = nullptr;
				float EmScale = 0.0f;
			};

			const FShapingFont* GetFont(FFolioFontFace& Face);

			std::unordered_map<const FFolioFontFace*, FShapingFont> Fonts;
			hb_buffer_t* Buffer = nullptr;
		};

		const FHarfBuzzShaper::FShapingFont* FHarfBuzzShaper::GetFont(FFolioFontFace& Face)
		{
			if (const auto Found = Fonts.find(&Face); Found != Fonts.end())
			{
				return &Found->second;
			}

			const FFontData& Data = Face.GetData();
			if (!Data || Data->empty())
			{
				return nullptr;
			}

			// HarfBuzz reads the tables itself rather than through FreeType, so the blob has to
			// outlive the face it is handed to. A copy of the shared pointer rides along as the
			// blob's user data and is released with it.
			auto* Keep = new FFontData(Data);
			hb_blob_t* Blob = hb_blob_create(reinterpret_cast<const char*>((*Keep)->data()),
				(unsigned int)((*Keep)->size()), HB_MEMORY_MODE_READONLY, Keep,
				[](void* Payload) { delete static_cast<FFontData*>(Payload); });

			hb_face_t* HbFace = hb_face_create(Blob, (unsigned int)(Face.GetFaceIndex()));
			hb_blob_destroy(Blob);

			const unsigned int UnitsPerEm = hb_face_get_upem(HbFace);
			hb_font_t* Font = hb_font_create(HbFace);
			hb_face_destroy(HbFace);

			if (Font == nullptr || UnitsPerEm == 0)
			{
				hb_font_destroy(Font);
				return nullptr;
			}

			// Scale equal to the em means positions come back in design units.
			hb_font_set_scale(Font, int(UnitsPerEm), int(UnitsPerEm));
			hb_ot_font_set_funcs(Font);

			// FreeType was already told these coordinates, but HarfBuzz has its own view of the
			// file and would otherwise measure the default instance while the glyphs came from
			// another one.
			std::vector<hb_variation_t> Variations;
			Variations.reserve(Face.GetCoords().size());
			for (const FVariationAxisValue& Axis : Face.GetCoords())
			{
				hb_variation_t Variation;
				Variation.tag = HB_TAG(Axis.Tag[0], Axis.Tag[1], Axis.Tag[2], Axis.Tag[3]);
				Variation.value = Axis.Value;
				Variations.push_back(Variation);
			}
			if (!Variations.empty())
			{
				hb_font_set_variations(Font, Variations.data(), (unsigned int)(Variations.size()));
			}

			FShapingFont Entry;
			Entry.Font = Font;
			Entry.EmScale = 1.0f / float(UnitsPerEm);
			return &Fonts.emplace(&Face, Entry).first->second;
		}

		void FHarfBuzzShaper::Shape(FFolioFontFace& Face, const FShapeItem& Item, const Rml::TextShapingContext& Context,
			FShapedRun& OutGlyphs)
		{
			const FShapingFont* Font = GetFont(Face);
			if (Font == nullptr || Item.End <= Item.Begin)
			{
				return;
			}

			// The whole window goes in and only the item is shaped: HarfBuzz keeps the characters
			// either side as context, which an Arabic letter at the item's edge reads to pick its
			// joining form, and a mark at its start reads to find a base.
			hb_buffer_clear_contents(Buffer);
			hb_buffer_add_utf32(Buffer, reinterpret_cast<const uint32_t*>(Item.Text), int(Item.Count),
				Item.Begin, int(Item.End - Item.Begin));
			hb_buffer_set_direction(Buffer, Item.bRtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
			hb_buffer_set_script(Buffer, Item.Script != 0
				? hb_script_from_iso15924_tag(hb_tag_t(Item.Script)) : HB_SCRIPT_COMMON);
			if (!Context.language.empty())
			{
				hb_buffer_set_language(Buffer, hb_language_from_string(Context.language.c_str(), int(Context.language.size())));
			}

			hb_feature_t Features[1];
			unsigned int FeatureCount = 0;
			if (Context.font_kerning == Rml::Style::FontKerning::None)
			{
				Features[0].tag = HB_TAG('k', 'e', 'r', 'n');
				Features[0].value = 0;
				Features[0].start = HB_FEATURE_GLOBAL_START;
				Features[0].end = HB_FEATURE_GLOBAL_END;
				FeatureCount = 1;
			}

			// A right-to-left buffer comes back in visual order with its brackets mirrored, which
			// is rule L4 done for us.
			hb_shape(Font->Font, Buffer, FeatureCount > 0 ? Features : nullptr, FeatureCount);

			unsigned int GlyphCount = 0;
			const hb_glyph_info_t* Infos = hb_buffer_get_glyph_infos(Buffer, &GlyphCount);
			const hb_glyph_position_t* Positions = hb_buffer_get_glyph_positions(Buffer, &GlyphCount);
			if (Infos == nullptr || Positions == nullptr)
			{
				return;
			}

			OutGlyphs.reserve(OutGlyphs.size() + GlyphCount);
			for (unsigned int Index = 0; Index < GlyphCount; ++Index)
			{
				FShapedGlyph& Glyph = OutGlyphs.emplace_back();
				Glyph.GlyphIndex = Infos[Index].codepoint;
				Glyph.AdvanceEm = float(Positions[Index].x_advance) * Font->EmScale;
				Glyph.OffsetXEm = float(Positions[Index].x_offset) * Font->EmScale;
				Glyph.OffsetYEm = float(Positions[Index].y_offset) * Font->EmScale;

				// The buffer was filled from codepoints, so a cluster is already an index into
				// Item.Text rather than a byte offset.
				Glyph.CharIndex = Infos[Index].cluster;
			}
		}
	}

	std::unique_ptr<IShaper> MakeHarfBuzzShaper()
	{
		return std::make_unique<FHarfBuzzShaper>();
	}
}

#else

namespace Folio
{
	std::unique_ptr<IShaper> MakeHarfBuzzShaper()
	{
		return nullptr;
	}
}

#endif
