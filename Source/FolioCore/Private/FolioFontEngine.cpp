// FreeType-only; a target without it compiles FolioFontEngineNull.cpp instead.
#if FOLIO_WITH_FREETYPE

#include "FolioCore/FolioFontEngine.h"

#include "FolioCore/FolioFontEffects.h"
#include "FolioCore/FolioHost.h"
#include "FolioCore/FolioTrace.h"

#include "FolioBidi.h"
#include "FolioFontFace.h"
#include "FolioShaper.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/Log.h>
#include <RmlUi/Core/Math.h>
#include <RmlUi/Core/MeshUtilities.h>
#include <RmlUi/Core/StringUtilities.h>

namespace Folio
{
	/// One registered font file, and every instance cut from it so far.
	///
	/// A static file has exactly one instance. A variable file has one per distinct coordinate
	/// set, because two weights are two sets of outlines and therefore two atlases - which is why
	/// the coordinates are quantized before they get here.
	struct FFolioFontEngine::FFaceEntry
	{
		Rml::String Family;
		Rml::Style::FontStyle Style = Rml::Style::FontStyle::Normal;
		Rml::Style::FontWeight Weight = Rml::Style::FontWeight::Normal;
		bool bFallback = false;

		FFontData Data;
		int FaceIndex = 0;
		/// Axes fixed at registration, for anything RCSS cannot say.
		FVariationCoords PinnedAxes;
		/// Read from the first instance, so the mapping knows what the file actually supports.
		std::vector<FVariationAxis> Axes;

		std::vector<std::pair<Rml::String, std::unique_ptr<FFolioFontFace>>> Instances;

		bool HasAxis(const char* Tag) const
		{
			for (const FVariationAxis& Axis : Axes)
			{
				if (std::strcmp(Axis.Tag, Tag) == 0)
				{
					return true;
				}
			}
			return false;
		}

		const FVariationAxis* FindAxis(const char* Tag) const
		{
			for (const FVariationAxis& Axis : Axes)
			{
				if (std::strcmp(Axis.Tag, Tag) == 0)
				{
					return &Axis;
				}
			}
			return nullptr;
		}
	};

	/// One extra pass over the string, drawn either side of the text itself.
	struct FFolioFontEngine::FEffectLayer
	{
		FMsdfEffectParams Params;
		/// Straight, because the element's opacity is applied as each string is generated.
		Rml::Colourb Colour;
		float OffsetX = 0.0f;
		float OffsetY = 0.0f;
		/// Behind the glyph or over it, as the effect asked. An outline, glow or shadow goes
		/// behind; a fill pattern has to go over or the glyph covers it.
		bool bFront = false;
	};

	/// One glyph of a laid-out string and the face that draws it. CharIndex counts codepoints from
	/// the start of the whole string.
	struct FFolioFontEngine::FLaidGlyph
	{
		FFolioFontFace* Face = nullptr;
		FShapedGlyph Glyph;
	};

	/// A string shaped and ordered for display: glyphs left to right on screen.
	struct FFolioFontEngine::FLayout
	{
		std::vector<FLaidGlyph> Glyphs;
		unsigned int CharCount = 0;
		/// True when the first glyph is the string's first character, so kerning against whatever
		/// precedes the string applies to it.
		bool bStartsLogically = true;
	};

	/// A face instance resolved at one size. Handles are cheap: the atlas they read from is
	/// shared, so asking for the same instance at ten sizes costs ten of these and one atlas.
	struct FFolioFontEngine::FHandle
	{
		FFaceEntry* Entry = nullptr;
		FFolioFontFace* Face = nullptr;
		int Size = 0;
		/// The size in dp, which drives opsz.
		float OpticalSize = 0.0f;
		Rml::Style::FontWeight Weight = Rml::Style::FontWeight::Normal;
		Rml::FontMetrics Metrics{};

		/// Which face draws a codepoint this one has no glyph for. A null value is a remembered
		/// "nobody does", so a missing character costs one scan rather than one per line.
		std::unordered_map<char32_t, FFolioFontFace*> GlyphFallback;
	};

	struct FFolioFontEngine::FImpl
	{
		IMsdfTextureSink& Sink;
		FMsdfAtlasParams Params;
		int PageSize = 1024;

		FT_Library Library = nullptr;
		/// One atlas for every face. See FMsdfAtlasSet for why they are not per face.
		std::unique_ptr<FMsdfAtlasSet> Atlas;
		std::vector<std::unique_ptr<FFaceEntry>> Faces;
		std::vector<std::unique_ptr<FHandle>> Handles;

		IMsdfCacheStore* CacheStore = nullptr;

		std::unique_ptr<FShapedTextCache> Shaper;
		bool bComplexShaping = true;

		/// Hinted glyph bitmaps, a single-channel atlas shared by every face like the fields are.
		std::unique_ptr<FMsdfAtlasSet> CoverageAtlas;
		/// In physical pixels; zero turns hinting off.
		float HintThreshold = 0.0f;
		/// Cleared for good the first time the renderer cannot make a coverage page.
		bool bCoverageSupported = true;

		/// Laid-out strings, keyed by handle, shaping context and text. Dropped wholesale for the
		/// same reason as the shaped runs.
		std::unordered_map<std::string, FLayout> Layouts;
		std::string LayoutKey;
		/// Scratch for laying out, reused so a measure does not allocate.
		std::vector<char32_t> Codepoints;
		std::vector<FFolioFontFace*> CodepointFaces;
		std::vector<std::uint32_t> Scripts;
		std::vector<FBidiRun> Runs;
		FBidiText Bidi;
		std::vector<unsigned int> PrepareIndices;

		/// Effect sets, indexed by handle. Entry zero is "no effects", so a handle of 0 keeps
		/// meaning plain text and RmlUi's default needs no special case.
		std::vector<std::vector<FEffectLayer>> EffectSets;

		Rml::FontMetrics EmptyMetrics{};

		explicit FImpl(IMsdfTextureSink& InSink) : Sink(InSink) {}
	};

	namespace
	{
		/// Text at this size or smaller is hinted by default. 12 to 14 dp body text reaches 18 px on
		/// a 1440p display at its usual ratio; above that, fields resolve stems as well as hinting does.
		constexpr float DefaultHintThreshold = 18.0f;

		/// Every distinct string a document lays out, for the reason FShapedTextCache gives.
		constexpr std::size_t MaxLayouts = 32768;

		/// An effect a hinted bitmap can draw: the glyph itself, moved and recoloured. Anything
		/// that thresholds, blurs or textures the glyph needs the field.
		bool IsHardShadow(const FMsdfEffectParams& Params)
		{
			return Params.Effect == EMsdfEffect::Fill && Params.OffsetEm == 0.0f && Params.SoftnessEm == 0.0f
				&& Params.FillImage.empty();
		}

		/// A paragraph resolved for RmlUi's line layout and text input.
		class FBidiParagraph final : public Rml::BidiParagraph
		{
		public:
			FBidiText Text;

			int GetBaseLevel() const override { return Text.GetBaseLevel(); }

			void GetVisualRuns(const int Begin, const int End, Rml::Vector<Rml::BidiRun>& OutRuns) const override
			{
				std::vector<FBidiRun> Runs;
				Text.GetVisualRuns(std::size_t(std::max(Begin, 0)), std::size_t(std::max(End, 0)), Runs);

				OutRuns.clear();
				OutRuns.reserve(Runs.size());
				for (const FBidiRun& Run : Runs)
				{
					OutRuns.push_back(Rml::BidiRun{ int(Run.Begin), int(Run.End), int(Run.Level) });
				}
			}
		};

