#pragma once

#include "CoreMinimal.h"
#include "GlobalShader.h"
#include "RenderGraphFwd.h"
#include "ShaderParameterStruct.h"

class FRHICommandListImmediate;
class FRHITexture;
class UTextureRenderTarget2D;

/**
 * The blur behind box-shadow and filter: blur().
 *
 * Separable, so a wide radius costs two passes of 2N+1 taps rather than one of (2N+1)^2.
 * That matters because a box-shadow blur radius is routinely 20-40dp.
 */
class FFolioBlurPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FFolioBlurPS);
	SHADER_USE_PARAMETER_STRUCT(FFolioBlurPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SourceTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, SourceSampler)
		SHADER_PARAMETER(FVector4f, BlurParameters)
		SHADER_PARAMETER(FVector2f, InvSize)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::ES3_1);
	}
};

namespace Folio
{
	/**
	 * Blurs a render target in place, through a scratch target of the same size.
	 *
	 * Sigma is in pixels. Enqueues its own render commands, so it is safe to call from the
	 * game thread during a paint pass: the work lands ahead of Slate's own rendering for the
	 * same frame, which is what keeps the result available to the geometry that samples it.
	 *
	 * Step is how many pixels one tap advances, for a target rendered denser than the document that
	 * asked for the blur. The kernel is capped at a tap count, so a supersampled target given the same
	 * blur in its own pixels would run out of taps at half the distance and end in a visible edge;
	 * stepping keeps the kernel covering the same distance in the document either way.
	 */
	void BlurRenderTarget(UTextureRenderTarget2D* Target, float Sigma, float Step = 1.0f);

	/**
	 * The same blur recorded into a graph the caller is building, in place on Texture.
	 *
	 * Extent is how many sigmas the kernel reaches. Two is invisible under a shadow; a glow, blended in linear
	 * light and multiplied by its strength, shows the edge anything short of four leaves.
	 */
	void AddBlurPasses(FRDGBuilder& GraphBuilder, FRDGTextureRef Texture, float Sigma, float Step = 1.0f,
		float Extent = 2.0f);
}
