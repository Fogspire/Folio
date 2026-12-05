#pragma once

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

class SFolioCanvas;

/**
 * Draws another canvas's document, in a second Slate tree.
 *
 * For a loading screen. A map load blocks the game thread, and the movie player keeps a window drawing
 * from its own thread meanwhile, but only with a widget that is not already in the game's viewport.
 * This is that widget: it ticks and paints the source canvas through its own geometry, so the document,
 * its animations and their clock carry on without a jump when the game thread takes it back.
 *
 * Safe off the game thread. It holds off garbage collection and takes Folio::RmlLock for each tick and
 * paint, and the canvas leaves focus, data models, accessibility and supersampling to the game thread.
 * Keep the source out of anything the game thread paints while the mirror is up.
 */
class FOLIO_API SFolioMirror : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SFolioMirror)
		: _TickDataModels(false)
	{}
		/** The canvas whose document this draws. Held for as long as the mirror is alive. */
		SLATE_ARGUMENT(TSharedPtr<SFolioCanvas>, Source)

		/**
		 * Polls the document's bound models off the game thread as well. Only for models nothing on the game
		 * thread writes while the mirror is up, such as one OnTick fills.
		 */
		SLATE_ARGUMENT(bool, TickDataModels)

		/**
		 * Called before each tick, on the thread the mirror is drawn on, with garbage collection held off and
		 * Folio::RmlLock taken. Where a model is filled from something the game thread is not needed for.
		 */
		SLATE_EVENT(FSimpleDelegate, OnTick)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual void Tick(const FGeometry& AllottedGeometry, double InCurrentTime, float InDeltaTime) override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& CullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

private:
	TSharedPtr<SFolioCanvas> Source;
	FSimpleDelegate OnTick;
	bool bTickDataModels = false;
};