		/// FontWeight::Auto means "whatever the author did not say", which CSS resolves to normal.
		int ResolveWeight(Rml::Style::FontWeight Weight)
		{
			const int Value = int(Weight);
			return Value == 0 ? 400 : Value;
		}

		/// Once each, not once per string. A stylesheet that asks for too wide an effect would
		/// otherwise repeat the same line for every text element on the screen, every frame.
		void WarnEffectClamped(float MaxEm)
		{
			static bool bWarned = false;
			if (!bWarned)
			{
				bWarned = true;
				LogWarning(Format("a font effect reaches further than the field describes and was "
					"clamped to %.3f em. For a wide glow or shadow use `filter: glow(...)` or "
					"`filter: drop-shadow(...)` on the element instead, or raise pxrange, at a quadratic "
					"cost in atlas area", double(MaxEm)));
			}
		}

		void WarnForeignEffect()
		{
			static bool bWarned = false;
			if (!bWarned)
			{
				bWarned = true;
				LogWarning("a font effect that is not one of Folio's was skipped. Effects here are "
					"resolved from the distance field rather than baked into glyph textures, so an "
					"effect written against RmlUi's own interface has nothing to draw");
			}
		}

		/// Advances have to land on whole pixels, because layout, caret positions and hit testing
		/// are all integer. Truncating loses up to a pixel per glyph and always in the same
		/// direction, so the error compounds along a run and characters end up overlapping - most
		/// visibly at small sizes, where a pixel is a large share of an advance. Rounding keeps
		/// the error centred on zero.
		int RoundToPixels(float Value)
		{
			return int(Value + (Value < 0.0f ? -0.5f : 0.5f));
		}

		/// Weights are quantized before they become an atlas. font-weight is continuous over
		/// [1,1000], and animating it would otherwise generate a field set per frame.
		constexpr float WeightQuantum = 50.0f;

		/// Optical size buckets. opsz is meant to track the size text is set at, but honouring
		/// every size would defeat a size-independent atlas, so the axis range is divided into a
		/// few steps.
		constexpr int OpticalSizeBuckets = 4;

		float Quantize(float Value, float Quantum)
		{
			return std::round(Value / Quantum) * Quantum;
		}

		float Clamp(float Value, float Low, float High)
		{
			return Value < Low ? Low : (Value > High ? High : Value);
		}

		FVariationAxisValue MakeAxis(const char* Tag, float Value)
		{
			FVariationAxisValue Out;
			std::strncpy(Out.Tag, Tag, 4);
			Out.Tag[4] = '\0';
			Out.Value = Value;
			return Out;
		}

		/// A stable name for a coordinate set, used to find an instance that already exists.
		Rml::String CoordsKey(const FVariationCoords& Coords)
		{
			FVariationCoords Sorted = Coords;
			std::sort(Sorted.begin(), Sorted.end(),
				[](const FVariationAxisValue& A, const FVariationAxisValue& B)
				{ return std::strcmp(A.Tag, B.Tag) < 0; });

			Rml::String Key;
			for (const FVariationAxisValue& Axis : Sorted)
			{
				Key += Rml::String(Axis.Tag) + "=" + std::to_string(int(std::round(Axis.Value * 100.0f))) + ";";
			}
			return Key;
		}
	}

	namespace
	{
		FFolioFontEngine* GFontEngine = nullptr;
	}

	FFolioFontEngine* FFolioFontEngine::Get()
	{
		return GFontEngine;
	}

	FFolioFontEngine::FFolioFontEngine(IMsdfTextureSink& InSink, const FMsdfAtlasParams& InParams, int InPageSize)
		: Impl(std::make_unique<FImpl>(InSink))
	{
		GFontEngine = this;
		Impl->Params = InParams;
		Impl->PageSize = InPageSize;
		Impl->Atlas = std::make_unique<FMsdfAtlasSet>(InSink, InParams, InPageSize);
		Impl->CoverageAtlas = std::make_unique<FMsdfAtlasSet>(InSink, InParams, InPageSize, true);
		Impl->HintThreshold = DefaultHintThreshold;
		BuildShaper();

		if (FT_Init_FreeType(&Impl->Library) != 0)
		{
			Impl->Library = nullptr;
			LogError("FolioMsdf: FreeType would not start, so no text can be rendered");
		}
	}

	bool FFolioFontEngine::IsValid() const
	{
		return Impl->Library != nullptr;
	}

	void FFolioFontEngine::SetCacheStore(IMsdfCacheStore* Store)
	{
		Impl->CacheStore = Store;
	}

	void FFolioFontEngine::BuildShaper()
	{
		std::unique_ptr<IShaper> Shaper;
		if (Impl->bComplexShaping)
		{
			Shaper = MakeHarfBuzzShaper();
		}
		if (!Shaper)
		{
			Shaper = MakeSimpleShaper();
		}
		Impl->Shaper = std::make_unique<FShapedTextCache>(std::move(Shaper));
		Impl->Layouts.clear();
	}

	void FFolioFontEngine::SetComplexShaping(bool bEnabled)
	{
		if (Impl->bComplexShaping == bEnabled)
		{
			return;
		}

		Impl->bComplexShaping = bEnabled;
		BuildShaper();
	}

	bool FFolioFontEngine::IsComplexShapingAvailable()
	{
		return MakeHarfBuzzShaper() != nullptr;
	}

	FFolioFontEngine::~FFolioFontEngine()
	{
		if (GFontEngine == this)
		{
			GFontEngine = nullptr;
		}

		// Faces hold FT_Face objects, so they must go before the library that owns them.
		Impl->Layouts.clear();
		Impl->Shaper.reset();
		Impl->Handles.clear();
		Impl->Faces.clear();
		Impl->CoverageAtlas.reset();
		Impl->Atlas.reset();

		if (Impl->Library != nullptr)
		{
			FT_Done_FreeType(Impl->Library);
		}
	}

	/// Builds the instance for a coordinate set, or returns the one already built.
	FFolioFontFace* FFolioFontEngine::GetInstance(FFaceEntry& Entry, const FVariationCoords& Coords)
	{
		const Rml::String Key = CoordsKey(Coords);
		for (const auto& Instance : Entry.Instances)
		{
			if (Instance.first == Key)
			{
				return Instance.second.get();
			}
		}

		auto Face = std::make_unique<FFolioFontFace>(Impl->Library, *Impl->Atlas);
		if (!Face->Load(Entry.Data, Entry.FaceIndex, Coords))
		{
			return nullptr;
		}

		if (Impl->CacheStore != nullptr && Entry.Data)
		{
			Face->SetCache(Impl->CacheStore,
				MakeGlyphCacheKey(*Entry.Data, Entry.FaceIndex, Coords, Impl->Params));
		}

		FFolioFontFace* Raw = Face.get();
		Entry.Instances.emplace_back(Key, std::move(Face));
		FOLIO_TRACE_COUNTER_ADD("Folio/FaceInstances", 1);
		return Raw;
	}

