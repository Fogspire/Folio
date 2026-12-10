#pragma once

#include "CoreMinimal.h"

/** Helpers FolioBenchModule.cpp defines and the stress tests share. */
namespace FolioBench
{
	/** Where generated documents are written: outside the repo, and loadable by their absolute path. */
	FString GeneratedDir();

	/** A table of Rows rows of seven elements each, in a scrolling panel or, flat, in the body's flow. */
	FString WriteLarge(int32 Rows, bool bFlat);

	double Median(TArray<double> Values);
}
