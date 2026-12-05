#include "FolioThreading.h"

FCriticalSection& Folio::RmlLock()
{
	static FCriticalSection Lock;
	return Lock;
}
