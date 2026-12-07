#include "FolioInvalidation.h"

#include "FolioThreading.h"
#include "HAL/IConsoleManager.h"

#include <RmlUi/Core/Core.h>

namespace Folio
{
	namespace
	{
		TAutoConsoleVariable<bool> CVarInvalidation(
			TEXT("folio.Invalidation"),
			true,
			TEXT("Skip updating and rendering a document that has not changed. Off makes every open "
				"document run every frame, which is the first thing to try if one appears frozen."),
			ECVF_Default);

		TAutoConsoleVariable<bool> CVarTrace(
			TEXT("folio.Invalidation.Trace"),
			false,
			TEXT("Log every document update and how long RmlUi wants until the next one. A static "
				"document should say 'never, until input'; anything animating should say 0."),
			ECVF_Default);

		TAutoConsoleVariable<bool> CVarLayoutCache(
			TEXT("folio.Layout.Cache"),
			true,
			TEXT("Lay out only the parts of a document that changed. Off lays out the whole document on "
				"every change, which is what to compare against if something is placed wrongly."),
			ECVF_Default);

		TAutoConsoleVariable<bool> CVarLayoutCacheVerify(
			TEXT("folio.Layout.CacheVerify"),
			false,
			TEXT("Lay out every pass a second time without the layout cache, and log as an error any "
				"element that lands differently. Doubles the cost of layout."),
			ECVF_Default);

		FAutoConsoleVariableSink LayoutCacheSink(FConsoleCommandDelegate::CreateLambda([]
		{
			static bool bAppliedCache = true;
			static bool bAppliedVerify = false;
			const bool bCache = CVarLayoutCache.GetValueOnGameThread();
			const bool bVerify = CVarLayoutCacheVerify.GetValueOnGameThread();
			if (bCache == bAppliedCache && bVerify == bAppliedVerify)
			{
				return;
			}

			// A worker update may be laying a document out right now.
			FOLIO_RML_SCOPE();
			Rml::SetLayoutCacheEnabled(bCache);
			Rml::SetLayoutCacheVerify(bVerify);
			bAppliedCache = bCache;
			bAppliedVerify = bVerify;
		}));
	}

	bool InvalidationEnabled()
	{
		return CVarInvalidation.GetValueOnAnyThread();
	}

	bool InvalidationTracing()
	{
		return CVarTrace.GetValueOnAnyThread();
	}
}