	/// Maps what RCSS can say onto what the file declares.
	///
	/// GetFontFaceHandle is given family, style, weight and size and nothing else, so those are
	/// the only things an axis can be driven from. font-weight maps to wght because they share a
	/// scale, and font-size maps to opsz because that is what an optical size axis is for.
	FVariationCoords FFolioFontEngine::BuildCoords(const FFaceEntry& Entry, Rml::Style::FontWeight Weight,
		float OpticalSize) const
	{
		FVariationCoords Coords = Entry.PinnedAxes;
		if (Entry.Axes.empty())
		{
			return Coords;
		}

		auto AlreadyPinned = [&Coords](const char* Tag)
		{
			for (const FVariationAxisValue& Axis : Coords)
			{
				if (std::strcmp(Axis.Tag, Tag) == 0)
				{
					return true;
				}
			}
			return false;
		};

		if (const FVariationAxis* Wght = Entry.FindAxis("wght"); Wght != nullptr && !AlreadyPinned("wght"))
		{
			const float Wanted = Clamp(float(ResolveWeight(Weight)), Wght->Minimum, Wght->Maximum);
			Coords.push_back(MakeAxis("wght", Clamp(Quantize(Wanted, WeightQuantum), Wght->Minimum, Wght->Maximum)));
		}

		if (const FVariationAxis* Opsz = Entry.FindAxis("opsz"); Opsz != nullptr && !AlreadyPinned("opsz"))
		{
			const float Range = Opsz->Maximum - Opsz->Minimum;
			float Value = Clamp(OpticalSize, Opsz->Minimum, Opsz->Maximum);
			if (Range > 0.0f)
			{
				const float Steps = float(OpticalSizeBuckets - 1);
				Value = Opsz->Minimum + std::round((Value - Opsz->Minimum) / Range * Steps) / Steps * Range;
			}
			Coords.push_back(MakeAxis("opsz", Value));
		}

		return Coords;
	}

	bool FFolioFontEngine::RegisterFace(FFontData Data, int FaceIndex, const Rml::String& Family,
		Rml::Style::FontStyle Style, Rml::Style::FontWeight Weight, bool bFallbackFace,
		const FVariationCoords& PinnedAxes)
	{
		auto Entry = std::make_unique<FFaceEntry>();
		Entry->Family = Rml::StringUtilities::ToLower(Family);
		Entry->Style = Style;
		Entry->Weight = Weight;
		Entry->bFallback = bFallbackFace;
		Entry->Data = std::move(Data);
		Entry->FaceIndex = FaceIndex;
		Entry->PinnedAxes = PinnedAxes;

		// Building one instance up front is what reveals the axes, and it is the instance most
		// documents will ask for anyway.
		FFaceEntry* Raw = Entry.get();
		Impl->Faces.push_back(std::move(Entry));

		FFolioFontFace* First = GetInstance(*Raw, PinnedAxes);
		if (First == nullptr)
		{
			LogError(Format("FolioMsdf: could not build the first instance of family %s", Family.c_str()));
			Impl->Faces.pop_back();
			return false;
		}

		Raw->Axes = First->GetAxes();

		// A variable file's default instance is never the one asked for, because the weight and
		// size always resolve to explicit coordinates. Keeping it would leave a face and an entry
		// in every report that nothing ever draws from. It is rebuilt on demand if some axis
		// combination really does come back empty.
		if (!Raw->Axes.empty())
		{
			// Shaped runs are keyed by face address, and this frees one, so anything measured
			// against it has to go with it.
			Impl->Shaper->Clear();
			Impl->Layouts.clear();
			Raw->Instances.clear();
		}

		return true;
	}

	FFontData FFolioFontEngine::ReadFontFile(const Rml::String& FileName) const
	{
		// Through the host rather than Rml::GetFileInterface(). RmlUi is a static library, so in
		// Unreal this module has its own copy of that global and it is null: the module that
		// installed the interface set a different one. The host is also what resolves mounts and
		// what makes reading from inside a pak work.
		IFolioHost* Host = GetHost();
		if (Host == nullptr)
		{
			return nullptr;
		}

		auto Bytes = std::make_shared<std::vector<unsigned char>>();
		if (!Host->ReadFile(FileName, *Bytes) || Bytes->empty())
		{
			return nullptr;
		}

		return FFontData(Bytes);
	}

	bool FFolioFontEngine::LoadFontFace(const Rml::String& FileName, int FaceIndex, bool bFallbackFace,
		Rml::Style::FontWeight Weight)
	{
		if (Impl->Library == nullptr)
		{
			return false;
		}

		FFontData Data = ReadFontFile(FileName);
		if (!Data)
		{
			LogError(Format("FolioMsdf: cannot read font face %s", FileName.c_str()));
			return false;
		}

		// The family and style come from the file when the caller did not name them, which is the
		// path RmlUi takes for Rml::LoadFontFace. Reading them needs a face, so a throwaway one is
		// opened before the entry is registered.
		FFolioFontFace Probe(Impl->Library, *Impl->Atlas);
		if (!Probe.Load(Data, FaceIndex, {}))
		{
			LogError(Format("FolioMsdf: %s is not a scalable font face", FileName.c_str()));
			return false;
		}

		const Rml::String Family = Probe.GetFtFace()->family_name != nullptr
			? Rml::String(Probe.GetFtFace()->family_name) : Rml::String("unnamed");
		const Rml::Style::FontStyle Style = (Probe.GetFtFace()->style_flags & FT_STYLE_FLAG_ITALIC) != 0
			? Rml::Style::FontStyle::Italic : Rml::Style::FontStyle::Normal;

		// A variable file covers the whole weight range, so pinning it to the style flags' idea of
		// bold would hide every other weight behind a family that cannot reach them.
		const Rml::Style::FontWeight ResolvedWeight = Weight != Rml::Style::FontWeight::Auto
			? Weight
			: (Probe.IsVariable()
				? Rml::Style::FontWeight::Auto
				: ((Probe.GetFtFace()->style_flags & FT_STYLE_FLAG_BOLD) != 0
					? Rml::Style::FontWeight::Bold : Rml::Style::FontWeight::Normal));

		return RegisterFace(std::move(Data), FaceIndex, Family, Style, ResolvedWeight, bFallbackFace, {});
	}

	bool FFolioFontEngine::RegisterVariableFace(const Rml::String& FileName, const Rml::String& Family,
		Rml::Style::FontStyle Style, const FVariationCoords& PinnedAxes, bool bFallbackFace)
	{
		if (Impl->Library == nullptr)
		{
			return false;
		}

		FFontData Data = ReadFontFile(FileName);
		if (!Data)
		{
			LogError(Format("FolioMsdf: cannot read font face %s", FileName.c_str()));
			return false;
		}

		return RegisterFace(std::move(Data), 0, Family, Style, Rml::Style::FontWeight::Auto,
			bFallbackFace, PinnedAxes);
	}

	bool FFolioFontEngine::LoadFontFace(Rml::Span<const Rml::byte> Data, int FaceIndex, const Rml::String& Family,
		Rml::Style::FontStyle Style, Rml::Style::FontWeight Weight, bool bFallbackFace)
	{
		if (Impl->Library == nullptr)
		{
			return false;
		}

		// This overload is not only for callers with their own bytes: Rml::Debugger registers its
		// embedded face through it as 'rmlui-debugger-font'. Without it the debugger opens with no
		// text at all.
		auto Bytes = std::make_shared<std::vector<unsigned char>>(Data.begin(), Data.end());
		if (!RegisterFace(FFontData(Bytes), FaceIndex, Family, Style, Weight, bFallbackFace, {}))
		{
			LogError(Format("FolioMsdf: cannot load the in-memory font face %s", Family.c_str()));
			return false;
		}
		return true;
	}

	FFolioFontEngine::FFaceEntry* FFolioFontEngine::FindFace(const Rml::String& Family,
		Rml::Style::FontStyle Style, Rml::Style::FontWeight Weight)
	{
		const Rml::String Wanted = Rml::StringUtilities::ToLower(Family);
		const int WantedWeight = ResolveWeight(Weight);

		FFaceEntry* Best = nullptr;
		int BestScore = -1;

		for (const auto& Entry : Impl->Faces)
		{
			if (Entry->Family != Wanted)
			{
				continue;
			}

			// Style is categorical and weight is a distance, so a matching style always beats a
			// closer weight: an upright face at 700 is a better answer for bold than an italic at
			// 400.
			int Score = Entry->Style == Style ? 2000 : 0;
			Score -= std::abs(ResolveWeight(Entry->Weight) - WantedWeight);

			if (Score > BestScore)
			{
				BestScore = Score;
				Best = Entry.get();
			}
		}

		if (Best == nullptr)
		{
			for (const auto& Entry : Impl->Faces)
			{
				if (Entry->bFallback)
				{
					return Entry.get();
				}
			}
		}

		return Best;
	}

