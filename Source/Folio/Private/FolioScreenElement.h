#pragma once

#include "CoreMinimal.h"
#include "FolioDrawList.h"
#include "Rendering/RenderingCommon.h"

namespace Folio
{
	using FScreenDrawsPtr = TSharedPtr<TArray<FFolioDraw>, ESPMode::ThreadSafe>;

	/**
	 * Recorded documents drawn into Slate's output on the render thread, as one Slate element. Positions are
	 * placed by Scale and Offset in window pixels; documents drawn in window space pass a scale of one.
	 */
	class FScreenElement : public ICustomSlateElement
	{
	public:
		FScreenElement(TArray<FScreenDrawsPtr>&& InLists, FVector2f InScale, FVector2f InOffset, const FSlateRect& InClip);

		virtual void Draw_RenderThread(FRDGBuilder& GraphBuilder, const FDrawPassInputs& Inputs) override;

		/** Hands the draws nothing else holds to the recycling pool. Game thread, once the render thread is done. */
		void ReleaseDraws();

	private:
		TArray<FScreenDrawsPtr> Lists;
		TArray<const FFolioDraw*> Draws;
		FVector2f Scale;
		FVector2f Offset;
		FSlateRect Clip;
		bool bNeedsStencil = false;
	};

	/**
	 * Slate keeps only a weak pointer to a custom element, and the render thread draws up to a frame behind. So an
	 * element is kept here, on the game thread, for a few frames after its last use: its draws hold texture
	 * references that have to be released on the game thread, and whoever made it may be gone by then.
	 */
	void HoldScreenElement(const TSharedPtr<FScreenElement, ESPMode::ThreadSafe>& Element);

	/** Draws from a released recording, for FFolioDrawList::Recycle. Empty when there are none. */
	TArray<FFolioDraw> TakeRecycledDraws();

	/** folio.Paint.SingleElement, unless the output is HDR, which the replay does not encode for. */
	bool IsSingleElementEnabled();

	/** Places a document's recorded draws in window space and fades them, for documents that share one element. */
	void PlaceDraws(TArray<FFolioDraw>& Draws, FVector2f Scale, FVector2f Offset, float Opacity);
}
