#include "FolioSpeechBackends.h"

#include "FolioModule.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <atomic>

namespace
{
	/**
	 * The part of libspeechd's interface this uses, declared here so the library is a runtime
	 * dependency rather than a build one. Values and layouts are speech-dispatcher's own, from
	 * libspeechd.h, and have been stable since 0.7.
	 */
	namespace Spd
	{
		enum EConnectionMode { ModeThreaded = 1 };
		enum EPriority { PriorityText = 3 };
		enum ENotificationType { EventBegin = 0, EventEnd = 1, EventIndexMark = 2, EventCancel = 3 };
		enum ENotification { NotifyBegin = 1, NotifyEnd = 2, NotifyCancel = 8 };

		using FCallback = void (*)(size_t MessageId, size_t ClientId, int State);

		/** The leading, public members of SPDConnection. Only the callbacks are touched. */
		struct FConnectionHead
		{
			FCallback Begin;
			FCallback End;
			FCallback Cancel;
			FCallback Pause;
			FCallback Resume;
			void* IndexMark;
		};

		using FOpen = void* (*)(const char*, const char*, const char*, int);
		using FClose = void (*)(void*);
		using FSay = int (*)(void*, int, const char*);
		using FCancel = int (*)(void*);
		using FSetInt = int (*)(void*, int);
	}

	/**
	 * Notifications arrive on speech-dispatcher's own thread, and its callbacks carry no user pointer,
	 * so the one connection's progress lives here. Message ids only ever increase on a connection.
	 */
	std::atomic<int64> GLastFinishedMessage{ 0 };

	void OnMessageFinished(const size_t MessageId, size_t, int)
	{
		int64 Previous = GLastFinishedMessage.load();
		while (int64(MessageId) > Previous && !GLastFinishedMessage.compare_exchange_weak(Previous, int64(MessageId)))
		{
		}
	}

	/**
	 * speech-dispatcher, the speech service Linux screen readers use, opened with dlopen when the
	 * reader is turned on. A machine without it reports unavailable rather than failing to start.
	 */
	class FSpeechDispatcherBackend final : public Folio::ISpeechBackend
	{
	public:
		virtual ~FSpeechDispatcherBackend() override { FSpeechDispatcherBackend::Stop(); }

		virtual bool Start() override
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpeechDispatcherBackend::Start);

			if (Connection)
			{
				return true;
			}

			if (!Load())
			{
				UE_LOG(LogFolio, Warning,
					TEXT("speech-dispatcher (libspeechd.so.2) is not installed, so the screen reader cannot "
						"speak. A player running Orca is unaffected: that path reads the accessibility tree."));
				Unload();
				return false;
			}

			Connection = Open("folio", "main", nullptr, Spd::ModeThreaded);
			if (!Connection)
			{
				UE_LOG(LogFolio, Warning,
					TEXT("could not connect to speech-dispatcher, so the screen reader cannot speak"));
				Unload();
				return false;
			}

			// Without notifications nothing says when a line has finished, and IsSpeaking falls back to
			// false, which cuts a line off rather than holding the queue forever.
			GLastFinishedMessage = 0;
			Spd::FConnectionHead* Head = static_cast<Spd::FConnectionHead*>(Connection);
			Head->End = &OnMessageFinished;
			Head->Cancel = &OnMessageFinished;
			bNotified = SetNotificationOn(Connection, Spd::NotifyEnd | Spd::NotifyCancel) == 0;

			return true;
		}

		virtual void Stop() override
		{
			if (Connection)
			{
				Cancel(Connection);
				Close(Connection);
				Connection = nullptr;
			}

			CurrentMessage = 0;
			Unload();
		}

		virtual void Speak(const FString& Text) override
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpeechDispatcherBackend::Speak);

			if (!Connection)
			{
				return;
			}

			// Cancel first: Speak replaces whatever is in flight, and speech-dispatcher would otherwise
			// queue this line behind it.
			Cancel(Connection);
			const int MessageId = Say(Connection, Spd::PriorityText, TCHAR_TO_UTF8(*Text));
			CurrentMessage = MessageId > 0 ? MessageId : 0;
			SpokenAt = FPlatformTime::Seconds();
		}

		virtual void Silence() override
		{
			if (Connection)
			{
				Cancel(Connection);
			}
			CurrentMessage = 0;
		}

		virtual bool IsSpeaking() const override
		{
			if (!Connection || !bNotified || CurrentMessage == 0)
			{
				return false;
			}

			// A notification that never arrives would otherwise hold the queue for good.
			if (FPlatformTime::Seconds() - SpokenAt > MaxLineSeconds)
			{
				return false;
			}

			return GLastFinishedMessage.load() < CurrentMessage;
		}

		virtual void SetRate(const int32 Rate) override
		{
			if (Connection)
			{
				SetVoiceRate(Connection, Rate * 10);
			}
		}

		virtual void SetVolume(const int32 Volume) override
		{
			// speech-dispatcher's volume runs -100 to 100, with 0 as the voice's default.
			if (Connection)
			{
				SetVoiceVolume(Connection, Volume * 2 - 100);
			}
		}

	private:
		bool Load()
		{
			Library = FPlatformProcess::GetDllHandle(TEXT("libspeechd.so.2"));
			if (!Library)
			{
				return false;
			}

			const auto Find = [this](const TCHAR* Name) { return FPlatformProcess::GetDllExport(Library, Name); };
			Open = reinterpret_cast<Spd::FOpen>(Find(TEXT("spd_open")));
			Close = reinterpret_cast<Spd::FClose>(Find(TEXT("spd_close")));
			Say = reinterpret_cast<Spd::FSay>(Find(TEXT("spd_say")));
			Cancel = reinterpret_cast<Spd::FCancel>(Find(TEXT("spd_cancel")));
			SetVoiceRate = reinterpret_cast<Spd::FSetInt>(Find(TEXT("spd_set_voice_rate")));
			SetVoiceVolume = reinterpret_cast<Spd::FSetInt>(Find(TEXT("spd_set_volume")));
			SetNotificationOn = reinterpret_cast<Spd::FSetInt>(Find(TEXT("spd_set_notification_on")));

			return Open && Close && Say && Cancel && SetVoiceRate && SetVoiceVolume && SetNotificationOn;
		}

		void Unload()
		{
			if (Library)
			{
				FPlatformProcess::FreeDllHandle(Library);
				Library = nullptr;
			}
		}

		/** Longer than any line a menu produces, and short enough that a lost notification is survivable. */
		static constexpr double MaxLineSeconds = 30.0;

		void* Library = nullptr;
		void* Connection = nullptr;
		bool bNotified = false;
		int64 CurrentMessage = 0;
		double SpokenAt = 0.0;

		Spd::FOpen Open = nullptr;
		Spd::FClose Close = nullptr;
		Spd::FSay Say = nullptr;
		Spd::FCancel Cancel = nullptr;
		Spd::FSetInt SetVoiceRate = nullptr;
		Spd::FSetInt SetVoiceVolume = nullptr;
		Spd::FSetInt SetNotificationOn = nullptr;
	};
}

TUniquePtr<Folio::ISpeechBackend> Folio::MakeSpeechDispatcherBackend()
{
	return MakeUnique<FSpeechDispatcherBackend>();
}