	Rml::FontFaceHandle FFolioFontEngine::GetFontFaceHandle(const Rml::String& Family,
		Rml::Style::FontStyle Style, Rml::Style::FontWeight Weight, int Size)
	{
		return GetFontFaceHandle(Family, Style, Weight, Size, 1.0f);
	}

	Rml::FontFaceHandle FFolioFontEngine::GetFontFaceHandle(const Rml::String& Family,
		Rml::Style::FontStyle Style, Rml::Style::FontWeight Weight, int Size, float DpRatio)
	{
		FFaceEntry* Entry = FindFace(Family, Style, Weight);
		if (Entry == nullptr || Size <= 0)
		{
			return 0;
		}

		const float OpticalSize = float(Size) / (DpRatio > 0.0f ? DpRatio : 1.0f);

		// The weight and size choose the instance, so two weights of one variable file resolve to
		// different faces and different atlases.
		FFolioFontFace* Instance = GetInstance(*Entry, BuildCoords(*Entry, Weight, OpticalSize));
		if (Instance == nullptr)
		{
			return 0;
		}

		for (std::size_t Index = 0; Index < Impl->Handles.size(); ++Index)
		{
			const FHandle& Existing = *Impl->Handles[Index];
			if (Existing.Face == Instance && Existing.Size == Size)
			{
				return Rml::FontFaceHandle(Index + 1);
			}
		}

		auto Handle = std::make_unique<FHandle>();
		Handle->Entry = Entry;
		Handle->Face = Instance;
		Handle->Size = Size;
		Handle->OpticalSize = OpticalSize;
		Handle->Weight = Weight;

		const FFolioFontFace& Face = *Instance;
		const float Scale = float(Size);

		Handle->Metrics.size = Size;
		Handle->Metrics.ascent = Face.GetAscentEm() * Scale;
		Handle->Metrics.descent = Face.GetDescentEm() * Scale;
		Handle->Metrics.line_spacing = Face.GetLineSpacingEm() * Scale;
		Handle->Metrics.x_height = Face.GetXHeightEm() * Scale;
		Handle->Metrics.underline_position = Face.GetUnderlinePositionEm() * Scale;
		Handle->Metrics.underline_thickness = std::max(Face.GetUnderlineThicknessEm() * Scale, 1.0f);
		Handle->Metrics.has_ellipsis = Face.HasEllipsis();

		Impl->Handles.push_back(std::move(Handle));

		// Zero is RmlUi's invalid handle, so indices are stored one-based.
		return Rml::FontFaceHandle(Impl->Handles.size());
	}

	FFolioFontEngine::FHandle* FFolioFontEngine::ResolveHandle(Rml::FontFaceHandle Handle)
	{
		if (Handle == 0 || Handle > Impl->Handles.size())
		{
			return nullptr;
		}
		return Impl->Handles[std::size_t(Handle) - 1].get();
	}

	Rml::FontEffectsHandle FFolioFontEngine::PrepareFontEffects(const Rml::FontFaceHandle FaceHandle,
		const Rml::FontEffectList& FontEffects)
	{
		return PrepareFontEffects(FaceHandle, FontEffects, 1.0f);
	}

	Rml::FontEffectsHandle FFolioFontEngine::PrepareFontEffects(const Rml::FontFaceHandle FaceHandle,
		const Rml::FontEffectList& FontEffects, const float DpRatio)
	{
		const FHandle* Resolved = ResolveHandle(FaceHandle);
		if (Resolved == nullptr || FontEffects.empty())
		{
			return 0;
		}

		// Sizes are written against the font size and the field is indexed in em, so everything
		// converts once, here, rather than at every glyph.
		const float ToEm = Resolved->Size > 0 ? 1.0f / float(Resolved->Size) : 0.0f;
		const auto ToPx = [&](const float Value, const Rml::Unit Unit)
		{
			switch (Unit)
			{
			case Rml::Unit::DP: return Value * DpRatio;
			case Rml::Unit::EM: return Value * float(Resolved->Size);
			default: return Value;
			}
		};

		std::vector<FEffectLayer> Layers;

		for (const Rml::SharedPtr<const Rml::FontEffect>& Effect : FontEffects)
		{
			const FFolioFontEffect* Folio = AsFolioFontEffect(Effect.get());
			if (Folio == nullptr)
			{
				// Somebody registered an effect of their own. It would want a baked glyph texture,
				// which this engine does not produce, so it is skipped rather than drawn as a box.
				WarnForeignEffect();
				continue;
			}

			FEffectLayer& Layer = Layers.emplace_back();
			Layer.Params = Folio->Params;
			Layer.bFront = Folio->GetLayer() == Rml::FontEffect::Layer::Front;

			Layer.Colour = Folio->GetColour();
			Layer.OffsetX = ToPx(Folio->OffsetX, Folio->OffsetXUnit);
			Layer.OffsetY = ToPx(Folio->OffsetY, Folio->OffsetYUnit);
			Layer.Params.FillSizePx = ToPx(Folio->Params.FillSizePx, Folio->FillSizeUnit);

			// Widths arrive in the units the stylesheet used and the field is indexed in em.
			float OffsetEm = ToPx(Folio->Params.OffsetEm, Folio->OffsetUnit) * ToEm;
			float SoftnessEm = ToPx(Folio->Params.SoftnessEm, Folio->SoftnessUnit) * ToEm;

			// The field only describes distance out to half its range, and the last texel of that
			// is needed for the effect's own edge to fade out in, so an effect cannot reach as far
			// as the stylesheet may ask. Clamped rather than left to saturate, which fills each
			// glyph's quad with a rectangle of half-covered ink.
			const float MaxEm = float(Impl->Params.MaxEffectEm());
			if (OffsetEm > MaxEm || SoftnessEm > MaxEm)
			{
				WarnEffectClamped(MaxEm);
				OffsetEm = std::min(OffsetEm, MaxEm);
				SoftnessEm = std::min(SoftnessEm, MaxEm);
			}

			// The shader moves a threshold, and a threshold lives in the field's own units, where
			// the whole range spans one. That range is PxRange texels wide whatever the effect cap
			// happens to be, so it is derived from the atlas rather than from the cap: tying the
			// two together would rescale every effect the moment the margin changed.
			const float RangeEm = float(Impl->Params.PxRange) / float(Impl->Params.PxPerEm);
			Layer.Params.OffsetEm = RangeEm > 0.0f ? OffsetEm / RangeEm : 0.0f;
			Layer.Params.SoftnessEm = RangeEm > 0.0f ? SoftnessEm / RangeEm : 0.0f;
		}

		if (Layers.empty())
		{
			return 0;
		}

		Impl->EffectSets.push_back(std::move(Layers));
		return Rml::FontEffectsHandle(Impl->EffectSets.size());
	}

	const Rml::FontMetrics& FFolioFontEngine::GetFontMetrics(Rml::FontFaceHandle Handle)
	{
		const FHandle* Resolved = ResolveHandle(Handle);
		return Resolved != nullptr ? Resolved->Metrics : Impl->EmptyMetrics;
	}

