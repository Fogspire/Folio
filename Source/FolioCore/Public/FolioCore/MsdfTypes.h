#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Folio
{
	/// Handle into an IMsdfTextureSink. The value is the renderer's own Rml::TextureHandle, so it
	/// can be handed to RmlUi through CallbackTextureInterface::SetTextureHandle unchanged.
	using FMsdfHandle = std::uint64_t;

	inline constexpr FMsdfHandle InvalidMsdfHandle = 0;

	struct FMsdfPoint
	{
		int X = 0;
		int Y = 0;
	};

	struct FMsdfRect
	{
		int X = 0;
		int Y = 0;
		int Width = 0;
		int Height = 0;
	};

	/// Fields are generated once per face at PxPerEm and reused at every font size, so these two
	/// numbers fix both the memory cost and the reach of every font effect: a distance beyond
	/// PxRange/2 either side of the edge is clamped, and an outline wider than that stops growing.
	struct FMsdfAtlasParams
	{
		int PxPerEm = 48;
		int PxRange = 12;

		friend bool operator==(const FMsdfAtlasParams& A, const FMsdfAtlasParams& B)
		{
			return A.PxPerEm == B.PxPerEm && A.PxRange == B.PxRange;
		}
		friend bool operator!=(const FMsdfAtlasParams& A, const FMsdfAtlasParams& B) { return !(A == B); }

		/// The furthest an effect may reach, in em.
		///
		/// Not simply half the field's reach. Past PxRange/2 the field is saturated: one texel
		/// there says "at least this far away" and so does one a whole em away, and they are the
		/// same number. An outline whose edge lands exactly on that value therefore has no outside
		/// - every texel beyond it reads as sitting on the edge, at half coverage, filling the
		/// glyph's whole quad with a rectangle of ink. A texel of margin leaves the edge somewhere
		/// the field can still describe, and gives the antialiasing ramp room to reach zero.
		double MaxEffectEm() const
		{
			const double UsableTexels = 0.5 * double(PxRange) - EffectMarginTexels;
			return UsableTexels > 0.0 ? UsableTexels / double(PxPerEm) : 0.0;
		}

		/// Texels of field held back from the effect cap, for the ramp to fade out in.
		static constexpr double EffectMarginTexels = 1.0;
	};

	/// Selects the branch taken by FolioMsdfShade. Fill reads the median of the three MSDF
	/// channels for sharp corners; the rest read the true signed distance in alpha, which is
	/// smooth enough to dilate and blur.
	enum class EMsdfEffect : std::uint8_t
	{
		Fill = 0,
		Outline = 1,
		Glow = 2,
		/// A hinted glyph bitmap: coverage read straight from a single-channel page, with the blend
		/// corrected for gamma by the text colour's luminance. The renderer sets this on the pages it
		/// creates for CreateCoveragePage; no font effect produces it.
		Coverage = 3,
		/// The same coverage for a target that blends in linear light, where it needs no correction.
		CoverageLinear = 4,
	};

	struct FMsdfEffectParams
	{
		EMsdfEffect Effect = EMsdfEffect::Fill;
		/// Distance to move the threshold, in em. Positive dilates.
		float OffsetEm = 0.0f;
		/// Width of the smoothstep band, in em. Zero gives a hard edge.
		float SoftnessEm = 0.0f;

		/// A texture the coverage is multiplied by, so text can be filled with a pattern rather
		/// than a colour. Empty for the ordinary case.
		///
		/// Named rather than handed over as a handle, because a font effect is built while the
		/// stylesheet is parsed and only the renderer can turn a path into a texture. The renderer
		/// resolves it once per distinct name.
		std::string FillImage;
		/// Tile size in pixels. The pattern is anchored to the screen, not to the text, so a
		/// scanline stays put while text moves under it.
		float FillSizePx = 0.0f;

		friend bool operator==(const FMsdfEffectParams& A, const FMsdfEffectParams& B)
		{
			return A.Effect == B.Effect && A.OffsetEm == B.OffsetEm && A.SoftnessEm == B.SoftnessEm
				&& A.FillSizePx == B.FillSizePx && A.FillImage == B.FillImage;
		}
		friend bool operator!=(const FMsdfEffectParams& A, const FMsdfEffectParams& B) { return !(A == B); }
	};

	/// The uniforms FolioMsdfShade (Shaders/Private/FolioMsdf.ush) takes for one page and effect.
	///
	/// Every renderer computes these the same way or text differs between them, so a host builds
	/// them here rather than from the parameters itself.
	struct FMsdfShaderParams
	{
		/// PxRange over the page size, unhalved: the shader applies the half itself.
		float UnitRangeX = 0.0f;
		float UnitRangeY = 0.0f;
		/// The field value at the outline. msdfgen writes the edge at 0.5.
		float Threshold = 0.5f;
		/// EMsdfEffect as a float, which is how the shader branches on it.
		float Mode = 0.0f;
		float OffsetEm = 0.0f;
		float SoftnessEm = 0.0f;
	};

	inline FMsdfShaderParams MakeMsdfShaderParams(const FMsdfAtlasParams& Atlas, FMsdfPoint PageSize,
		const FMsdfEffectParams& Effect)
	{
		FMsdfShaderParams Params;
		Params.UnitRangeX = PageSize.X > 0 ? float(Atlas.PxRange) / float(PageSize.X) : 0.0f;
		Params.UnitRangeY = PageSize.Y > 0 ? float(Atlas.PxRange) / float(PageSize.Y) : 0.0f;
		Params.Mode = float(int(Effect.Effect));
		Params.OffsetEm = Effect.OffsetEm;
		Params.SoftnessEm = Effect.SoftnessEm;
		return Params;
	}

	/// One glyph or vector sprite in an atlas.
	///
	/// Plane bounds are in em relative to the origin (baseline for glyphs), so a quad is built by
	/// scaling them by the font size. Atlas bounds are in texels on the named page. The two differ
	/// by the field padding, which is why they are stored separately rather than derived.
	struct FGlyphBox
	{
		float PlaneLeft = 0.0f;
		float PlaneBottom = 0.0f;
		float PlaneRight = 0.0f;
		float PlaneTop = 0.0f;

		float AtlasLeft = 0.0f;
		float AtlasBottom = 0.0f;
		float AtlasRight = 0.0f;
		float AtlasTop = 0.0f;

		/// Horizontal advance in em, from the unhinted outline so that it scales linearly.
		float AdvanceEm = 0.0f;

		std::uint16_t Page = 0;
		/// True for a glyph with no outline, such as a space. It still advances.
		bool bEmpty = false;
	};

	/// One variable-font axis setting. Tag is the four-character OpenType tag, e.g. "wght".
	struct FVariationAxisValue
	{
		char Tag[5] = { 0, 0, 0, 0, 0 };
		float Value = 0.0f;

		friend bool operator==(const FVariationAxisValue& A, const FVariationAxisValue& B)
		{
			return A.Value == B.Value && std::string(A.Tag) == std::string(B.Tag);
		}
	};

	/// The quantized axis values identifying one atlas. Sorted by tag so two logically equal
	/// coordinate sets hash the same.
	using FVariationCoords = std::vector<FVariationAxisValue>;
}
