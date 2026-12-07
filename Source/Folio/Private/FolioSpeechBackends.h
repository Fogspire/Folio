#pragma once

#include "FolioSpeech.h"

/** The speech back ends compiled only on their own platform, each in its platform folder. */
namespace Folio
{
#if PLATFORM_MAC
	/** AVSpeechSynthesizer, in Mac/FolioSpeechMac.mm. */
	TUniquePtr<ISpeechBackend> MakeAVSpeechBackend();
#endif

#if PLATFORM_LINUX
	/** speech-dispatcher, loaded at runtime, in Linux/FolioSpeechLinux.cpp. */
	TUniquePtr<ISpeechBackend> MakeSpeechDispatcherBackend();
#endif
}
