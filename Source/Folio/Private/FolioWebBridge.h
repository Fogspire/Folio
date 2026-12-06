#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "FolioWebBridge.generated.h"

class FFolioWebElement;

/**
 * What a page's script calls back into, bound as `window.ue.folioweb`.
 *
 * Chromium tells the host nothing about what was right-clicked, so a small script on each page reports
 * the link, image, selection and whether the target is editable, and the element draws its own menu.
 */
UCLASS(Transient)
class UFolioWebBridge : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION()
	void ContextMenu(const FString& Link, const FString& Image, const FString& Selection, bool bEditable);

	FFolioWebElement* Owner = nullptr;
};
