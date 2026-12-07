// FreeType-only; a target without it compiles FolioFontEngineNull.cpp instead.
#if FOLIO_WITH_FREETYPE

#include "FolioShaper.h"

#include "FolioBidi.h"
#include "FolioFontFace.h"

#include <algorithm>

namespace Folio
{
	namespace
	{
		class FSimpleShaper final : public IShaper
		{
		public:
			const char* GetName() const override { return "kern"; }

			void Shape(FFolioFontFace& Face, const FShapeItem& Item, const Rml::TextShapingContext& Context,
				FShapedRun& OutGlyphs) override
			{
				const bool bKerning = Context.font_kerning != Rml::Style::FontKerning::None;
				unsigned int PriorGlyph = 0;

				for (unsigned int Step = Item.Begin; Step < Item.End; ++Step)
				{
					// Glyphs come out in visual order, so a right-to-left item is walked backwards
					// and kerned in the order its glyphs meet on screen.
					const unsigned int CharIndex = Item.bRtl ? Item.Begin + Item.End - 1 - Step : Step;
					char32_t Codepoint = Item.Text[CharIndex];

					// Rule L4: a bracket in a right-to-left run draws as its mirror image, when the
					// face has that glyph.
					if (Item.bRtl)
					{
						const char32_t Mirror = GetBidiMirror(Codepoint);
						if (Mirror != Codepoint && Face.GetGlyphIndex(Mirror) != 0)
						{
							Codepoint = Mirror;
						}
					}

					const unsigned int GlyphIndex = Face.GetGlyphIndex(Codepoint);

					// A glyph with no field cannot be drawn or measured, so it contributes nothing,
					// including to the kerning of whatever follows it.
					const FGlyphBox* Box = Face.GetOrAppendGlyph(GlyphIndex);
					if (Box == nullptr)
					{
						continue;
					}

					// Onto the glyph before it, which is where GPOS puts kerning and therefore
					// where the caller expects to find it.
					if (bKerning && PriorGlyph != 0)
					{
						OutGlyphs.back().AdvanceEm += Face.GetKerningEm(PriorGlyph, GlyphIndex);
					}

					FShapedGlyph& Glyph = OutGlyphs.emplace_back();
					Glyph.GlyphIndex = GlyphIndex;
					Glyph.AdvanceEm = Box->AdvanceEm;
					Glyph.CharIndex = CharIndex;

					PriorGlyph = GlyphIndex;
				}
			}
		};
	}

	std::unique_ptr<IShaper> MakeSimpleShaper()
	{
		return std::make_unique<FSimpleShaper>();
	}

	FShapedTextCache::FShapedTextCache(std::unique_ptr<IShaper> InShaper)
		: Shaper(std::move(InShaper))
	{
	}

	const FShapedRun& FShapedTextCache::Get(FFolioFontFace& Face, const FShapeItem& Item,
		const Rml::TextShapingContext& Context)
	{
		const unsigned int WindowBegin = Item.Begin > ContextLength ? Item.Begin - ContextLength : 0;
		const unsigned int WindowEnd = std::min(Item.Count, Item.End + ContextLength);

		// Everything that changes the answer goes in the key. The size does not: a run is shaped
		// in em, so one entry serves the same string at every size it is set at.
		Key.clear();
		const void* FaceAddress = &Face;
		Key.append(reinterpret_cast<const char*>(&FaceAddress), sizeof(FaceAddress));
		Key.push_back(char((Item.bRtl ? 2 : 0) + (Context.font_kerning == Rml::Style::FontKerning::None ? 1 : 0)));
		Key.append(reinterpret_cast<const char*>(&Item.Script), sizeof(Item.Script));
		const unsigned int Lead = Item.Begin - WindowBegin;
		const unsigned int Length = Item.End - Item.Begin;
		Key.append(reinterpret_cast<const char*>(&Lead), sizeof(Lead));
		Key.append(reinterpret_cast<const char*>(&Length), sizeof(Length));
		Key.append(Context.language);
		Key.push_back('\0');
		Key.append(reinterpret_cast<const char*>(Item.Text + WindowBegin), (WindowEnd - WindowBegin) * sizeof(char32_t));

		if (const auto Found = Runs.find(Key); Found != Runs.end())
		{
			return Found->second;
		}

		if (Runs.size() >= MaxEntries)
		{
			Runs.clear();
		}

		FShapedRun& Run = Runs[Key];

		FShapeItem Window = Item;
		Window.Text = Item.Text + WindowBegin;
		Window.Count = WindowEnd - WindowBegin;
		Window.Begin = Lead;
		Window.End = Lead + Length;
		Shaper->Shape(Face, Window, Context, Run);

		// Stored relative to the item, so the entry serves wherever the item recurs.
		for (FShapedGlyph& Glyph : Run)
		{
			Glyph.CharIndex -= Lead;
		}
		return Run;
	}

	void FShapedTextCache::Clear()
	{
		Runs.clear();
	}
}

#endif
