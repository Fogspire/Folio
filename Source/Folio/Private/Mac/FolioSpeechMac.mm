#include "FolioSpeechBackends.h"

#include "FolioModule.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

#import <AVFoundation/AVFoundation.h>

namespace
{
	/**
	 * AVSpeechSynthesizer, the system voice VoiceOver's spoken content setting uses. Part of macOS, so
	 * there is nothing to install. The module is built without ARC, so the synthesizer is retained by
	 * hand.
	 */
	class FAVSpeechBackend final : public Folio::ISpeechBackend
	{
	public:
		virtual ~FAVSpeechBackend() override { FAVSpeechBackend::Stop(); }

		virtual bool Start() override
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(AVSpeechBackend::Start);

			if (Synthesizer)
			{
				return true;
			}

			Synthesizer = [[AVSpeechSynthesizer alloc] init];
			if (!Synthesizer)
			{
				UE_LOG(LogFolio, Warning, TEXT("AVSpeechSynthesizer could not be created, so the screen reader "
					"cannot speak. A player running VoiceOver is unaffected: that path reads the accessibility tree."));
				return false;
			}

			return true;
		}

		virtual void Stop() override
		{
			if (Synthesizer)
			{
				[Synthesizer stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];
				[Synthesizer release];
				Synthesizer = nil;
			}
		}

		virtual void Speak(const FString& Text) override
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(AVSpeechBackend::Speak);

			if (!Synthesizer)
			{
				return;
			}

			@autoreleasepool
			{
				// The synthesizer queues utterances itself, and Speak must replace whatever is in flight.
				[Synthesizer stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];

				AVSpeechUtterance* Utterance = [AVSpeechUtterance speechUtteranceWithString:Text.GetNSString()];
				Utterance.rate = MapRate(Rate);
				Utterance.volume = float(Volume) / 100.0f;
				[Synthesizer speakUtterance:Utterance];
			}
		}

		virtual void Silence() override
		{
			if (Synthesizer)
			{
				[Synthesizer stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];
			}
		}

		virtual bool IsSpeaking() const override
		{
			return Synthesizer && [Synthesizer isSpeaking];
		}

		// An utterance carries its own rate and volume, so these apply from the next line.
		virtual void SetRate(const int32 InRate) override { Rate = InRate; }
		virtual void SetVolume(const int32 InVolume) override { Volume = InVolume; }

	private:
		/** -10 to 10 onto the synthesizer's range, with 0 at its default rate. */
		static float MapRate(const int32 Value)
		{
			const float Default = AVSpeechUtteranceDefaultSpeechRate;
			const float Step = float(Value) / 10.0f;
			return Step < 0.0f
				? Default + Step * (Default - AVSpeechUtteranceMinimumSpeechRate)
				: Default + Step * (AVSpeechUtteranceMaximumSpeechRate - Default);
		}

		AVSpeechSynthesizer* Synthesizer = nil;
		int32 Rate = 0;
		int32 Volume = 100;
	};
}

TUniquePtr<Folio::ISpeechBackend> Folio::MakeAVSpeechBackend()
{
	return MakeUnique<FAVSpeechBackend>();
}
