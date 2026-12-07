#pragma once

#include "FolioCore/FolioCoreAPI.h"

#include <RmlUi/Core/Types.h>

#include <cstdint>
#include <vector>

/**
 * Gradient decorators, baked into textures.
 *
 * RmlUi expresses every gradient as a compiled shader, which normally means a fragment shader
 * per gradient type. A renderer with no seam for that (Slate's MakeCustomVerts, or an engine's
 * canvas API) does not need one: a gradient is a pure function of position, so evaluating it once
 * into a small texture and sampling that gives the same picture with no shader plumbing at all.
 *
 * The geometry's texture coordinates arrive as pixel offsets inside the element's box rather
 * than as normalised UVs, which is what makes this work: the same coordinate space the shader
 * parameters are expressed in.
 */
namespace Folio
{
	/** The parameters RmlUi hands to CompileShader, in the form the evaluator needs. */
	struct FGradient
	{
		enum class EType : std::uint8_t { Linear, Radial, Conic };

		EType Type = EType::Linear;
		bool bRepeating = false;

		/** Linear: the gradient line. Radial and conic: centre, radius or angle. */
		Rml::Vector2f P0 = Rml::Vector2f(0.0f, 0.0f);
		Rml::Vector2f P1 = Rml::Vector2f(0.0f, 0.0f);
		Rml::Vector2f Centre = Rml::Vector2f(0.0f, 0.0f);
		Rml::Vector2f Radius = Rml::Vector2f(1.0f, 1.0f);
		float Length = 1.0f;
		float Angle = 0.0f;

		/** Premultiplied, as RmlUi hands them over. */
		std::vector<Rml::ColourbPremultiplied> StopColours;
		std::vector<float> StopPositions;

		bool IsValid() const { return !StopColours.empty(); }
	};

	/** The byte order RasterizeGradient writes. */
	enum class EGradientPixels : std::uint8_t { Rgba, Bgra };

	/** Reads a gradient out of the dictionary RmlUi passes to CompileShader. */
	FOLIOCORE_API bool ParseGradient(const Rml::String& Name, const Rml::Dictionary& Parameters, FGradient& OutGradient);

	/**
	 * Evaluates the gradient over a box of the given size, its corner at BoxOrigin in the gradient's own
	 * space, into premultiplied pixels.
	 *
	 * The size is the resolution of the generated texture, not the element: a gradient is
	 * smooth, so a modest texture stretched over a large box is indistinguishable from one
	 * evaluated per pixel, and it keeps a full-screen background from allocating a
	 * full-screen texture.
	 */
	FOLIOCORE_API void RasterizeGradient(const FGradient& Gradient, Rml::Vector2f BoxOrigin, Rml::Vector2f BoxSize,
		int TextureWidth,
		int TextureHeight, EGradientPixels Order, std::vector<unsigned char>& OutPixels);
}