	FFolioFontFace* FFolioFontEngine::FindGlyphFallback(FHandle& Resolved, char32_t Codepoint)
	{
		if (const auto Found = Resolved.GlyphFallback.find(Codepoint); Found != Resolved.GlyphFallback.end())
		{
			return Found->second;
		}

		FFolioFontFace* Answer = nullptr;

		// Two passes, so a face registered as a fallback is preferred over one that merely happens
		// to cover the character. Within a pass, registration order decides.
		for (int Pass = 0; Pass < 2 && Answer == nullptr; ++Pass)
		{
			const bool bWantFallback = Pass == 0;

			for (const std::unique_ptr<FFaceEntry>& Entry : Impl->Faces)
			{
				if (Entry.get() == Resolved.Entry || Entry->bFallback != bWantFallback
					|| Entry->Instances.empty())
				{
					continue;
				}

				// Coverage is a property of the file, so any instance can answer it. Asking one
				// that already exists keeps a face nobody ends up drawing from being cut at this
				// size just to be rejected.
				if (Entry->Instances.front().second->GetGlyphIndex(Codepoint) == 0)
				{
					continue;
				}

				Answer = GetInstance(*Entry, BuildCoords(*Entry, Resolved.Weight, Resolved.OpticalSize));
				if (Answer != nullptr)
				{
					break;
				}
			}
		}

		Resolved.GlyphFallback.emplace(Codepoint, Answer);
		return Answer;
	}

	const FFolioFontEngine::FLayout& FFolioFontEngine::LayoutString(FHandle& Resolved, Rml::StringView String,
		const Rml::TextShapingContext& TextShapingContext)
	{
		std::string& Key = Impl->LayoutKey;
		Key.clear();
		const void* HandleAddress = &Resolved;
		Key.append(reinterpret_cast<const char*>(&HandleAddress), sizeof(HandleAddress));
		Key.push_back(char(int(TextShapingContext.text_direction) * 2
			+ (TextShapingContext.font_kerning == Rml::Style::FontKerning::None ? 1 : 0)));
		Key.append(TextShapingContext.language);
		Key.push_back('\0');
		Key.append(TextShapingContext.context_before.begin(), TextShapingContext.context_before.size());
		Key.push_back('\0');
		Key.append(TextShapingContext.context_after.begin(), TextShapingContext.context_after.size());
		Key.push_back('\0');
		Key.append(String.begin(), String.size());

		if (const auto Found = Impl->Layouts.find(Key); Found != Impl->Layouts.end())
		{
			return Found->second;
		}

		FOLIO_TRACE_SCOPE("Folio/LayoutString");

		if (Impl->Layouts.size() >= MaxLayouts)
		{
			Impl->Layouts.clear();
		}
		FLayout& Layout = Impl->Layouts[Key];

		// The string with its context either side: the context is shaped against and never drawn.
		std::vector<char32_t>& Codepoints = Impl->Codepoints;
		Codepoints.clear();
		for (auto It = Rml::StringIteratorU8(TextShapingContext.context_before); It; ++It)
		{
			Codepoints.push_back(char32_t(*It));
		}
		const std::size_t Lead = Codepoints.size();
		for (auto It = Rml::StringIteratorU8(String); It; ++It)
		{
			Codepoints.push_back(char32_t(*It));
		}
		const std::size_t Count = Codepoints.size() - Lead;
		for (auto It = Rml::StringIteratorU8(TextShapingContext.context_after); It; ++It)
		{
			Codepoints.push_back(char32_t(*It));
		}
		const char32_t* Text = Codepoints.data() + Lead;

		Layout.CharCount = unsigned(Count);
		if (Count == 0)
		{
			return Layout;
		}

		// Faces first. The face the document asked for answers for everything it has, and for
		// everything no face has: a character nobody covers stays with the primary, so it is
		// missing in one predictable way rather than differently wherever it appears. A mark or a
		// joiner goes with the character before it whenever that face can take it, so a cluster
		// is never split across two faces.
		FFolioFontFace& Primary = *Resolved.Face;
		std::vector<FFolioFontFace*>& Faces = Impl->CodepointFaces;
		Faces.assign(Count, &Primary);
		for (std::size_t Index = 0; Index < Count; ++Index)
		{
			const char32_t Codepoint = Text[Index];
			if (Index > 0 && IsClusterExtender(Codepoint) && Faces[Index - 1] != &Primary
				&& Faces[Index - 1]->GetGlyphIndex(Codepoint) != 0)
			{
				Faces[Index] = Faces[Index - 1];
			}
			else if (Primary.GetGlyphIndex(Codepoint) == 0)
			{
				if (Index > 0 && IsClusterExtender(Codepoint))
				{
					Faces[Index] = Faces[Index - 1];
				}
				else if (FFolioFontFace* Fallback = FindGlyphFallback(Resolved, Codepoint))
				{
					Faces[Index] = Fallback;
				}
			}
		}

		// Then the order runs are drawn in. A string with nothing right to left and a left-to-right
		// base is one run at level 0, which is every string most games ever draw.
		const int BaseLevel = TextShapingContext.text_direction == Rml::Style::Direction::Rtl ? 1
			: (TextShapingContext.text_direction == Rml::Style::Direction::Ltr ? 0 : -1);
		std::vector<FBidiRun>& Runs = Impl->Runs;
		Runs.clear();
		if (BaseLevel != 1 && !MayNeedBidi(Text, Count))
		{
			Runs.push_back(FBidiRun{ 0, Count, 0 });
		}
		else
		{
			Impl->Bidi.Analyse(Text, Count, FBidiText::EEncoding::Utf32, BaseLevel);
			Impl->Bidi.GetVisualRuns(0, Count, Runs);
		}

		// Over the context too, so a string opening with punctuation takes the script around it.
		ResolveScripts(Codepoints.data(), Codepoints.size(), Impl->Scripts);
		const std::uint32_t* Scripts = Impl->Scripts.data() + Lead;

		Layout.bStartsLogically = !Runs.empty() && Runs.front().Begin == 0 && !Runs.front().IsRtl();

		// Every stretch of one face and one script within a run is shaped on its own, with the
		// whole string as context, and a right-to-left run's stretches are laid down last first.
		std::vector<FShapeItem> Items;
		for (const FBidiRun& Run : Runs)
		{
			Items.clear();
			for (std::size_t Begin = Run.Begin; Begin < Run.End;)
			{
				std::size_t End = Begin + 1;
				while (End < Run.End && Faces[End] == Faces[Begin] && Scripts[End] == Scripts[Begin])
				{
					++End;
				}

				FShapeItem& Item = Items.emplace_back();
				Item.Text = Codepoints.data();
				Item.Count = unsigned(Codepoints.size());
				Item.Begin = unsigned(Lead + Begin);
				Item.End = unsigned(Lead + End);
				Item.Script = Scripts[Begin];
				Item.bRtl = Run.IsRtl();
				Begin = End;
			}

			if (Run.IsRtl())
			{
				std::reverse(Items.begin(), Items.end());
			}

			for (const FShapeItem& Item : Items)
			{
				FFolioFontFace* Face = Faces[Item.Begin - Lead];
				for (const FShapedGlyph& Glyph : Impl->Shaper->Get(*Face, Item, TextShapingContext))
				{
					FLaidGlyph& Laid = Layout.Glyphs.emplace_back();
					Laid.Face = Face;
					Laid.Glyph = Glyph;
					Laid.Glyph.CharIndex += Item.Begin - unsigned(Lead);
				}
			}
		}

		// Whatever fields the string needs that its faces have not made yet are made together, a run of one face at a
		// time, rather than one by one as the string is measured.
		std::vector<unsigned int>& Indices = Impl->PrepareIndices;
		for (std::size_t Begin = 0; Begin < Layout.Glyphs.size();)
		{
			FFolioFontFace* Face = Layout.Glyphs[Begin].Face;
			Indices.clear();
			std::size_t End = Begin;
			for (; End < Layout.Glyphs.size() && Layout.Glyphs[End].Face == Face; ++End)
			{
				Indices.push_back(Layout.Glyphs[End].Glyph.GlyphIndex);
			}
			Face->PrepareGlyphs(Indices);
			Begin = End;
		}

		return Layout;
	}

