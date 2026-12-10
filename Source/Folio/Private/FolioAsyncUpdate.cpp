#include "FolioAsyncUpdate.h"

#include "FolioDocumentHost.h"
#include "FolioSettings.h"
#include "FolioThreading.h"

#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Engine/World.h"
#include "Tasks/Task.h"
#include "UObject/GarbageCollection.h"

namespace Folio::Async
{
	namespace
	{
		TAutoConsoleVariable<int32> CVarOffGameThread(
			TEXT("folio.UpdateOffGameThread"),
			-1,
			TEXT("Update documents drawn on Slate on a worker thread, a frame behind. 1 all of them, 0 none, "
				"-1 what each document and the project setting (Project Settings > Plugins > Folio) say."),
			ECVF_Default);

		UE::Tasks::FTask Running;

		/** Whether Kick ran since Slate last ticked. Game thread. */
		bool bKicked = false;

		/** Whether any document asked for a worker update since the last Kick. Game thread. */
		bool bRequested = false;

		FCriticalSection DeferredLock;
		TArray<TFunction<void()>> Deferred;

		FDelegateHandle PreTickHandle;
		FDelegateHandle WorldTickHandle;

		void UpdateRequested()
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Folio_AsyncUpdate);

			// GC first, then the lock, the order SFolioMirror takes them in. A custom element may reach a
			// texture during layout, and a collection on the game thread would race it.
			TOptional<FGCScopeGuard> GC;
			if (!IsInGameThread())
			{
				GC.Emplace();
			}

			FOLIO_RML_SCOPE();

			for (FFolioDocumentHost* Host : FFolioDocumentHost::GetLiveHosts())
			{
				Host->RunRequestedUpdate();
			}
		}

		void RunDeferred()
		{
			TArray<TFunction<void()>> Calls;
			{
				FScopeLock Lock(&DeferredLock);
				Calls = MoveTemp(Deferred);
			}

			for (TFunction<void()>& Call : Calls)
			{
				Call();
			}
		}

		void OnSlatePreTick(float)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Folio_AsyncFinish);

			Wait();

			// No world ticked this frame, so the requests are run here instead of being left to pile up.
			// After a kick, any request left is a world document's from after it, for the next one.
			if (!bKicked && bRequested)
			{
				UpdateRequested();
				bRequested = false;
			}
			bKicked = false;

			RunDeferred();
			OnFinished().Broadcast();
		}
	}

	bool UsesWorker(const EFolioUpdateThread Choice)
	{
		const int32 Value = CVarOffGameThread.GetValueOnGameThread();
		if (Value >= 0)
		{
			return Value > 0;
		}

		switch (Choice)
		{
		case EFolioUpdateThread::GameThread:
			return false;
		case EFolioUpdateThread::Worker:
			return true;
		default:
			return GetDefault<UFolioSettings>()->bUpdateOffGameThread;
		}
	}

	void NoteRequest()
	{
		bRequested = true;
	}

	void Startup()
	{
		if (FSlateApplication::IsInitialized() && !PreTickHandle.IsValid())
		{
			PreTickHandle = FSlateApplication::Get().OnPreTick().AddStatic(&OnSlatePreTick);
		}

		// Input pre-processors only tick where there is a cursor, so on a pad-only platform, or a window
		// rendering offscreen, the kick waited for Slate's tick and the update ran on the game thread after
		// all. The world's tick is the start of the work the update is meant to run beside.
		if (!WorldTickHandle.IsValid())
		{
			WorldTickHandle = FWorldDelegates::OnWorldTickStart.AddLambda([](UWorld*, ELevelTick, float) { Kick(); });
		}
	}

	void Shutdown()
	{
		Wait();
		RunDeferred();

		if (PreTickHandle.IsValid() && FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().OnPreTick().Remove(PreTickHandle);
		}
		PreTickHandle.Reset();

		FWorldDelegates::OnWorldTickStart.Remove(WorldTickHandle);
		WorldTickHandle.Reset();
	}

	void Kick()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Folio_AsyncKick);

		check(IsInGameThread());

		if (!PreTickHandle.IsValid())
		{
			return;
		}

		bKicked = true;
		if (!bRequested)
		{
			return;
		}

		Wait();
		bRequested = false;
		Running = UE::Tasks::Launch(TEXT("Folio.Update"), [] { UpdateRequested(); });
	}

	void Wait()
	{
		if (Running.IsValid())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Folio_AsyncWait);
			Running.Wait();
			Running = UE::Tasks::FTask();
		}
	}

	FSimpleMulticastDelegate& OnFinished()
	{
		static FSimpleMulticastDelegate Delegate;
		return Delegate;
	}

	void RunOnGameThread(TFunction<void()> Fn)
	{
		if (IsInGameThread())
		{
			Fn();
			return;
		}

		FScopeLock Lock(&DeferredLock);
		Deferred.Add(MoveTemp(Fn));
	}
}
