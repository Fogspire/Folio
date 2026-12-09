#pragma once

#include "FolioCore/FolioDecorators.h"
#include "FolioCore/FolioFilters.h"
#include "FolioCore/FolioFlipbook.h"
#include "FolioCore/FolioFontEffects.h"
#include "FolioCore/FolioLineGraph.h"
#include "FolioCore/FolioPath.h"
#include "FolioCore/FolioRuby.h"
#include "FolioCore/FolioScale.h"
#include "FolioCore/FolioTextElement.h"

namespace Folio
{
	/**
	 * Installs every decorator, filter, font effect and element the core provides into RmlUi's
	 * factory. Call it after Rml::Initialise, since registering over a name replaces an instancer the
	 * factory only creates during it.
	 *
	 * Header-only on purpose: it reaches RmlUi's registries, so it has to be compiled into the module
	 * that called Rml::Initialise (see docs/internals.md).
	 */
	inline void RegisterCore()
	{
		RegisterFolioFontEffects();
		RegisterFolioFilters();
		RegisterFolioDecorators();
		RegisterFolioLineGraph();
		RegisterFolioPath();
		RegisterFolioScale();
		RegisterFolioFlipbook();
		Text::RegisterFolioText();
		Ruby::RegisterFolioRuby();
	}

	/** Frees the instancers. After Rml::Shutdown, because RmlUi holds raw pointers to them. */
	inline void ReleaseCore()
	{
		Text::ReleaseFolioText();
		ReleaseFolioFontEffects();
		ReleaseFolioDecorators();
		ReleaseFolioLineGraph();
		ReleaseFolioPath();
		ReleaseFolioScale();
		ReleaseFolioFlipbook();
		ReleaseFolioFilters();
	}
}