	float FFolioFontEngine::GetStringWidthExact(Rml::FontFaceHandle Handle, Rml::StringView String,
		const Rml::TextShapingContext& TextShapingContext, Rml::Character PriorCharacter)
	{
		FOLIO_TRACE_SCOPE("Folio/GetStringWidth");

		FHandle* Resolved = ResolveHandle(Handle);
		if (Resolved == nullptr)
		{
			return 0.0f;
		}

		const float Scale = float(Resolved->Size);
		const FLayout& Layout = LayoutString(*Resolved, String, TextShapingContext);

		// Advances accumulate in fractional pixels and round once, at the end of whatever is being
		// measured. Rounded per glyph, a line's width would depend on how its rounding errors add
		// up at that size, and words would move between lines when the ratio changed.
		float Width = 0.0f;

		// The character before the string is the previous line's last, and it is not part of the
		// run, so its kerning pair is resolved on its own. Only the `kern` table can answer that,
		// which is what RmlUi's own engine does here too.
		if (!Layout.Glyphs.empty() && Layout.bStartsLogically && PriorCharacter != Rml::Character::Null
			&& TextShapingContext.font_kerning != Rml::Style::FontKerning::None)
		{
			const FLaidGlyph& First = Layout.Glyphs.front();
			const unsigned int PriorGlyph = First.Face->GetGlyphIndex(char32_t(PriorCharacter));
			if (PriorGlyph != 0)
			{
				Width += First.Face->GetKerningEm(PriorGlyph, First.Glyph.GlyphIndex) * Scale;
			}
		}

		for (const FLaidGlyph& Laid : Layout.Glyphs)
		{
			if (Laid.Face->GetOrAppendGlyph(Laid.Glyph.GlyphIndex) == nullptr)
			{
				continue;
			}

			Width += Laid.Glyph.AdvanceEm * Scale + TextShapingContext.letter_spacing;
		}

		return std::max(Width, 0.0f);
	}

	int FFolioFontEngine::GetStringWidth(Rml::FontFaceHandle Handle, Rml::StringView String,
		const Rml::TextShapingContext& TextShapingContext, Rml::Character PriorCharacter)
	{
		return RoundToPixels(GetStringWidthExact(Handle, String, TextShapingContext, PriorCharacter));
	}

	void FFolioFontEngine::GetCaretOffsets(Rml::FontFaceHandle Handle, Rml::StringView String,
		const Rml::TextShapingContext& TextShapingContext, Rml::Vector<float>& OutOffsets)
	{
		FOLIO_TRACE_SCOPE("Folio/GetCaretOffsets");

		OutOffsets.assign(String.size() + 1, 0.0f);

		FHandle* Resolved = ResolveHandle(Handle);
		if (Resolved == nullptr || String.size() == 0)
		{
			return;
		}

		const float Scale = float(Resolved->Size);
		const FLayout& Layout = LayoutString(*Resolved, String, TextShapingContext);
		const std::size_t Count = Layout.CharCount;

		// Each glyph's advance belongs to the character its cluster starts at; a cluster is that
		// character up to the next one any glyph starts at.
		std::vector<float> Advance(Count, 0.0f);
		std::vector<bool> Starts(Count + 1, false);
		Starts[Count] = true;
		for (const FLaidGlyph& Laid : Layout.Glyphs)
		{
			if (Laid.Glyph.CharIndex < Count)
			{
				Advance[Laid.Glyph.CharIndex] += Laid.Glyph.AdvanceEm * Scale + TextShapingContext.letter_spacing;
				Starts[Laid.Glyph.CharIndex] = true;
			}
		}

		// A ligature's advance is shared evenly between the characters it stands for, which is
		// where a browser puts a caret inside one too.
		std::vector<float> Before(Count + 1, 0.0f);
		for (std::size_t Index = 0; Index < Count;)
		{
			std::size_t End = Index + 1;
			while (!Starts[End])
			{
				++End;
			}
			const float Share = Advance[Index] / float(End - Index);
			for (std::size_t Inside = Index; Inside < End; ++Inside)
			{
				Before[Inside + 1] = Before[Inside] + Share;
			}
			Index = End;
		}

		std::size_t Char = 0;
		for (std::size_t Byte = 0; Byte <= String.size(); ++Byte)
		{
			const bool bBoundary = Byte == String.size() || (static_cast<unsigned char>(String.begin()[Byte]) & 0xC0) != 0x80;
			if (bBoundary && Byte > 0)
			{
				++Char;
			}
			OutOffsets[Byte] = Before[std::min(Char, Count)];
		}
	}

	Rml::UniquePtr<Rml::BidiParagraph> FFolioFontEngine::AnalyseBidi(Rml::StringView Text, Rml::Style::Direction Direction)
	{
		FOLIO_TRACE_SCOPE("Folio/AnalyseBidi");

		const int BaseLevel = Direction == Rml::Style::Direction::Rtl ? 1 : (Direction == Rml::Style::Direction::Ltr ? 0 : -1);
		if (BaseLevel != 1 && !MayNeedBidiUtf8(Text.begin(), Text.size()))
		{
			return nullptr;
		}

		auto Paragraph = Rml::MakeUnique<FBidiParagraph>();
		Paragraph->Text.Analyse(Text.begin(), Text.size(), FBidiText::EEncoding::Utf8, BaseLevel);
		return Paragraph;
	}

	int FFolioFontEngine::GenerateString(Rml::RenderManager& RenderManager, Rml::FontFaceHandle FaceHandle,
		Rml::FontEffectsHandle EffectsHandle, Rml::StringView String, Rml::Vector2f Position,
		Rml::ColourbPremultiplied Colour, float Opacity, const Rml::TextShapingContext& TextShapingContext,
		Rml::TexturedMeshList& MeshList)
	{
		FOLIO_TRACE_SCOPE("Folio/GenerateString");

		return GenerateInternal(RenderManager, FaceHandle, EffectsHandle, String, Position, Colour, Opacity,
			TextShapingContext, nullptr, MeshList);
	}

	int FFolioFontEngine::GenerateStringPainted(Rml::RenderManager& RenderManager, Rml::FontFaceHandle FaceHandle,
		Rml::FontEffectsHandle EffectsHandle, Rml::StringView String, Rml::Vector2f Position,
		Rml::ColourbPremultiplied Colour, float Opacity, const Rml::TextShapingContext& TextShapingContext,
		const IGlyphPainter& Painter, Rml::TexturedMeshList& MeshList)
	{
		FOLIO_TRACE_SCOPE("Folio/GenerateStringPainted");

		return GenerateInternal(RenderManager, FaceHandle, EffectsHandle, String, Position, Colour, Opacity,
			TextShapingContext, &Painter, MeshList);
	}

	bool FFolioFontEngine::ShouldHint(const FHandle& Resolved, Rml::FontEffectsHandle EffectsHandle,
		const Rml::TextShapingContext& TextShapingContext, const IGlyphPainter* Painter) const
	{
		if (!TextShapingContext.pixel_aligned || !Impl->bCoverageSupported || Impl->HintThreshold <= 0.0f
			|| float(Resolved.Size) > Impl->HintThreshold)
		{
			return false;
		}

		if (Painter != nullptr && Painter->MovesGlyphs())
		{
			return false;
		}

		// All passes take the same path, or an outline drawn from the field would sit a fraction
		// of a pixel off the hinted glyph it surrounds.
		if (EffectsHandle != 0 && std::size_t(EffectsHandle) <= Impl->EffectSets.size())
		{
			for (const FEffectLayer& Layer : Impl->EffectSets[std::size_t(EffectsHandle) - 1])
			{
				if (!IsHardShadow(Layer.Params))
				{
					return false;
				}
			}
		}

		return true;
	}

	int FFolioFontEngine::GenerateInternal(Rml::RenderManager& RenderManager, Rml::FontFaceHandle FaceHandle,
		Rml::FontEffectsHandle EffectsHandle, Rml::StringView String, Rml::Vector2f Position,
		Rml::ColourbPremultiplied Colour, float Opacity, const Rml::TextShapingContext& TextShapingContext,
		const IGlyphPainter* Painter, Rml::TexturedMeshList& MeshList)
	{
		FHandle* Resolved = ResolveHandle(FaceHandle);
		if (Resolved == nullptr)
		{
			return 0;
		}

		const bool bHinted = ShouldHint(*Resolved, EffectsHandle, TextShapingContext, Painter);

		// Deliberately not cleared. RmlUi calls this once per laid-out line with one accumulating
		// list, so clearing it drops every line but the last - correct layout, and only the final
		// line drawn.

		// Effects are extra passes over the same glyphs, drawn first so the text lands on top.
		// They share the atlas and differ only in which threshold the shader reads it at, so an
		// outline costs one more quad per glyph and nothing else.
		if (EffectsHandle != 0 && std::size_t(EffectsHandle) <= Impl->EffectSets.size())
		{
			for (const FEffectLayer& Layer : Impl->EffectSets[std::size_t(EffectsHandle) - 1])
			{
				if (!Layer.bFront)
				{
					AppendPass(RenderManager, *Resolved, String, Position + Rml::Vector2f(Layer.OffsetX, Layer.OffsetY),
						Layer.Colour.ToPremultiplied(Opacity), TextShapingContext, &Layer.Params, Painter, bHinted, MeshList);
				}
			}
		}

		const int Width = AppendPass(RenderManager, *Resolved, String, Position, Colour, TextShapingContext,
			nullptr, Painter, bHinted, MeshList);

		// After the glyph, not before. RmlUi lets an effect choose a side and every one it ships
		// picks the back, which is why drawing them all behind went unnoticed - until a fill
		// pattern asked to go in front and the glyph painted straight over it.
		if (EffectsHandle != 0 && std::size_t(EffectsHandle) <= Impl->EffectSets.size())
		{
			for (const FEffectLayer& Layer : Impl->EffectSets[std::size_t(EffectsHandle) - 1])
			{
				if (Layer.bFront)
				{
					AppendPass(RenderManager, *Resolved, String, Position + Rml::Vector2f(Layer.OffsetX, Layer.OffsetY),
						Layer.Colour.ToPremultiplied(Opacity), TextShapingContext, &Layer.Params, Painter, bHinted, MeshList);
				}
			}
		}

		return Width;
	}

	int FFolioFontEngine::AppendPass(Rml::RenderManager& RenderManager, FHandle& Resolved,
		Rml::StringView String, Rml::Vector2f Position, Rml::ColourbPremultiplied Colour,
		const Rml::TextShapingContext& TextShapingContext, const FMsdfEffectParams* Effect,
		const IGlyphPainter* Painter, bool bHinted, Rml::TexturedMeshList& MeshList)
	{
		const float Scale = float(Resolved.Size);
		const float Texels = float(Impl->PageSize);
		FMsdfAtlas& CoverageAtlas = Impl->CoverageAtlas->GetAtlas();

		// A hinted shadow is the bitmap again, so its offset lands on whole pixels like the glyph.
		if (bHinted)
		{
			Position = Rml::Vector2f(std::round(Position.x), std::round(Position.y));
		}

		// One mesh per atlas page per pass: pages belong to the shared atlas rather than to a
		// face, so a string that borrows a glyph from a second face still draws as one quad batch.
		// A string almost always sits on a single page; it only splits when a face has outgrown one.
		std::vector<int> MeshForFieldPage;
		std::vector<int> MeshForCoveragePage;

		const auto MeshFor = [&](std::vector<int>& MeshForPage, int Page, const Rml::Texture Texture) -> Rml::Mesh&
		{
			if (std::size_t(Page) >= MeshForPage.size())
			{
				MeshForPage.resize(std::size_t(Page) + 1, -1);
			}

			if (MeshForPage[std::size_t(Page)] < 0)
			{
				// A mesh already in the list for this texture belongs to an earlier line of the
				// same element, and joining it keeps a paragraph to one draw rather than one per
				// line. Order is unaffected: every pass of every line resolves to the same entry.
				int Existing = -1;
				for (std::size_t Index = 0; Index < MeshList.size(); ++Index)
				{
					if (MeshList[Index].texture == Texture)
					{
						Existing = int(Index);
						break;
					}
				}

				if (Existing < 0)
				{
					Existing = int(MeshList.size());
					MeshList.emplace_back();
					MeshList.back().texture = Texture;
				}

				MeshForPage[std::size_t(Page)] = Existing;
			}

			return MeshList[std::size_t(MeshForPage[std::size_t(Page)])].mesh;
		};

		const FLayout& Layout = LayoutString(Resolved, String, TextShapingContext);

		float Pen = 0.0f;
		unsigned int PreviousCharIndex = ~0u;

		for (const FLaidGlyph& Laid : Layout.Glyphs)
		{
			FFolioFontFace& Face = *Laid.Face;
			const FShapedGlyph& Glyph = Laid.Glyph;

			const unsigned int CharIndex = Glyph.CharIndex;
			const bool bClusterTail = CharIndex == PreviousCharIndex;
			PreviousCharIndex = CharIndex;

			const FGlyphBox* Box = Face.GetOrAppendGlyph(Glyph.GlyphIndex);
			if (Box == nullptr)
			{
				continue;
			}

			unsigned int DrawnGlyph = Glyph.GlyphIndex;
			Rml::ColourbPremultiplied GlyphColour = Colour;
			Rml::Vector2f GlyphOffset(0.0f, 0.0f);
			bool bDraw = true;

			if (Painter != nullptr)
			{
				float Alpha = 1.0f;
				bDraw = Painter->PaintGlyph(CharIndex, Alpha, GlyphOffset);

				// Every channel, because the colour is premultiplied: scaling alpha alone would
				// leave the colour brighter than its coverage and the glyph would glow as it
				// faded rather than dissolving.
				if (bDraw && Alpha < 1.0f)
				{
					const float Clamped = Alpha > 0.0f ? Alpha : 0.0f;
					GlyphColour = Rml::ColourbPremultiplied(
						Rml::byte(float(Colour.red) * Clamped),
						Rml::byte(float(Colour.green) * Clamped),
						Rml::byte(float(Colour.blue) * Clamped),
						Rml::byte(float(Colour.alpha) * Clamped));
					bDraw = GlyphColour.alpha > 0;
				}

				if (bDraw)
				{
					if (const char32_t Substitute = Painter->SubstituteGlyph(CharIndex))
					{
						// One substitute per cluster: the marks and ligature parts after the first
						// glyph would otherwise each draw a random character of their own.
						const unsigned int SubstituteIndex = bClusterTail ? 0 : Face.GetGlyphIndex(Substitute);
						const FGlyphBox* SubstituteBox = SubstituteIndex != 0 ? Face.GetOrAppendGlyph(SubstituteIndex) : nullptr;
						if (SubstituteBox != nullptr)
						{
							GlyphOffset.x += (Glyph.AdvanceEm - SubstituteBox->AdvanceEm) * Scale * 0.5f;
							Box = SubstituteBox;
							DrawnGlyph = SubstituteIndex;
						}
						else
						{
							bDraw = false;
						}
					}
				}
			}

			// Snap the pen, not the glyph. Rounding a composed origin quantises each glyph's own
			// bearing along with the pen, so characters meant to share a baseline land on slightly
			// different ones. It is invisible at text sizes and unmistakable once a transform
			// magnifies it.
			//
			// Plane bounds are y-up from the baseline; RmlUi's y runs down the screen. So is the
			// shaper's offset, which only a mark attached to another glyph carries.
			const float PenX = std::round(Position.x + Pen + Glyph.OffsetXEm * Scale);
			const float BaselineY = std::round(Position.y - Glyph.OffsetYEm * Scale);

			const FRasterGlyph* Raster = bHinted && bDraw && !Box->bEmpty
				? Face.GetOrRasterGlyph(DrawnGlyph, Resolved.Size, CoverageAtlas) : nullptr;
			if (bHinted && bDraw && !Box->bEmpty && Raster == nullptr && CoverageAtlas.GetPageCount() == 0)
			{
				// The renderer has no coverage pages at all; this glyph and everything after it
				// stays on fields.
				Impl->bCoverageSupported = false;
			}

			if (Raster != nullptr)
			{
				if (!Raster->bEmpty)
				{
					const Rml::Texture Texture = Impl->CoverageAtlas->GetPageTexture(RenderManager, Raster->Page);
					Rml::Mesh& Mesh = MeshFor(MeshForCoveragePage, Raster->Page, Texture);

					// Whole pixels throughout, texel for pixel, or the bitmap blurs.
					const Rml::Vector2f Origin(
						PenX + float(Raster->Left) + std::round(GlyphOffset.x),
						BaselineY - float(Raster->Top) + std::round(GlyphOffset.y));
					const Rml::Vector2f Dimensions(float(Raster->Width), float(Raster->Height));
					const Rml::Vector2f TopLeftUv(float(Raster->AtlasX) / Texels, float(Raster->AtlasY) / Texels);
					const Rml::Vector2f BottomRightUv(float(Raster->AtlasX + Raster->Width) / Texels,
						float(Raster->AtlasY + Raster->Height) / Texels);

					Rml::MeshUtilities::GenerateQuad(Mesh, Origin, Dimensions, GlyphColour, TopLeftUv, BottomRightUv);
				}
			}
			else if (!Box->bEmpty && bDraw)
			{
				const Rml::Texture Texture = Effect != nullptr
					? Face.GetEffectTexture(RenderManager, Box->Page, *Effect)
					: Face.GetPageTexture(RenderManager, Box->Page);
				Rml::Mesh& Mesh = MeshFor(MeshForFieldPage, Box->Page, Texture);

				// Added after the snap rather than before it: a glyph the painter is moving is
				// moving smoothly, and quantising that to whole pixels would make it judder.
				const Rml::Vector2f Origin(
					PenX + Box->PlaneLeft * Scale + GlyphOffset.x,
					BaselineY - Box->PlaneTop * Scale + GlyphOffset.y);
				const Rml::Vector2f Dimensions(
					(Box->PlaneRight - Box->PlaneLeft) * Scale,
					(Box->PlaneTop - Box->PlaneBottom) * Scale);

				const Rml::Vector2f TopLeftUv(Box->AtlasLeft / Texels, Box->AtlasTop / Texels);
				const Rml::Vector2f BottomRightUv(Box->AtlasRight / Texels, Box->AtlasBottom / Texels);

				Rml::MeshUtilities::GenerateQuad(Mesh, Origin, Dimensions, GlyphColour, TopLeftUv, BottomRightUv);
			}

			Pen += Glyph.AdvanceEm * Scale + TextShapingContext.letter_spacing;
		}

		return RoundToPixels(std::max(Pen, 0.0f));
	}

	int FFolioFontEngine::GetVersion(Rml::FontFaceHandle Handle)
	{
		const FHandle* Resolved = ResolveHandle(Handle);
		return Resolved != nullptr ? Resolved->Face->GetVersion() : 0;
	}

	void FFolioFontEngine::Shutdown()
	{
		ReleaseFontResources();
	}

	void FFolioFontEngine::ReleaseFontResources()
	{
		// Handles are what RmlUi holds, and it treats every one as invalid after this call. The
		// faces and their atlases stay: regenerating fields is expensive and they are the thing
		// worth keeping.
		Impl->Handles.clear();
		Impl->Shaper->Clear();
		Impl->Layouts.clear();

		// Write the fields back before anything is torn down, so a run that generated glyphs is
		// the last one that has to.
		for (const auto& Entry : Impl->Faces)
		{
			for (const auto& Instance : Entry->Instances)
			{
				Instance.second->FlushCache();
			}
		}

		// The textures cannot stay, though. Rml::Shutdown calls this and then asserts that no
		// callback texture survived it, so holding on to them reports a leak and warns about
		// memory corruption on the way out.
		Impl->Atlas->ReleaseTextures();
		Impl->CoverageAtlas->ReleaseTextures();
	}

	void FFolioFontEngine::SetHintingThreshold(const float MaxPixels)
	{
		Impl->HintThreshold = std::max(MaxPixels, 0.0f);
	}

	float FFolioFontEngine::GetHintingThreshold() const
	{
		return Impl->HintThreshold;
	}

	std::string FFolioFontEngine::GetReport() const
	{
		const FMsdfAtlas& Atlas = Impl->Atlas->GetAtlas();
		std::string Report = "engine=FolioMsdf faces=" + std::to_string(Impl->Faces.size())
			+ " shaper=" + Impl->Shaper->GetShaperName()
			+ " runs=" + std::to_string(Impl->Shaper->GetSize())
			+ " handles=" + std::to_string(Impl->Handles.size())
			+ " pages=" + std::to_string(Atlas.GetPageCount())
			+ " atlas=" + std::to_string(Atlas.GetByteSize() / (1024 * 1024)) + "MB"
			+ " glyphs=" + std::to_string(Atlas.GetGlyphCount());

		const FMsdfAtlas& Coverage = Impl->CoverageAtlas->GetAtlas();
		Report += " hint-below=" + std::to_string(int(Impl->HintThreshold)) + "px"
			+ " coverage-pages=" + std::to_string(Coverage.GetPageCount())
			+ " coverage=" + std::to_string(Coverage.GetByteSize() / 1024) + "KB"
			+ " hinted=" + std::to_string(Coverage.GetGlyphCount());

		for (const auto& Entry : Impl->Faces)
		{
			for (const auto& Instance : Entry->Instances)
			{
				const FFolioFontFace& Face = *Instance.second;
				Report += "\n  " + Entry->Family
					+ " style=" + (Entry->Style == Rml::Style::FontStyle::Italic ? "italic" : "normal")
					+ " variable=" + (Face.IsVariable() ? "yes" : "no")
					+ " axes=" + (Instance.first.empty() ? Rml::String("default") : Instance.first)
					+ " glyphs=" + std::to_string(Face.GetGlyphCount())
					+ " hinted=" + std::to_string(Face.GetRasterGlyphCount())
					+ " cached=" + std::to_string(Face.GetCacheHits())
					+ " generated=" + std::to_string(Face.GetCacheMisses());
			}
		}

		return Report;
	}
}

#endif
