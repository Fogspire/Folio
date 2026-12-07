#include "Modules/ModuleManager.h"

#include "BenchModels.h"
#include "BenchScreens.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "FolioDocumentHost.h"
#include "FolioMarkerDocument.h"
#include "FolioModule.h"
#include "FolioThreading.h"
#include "FolioWidget.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogFolioBench, Log, All);

namespace FolioBench
{
	/** Everything a case puts up, so the next case starts from an empty screen. */
	struct FScene
	{
		TStrongObjectPtr<UUserWidget> Screen;
		TStrongObjectPtr<UBenchPartyModel> Party;
		UBenchUmgParty* UmgParty = nullptr;
		/** folio_party_direct: the widget whose bar transforms are set from C++, and the ids to set them by. */
		UFolioWidget* DirectParty = nullptr;
		TArray<FString> DirectIds;
		TArray<TWeakObjectPtr<AActor>> Markers;
		TArray<TStrongObjectPtr<UBenchNameplateModel>> Nameplates;
		bool bBusyMarkers = false;
		bool bGlobalInvalidation = false;
		bool bReducedMotion = false;
		bool bSingleElement = false;
	};

	FScene Scene;
	double Clock = 0.0;

	UWorld* GameWorld()
	{
		return GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
	}

	void SetCVar(const TCHAR* Name, const int32 Value)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			Variable->Set(Value, ECVF_SetByConsole);
		}
	}

	void Clear()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::Clear);

		if (Scene.Screen.IsValid())
		{
			Scene.Screen->RemoveFromParent();
		}
		for (const TWeakObjectPtr<AActor>& Actor : Scene.Markers)
		{
			if (Actor.IsValid())
			{
				Actor->Destroy();
			}
		}
		if (Scene.bGlobalInvalidation)
		{
			SetCVar(TEXT("Slate.EnableGlobalInvalidation"), 0);
		}
		if (Scene.bReducedMotion)
		{
			FFolioDocumentHost::SetTheme(TEXT("reduced-motion"), false);
		}
		if (Scene.bSingleElement)
		{
			SetCVar(TEXT("folio.Paint.SingleElement"), 1);
		}
		Scene = FScene();
	}

	template <typename T>
	T* AddScreen()
	{
		T* Widget = CreateWidget<T>(GameWorld(), T::StaticClass());
		Scene.Screen = TStrongObjectPtr<UUserWidget>(Widget);
		return Widget;
	}

	UBenchPartyModel* MakeParty()
	{
		UBenchPartyModel* Model = NewObject<UBenchPartyModel>();
		Model->Populate(20);
		Scene.Party = TStrongObjectPtr<UBenchPartyModel>(Model);
		return Model;
	}

	/** Nameplates on a grid filling the view, so every one is on screen. */
	void AddMarkers(const int32 Count, const bool bBusy, const bool bWorker)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::AddMarkers);

		UWorld* World = GameWorld();
		APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
		if (!Player || !Player->PlayerCameraManager)
		{
			UE_LOG(LogFolioBench, Error, TEXT("markers need a player camera"));
			return;
		}

		const FVector Eye = Player->PlayerCameraManager->GetCameraLocation();
		const FRotator View = Player->PlayerCameraManager->GetCameraRotation();
		const FVector Forward = View.Vector();
		const FVector Right = FRotationMatrix(View).GetUnitAxis(EAxis::Y);
		const FVector Up = FRotationMatrix(View).GetUnitAxis(EAxis::Z);

		const int32 Columns = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(Count * 16.0f / 9.0f)));
		const int32 Rows = FMath::DivideAndRoundUp(Count, Columns);
		Scene.bBusyMarkers = bBusy;

		for (int32 Index = 0; Index < Count; ++Index)
		{
			const float U = Columns == 1 ? 0.0f : float(Index % Columns) / float(Columns - 1) * 2.0f - 1.0f;
			const float V = Rows == 1 ? 0.0f : float(Index / Columns) / float(Rows - 1) * 2.0f - 1.0f;
			const FVector Location = Eye + Forward * 2000.0f + Right * U * 1650.0f - Up * V * 800.0f;

			AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(Location));
			UFolioMarkerDocument* Marker = NewObject<UFolioMarkerDocument>(Actor);
			Marker->DocumentPath = FFolioDocumentPath(TEXT("/folio/recipes/nameplate.rml"));
			Marker->Size = FVector2D(256, 96);
			Marker->UpdateThread = bWorker ? EFolioUpdateThread::Worker : EFolioUpdateThread::GameThread;

			UBenchNameplateModel* Model = NewObject<UBenchNameplateModel>();
			Model->Name = FString::Printf(TEXT("Sentry %d"), Index + 1);
			Model->Health = 62.0f;
			Scene.Nameplates.Emplace(Model);
			Marker->BindViewModel(TEXT("nameplate"), Model, /*bPollEveryFrame*/ true);

			Actor->SetRootComponent(Marker);
			Marker->RegisterComponent();
			Actor->SetActorLocation(Location);
			Scene.Markers.Add(Actor);
		}
	}

	/** Puts up one case. False for a name it does not know. */
	bool Setup(const FString& Case)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::Setup);

		Clear();

		if (Case.StartsWith(TEXT("empty")))
		{
			return true;
		}

		const bool bGlobalInvalidation = Case.EndsWith(TEXT("_gi"));
		if (bGlobalInvalidation)
		{
			SetCVar(TEXT("Slate.EnableGlobalInvalidation"), 1);
			Scene.bGlobalInvalidation = true;
		}

		// folio.Paint.SingleElement is on by default; _perdraw measures the per-draw Slate path instead.
		if (Case.Contains(TEXT("_perdraw")))
		{
			SetCVar(TEXT("folio.Paint.SingleElement"), 0);
			Scene.bSingleElement = true;
		}

		// The recipe's own reduced-motion rules, which drop its transitions, so its bars snap as UMG's do.
		if (Case.Contains(TEXT("_still")))
		{
			FFolioDocumentHost::SetTheme(TEXT("reduced-motion"), true);
			Scene.bReducedMotion = true;
		}

		if (Case.StartsWith(TEXT("folio_pause")))
		{
			AddScreen<UBenchFolioScreen>()->Setup(TEXT("/folio/recipes/pause.rml"), FString(), nullptr,
				/*bInteractive*/ true, EFolioUpdateThread::GameThread);
		}
		else if (Case.StartsWith(TEXT("umg_pause")))
		{
			AddScreen<UBenchUmgPause>();
		}
		else if (Case.StartsWith(TEXT("folio_party_direct")))
		{
			UBenchFolioScreen* Screen = AddScreen<UBenchFolioScreen>();
			Screen->Setup(TEXT("UI/bench/party_frames_direct.rml"), TEXT("party_frames"), MakeParty(), /*bInteractive*/ false,
				EFolioUpdateThread::GameThread);
			Scene.DirectParty = Screen->GetDocument();
			for (int32 Index = 0; Index < Scene.Party->Members.Num(); ++Index)
			{
				Scene.DirectIds.Add(FString::Printf(TEXT("hfill-%d"), Index));
				Scene.DirectIds.Add(FString::Printf(TEXT("heal-%d"), Index));
				Scene.DirectIds.Add(FString::Printf(TEXT("rfill-%d"), Index));
			}
		}
		else if (Case.StartsWith(TEXT("folio_party")))
		{
			const EFolioUpdateThread Thread = Case.Contains(TEXT("_worker")) ? EFolioUpdateThread::Worker : EFolioUpdateThread::GameThread;
			AddScreen<UBenchFolioScreen>()->Setup(TEXT("/folio/recipes/party_frames.rml"), TEXT("party_frames"),
				MakeParty(), /*bInteractive*/ false, Thread);
		}
		else if (Case.StartsWith(TEXT("umg_party")))
		{
			UBenchUmgParty* Widget = AddScreen<UBenchUmgParty>();
			Widget->Setup(MakeParty(), Case.Contains(TEXT("_tween")));
			Scene.UmgParty = Widget;
		}
		else if (Case.StartsWith(TEXT("markers_")))
		{
			// markers_idle_10, markers_busy_50, markers_busy_100_worker
			TArray<FString> Parts;
			Case.ParseIntoArray(Parts, TEXT("_"));
			if (Parts.Num() < 3)
			{
				return false;
			}
			AddMarkers(FCString::Atoi(*Parts[2]), Parts[1] == TEXT("busy"), Case.EndsWith(TEXT("_worker")));
			return true;
		}
		else if (Case.StartsWith(TEXT("shot_")))
		{
			// shot_speedometer shows that recipe with its mock data, for screenshots.
			AddScreen<UBenchFolioScreen>()->Setup(FString::Printf(TEXT("UI/recipes/%s.rml"), *Case.Mid(5)),
				FString(), nullptr, /*bInteractive*/ false, EFolioUpdateThread::GameThread);
		}
		else
		{
			return false;
		}

		Scene.Screen->AddToViewport();
		return true;
	}

	/** The per-frame data feed. Runs before Slate and the world tick, for both twins alike. */
	bool Feed(const float DeltaSeconds)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::Feed);

		Clock += DeltaSeconds;
		if (Scene.Party.IsValid())
		{
			Scene.Party->Advance(Clock);
			if (Scene.UmgParty)
			{
				Scene.UmgParty->Apply(DeltaSeconds);
			}
			if (Scene.DirectParty)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::DirectParty);
				const TArray<FBenchPartyMember>& Members = Scene.Party->Members;
				for (int32 Index = 0; Index < Members.Num(); ++Index)
				{
					const FBenchPartyMember& Member = Members[Index];
					const bool bAlive = Member.State == TEXT("alive");
					Scene.DirectParty->SetElementTransform(Scene.DirectIds[Index * 3], FVector2D::ZeroVector,
						FVector2D(Member.Health, 1.0));
					if (bAlive)
					{
						Scene.DirectParty->SetElementTransform(Scene.DirectIds[Index * 3 + 1], FVector2D(Member.Health * 100.0, 0.0),
							FVector2D(Member.Incoming, 1.0), /*bTranslationInPercent*/ true);
					}
					Scene.DirectParty->SetElementTransform(Scene.DirectIds[Index * 3 + 2], FVector2D::ZeroVector,
						FVector2D(bAlive ? Member.Resource : 0.0f, 1.0));
				}
			}
		}
		if (Scene.bBusyMarkers)
		{
			for (int32 Index = 0; Index < Scene.Nameplates.Num(); ++Index)
			{
				Scene.Nameplates[Index]->Health = float(60.0 + 30.0 * FMath::Sin(Clock * 1.3 + Index * 0.7));
			}
		}
		return true;
	}

	// --- Timed runs --------------------------------------------------------------------------------

	enum class EPhase { Setup, Settle, Measure, Shoot, Done };

	struct FRun
	{
		FString OutDir;
		TArray<FString> Cases;
		int32 Index = 0;
		EPhase Phase = EPhase::Setup;
		double PhaseStart = 0.0;
		double Settle = 4.0;
		double Measure = 20.0;
		bool bQuit = true;
	};

	TUniquePtr<FRun> Run;

	bool IsIdleCase(const FString& Case)
	{
		return Case.Contains(TEXT("pause")) || Case.Contains(TEXT("_idle_"));
	}

	void BeginMeasure(const FString& Case)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::BeginMeasure);

		if (IsIdleCase(Case))
		{
			SetCVar(TEXT("folio.Invalidation.Trace"), 1);
		}
		UE_LOG(LogFolioBench, Display, TEXT("FOLIOBENCH begin %s"), *Case);
		FTraceAuxiliary::Start(FTraceAuxiliary::EConnectionType::File, *(Run->OutDir / Case + TEXT(".utrace")),
			TEXT("default,folio"));
		// Starting a trace also sends the tail of what came before it; analysis reads only this region.
		TRACE_BEGIN_REGION(TEXT("FolioBenchMeasure"));
#if CSV_PROFILER
		FCsvProfiler::Get()->BeginCapture(-1, Run->OutDir, Case + TEXT(".csv"));
#endif
	}

	void EndMeasure(const FString& Case)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::EndMeasure);

#if CSV_PROFILER
		FCsvProfiler::Get()->EndCapture();
#endif
		TRACE_END_REGION(TEXT("FolioBenchMeasure"));
		FTraceAuxiliary::Stop();
		UE_LOG(LogFolioBench, Display, TEXT("FOLIOBENCH end %s"), *Case);
		SetCVar(TEXT("folio.Invalidation.Trace"), 0);
	}

	bool StepRun(float)
	{
		if (!Run.IsValid())
		{
			return true;
		}

		const double Now = FPlatformTime::Seconds();
		const double Elapsed = Now - Run->PhaseStart;
		const FString Case = Run->Index < Run->Cases.Num() ? Run->Cases[Run->Index] : FString();

		switch (Run->Phase)
		{
		case EPhase::Setup:
			if (Case.IsEmpty())
			{
				Run->Phase = EPhase::Done;
				break;
			}
			if (!Setup(Case))
			{
				UE_LOG(LogFolioBench, Error, TEXT("unknown case '%s'"), *Case);
				++Run->Index;
				break;
			}
			Run->Phase = EPhase::Settle;
			Run->PhaseStart = Now;
			break;

		case EPhase::Settle:
			if (Elapsed >= Run->Settle)
			{
				BeginMeasure(Case);
				Run->Phase = EPhase::Measure;
				Run->PhaseStart = Now;
			}
			break;

		case EPhase::Measure:
			if (Elapsed >= Run->Measure)
			{
				EndMeasure(Case);
				FScreenshotRequest::RequestScreenshot(Run->OutDir / Case + TEXT(".png"), /*bShowUI*/ true,
					/*bAddUniqueSuffix*/ false);
				Run->Phase = EPhase::Shoot;
				Run->PhaseStart = Now;
			}
			break;

		case EPhase::Shoot:
			if (Elapsed >= 1.0)
			{
				Clear();
				++Run->Index;
				Run->Phase = EPhase::Setup;
				Run->PhaseStart = Now;
			}
			break;

		case EPhase::Done:
			UE_LOG(LogFolioBench, Display, TEXT("FOLIOBENCH done"));
			if (Run->bQuit)
			{
				FPlatformMisc::RequestExit(false, TEXT("FolioBench"));
			}
			Run.Reset();
			break;
		}
		return true;
	}

	/** bench.Run <label> <case,case,...> [measure seconds] [settle seconds] [stay] */
	void StartRun(const TArray<FString>& Args)
	{
		if (Args.Num() < 2)
		{
			UE_LOG(LogFolioBench, Error, TEXT("bench.Run <label> <case,case,...> [measure] [settle] [stay]"));
			return;
		}

		Run = MakeUnique<FRun>();
		Run->OutDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Bench") / Args[0]);
		IFileManager::Get().MakeDirectory(*Run->OutDir, true);
		Args[1].ParseIntoArray(Run->Cases, TEXT(","));
		Run->Measure = Args.Num() > 2 ? FCString::Atod(*Args[2]) : 20.0;
		Run->Settle = Args.Num() > 3 ? FCString::Atod(*Args[3]) : 4.0;
		Run->bQuit = !(Args.Num() > 4 && Args[4] == TEXT("stay"));
		Run->PhaseStart = FPlatformTime::Seconds();

		// The CSV profiler's frame counter is drawn over the screen otherwise, in the screenshots too.
		GEngine->Exec(GameWorld(), TEXT("DisableAllScreenMessages"));
		UE_LOG(LogFolioBench, Display, TEXT("FOLIOBENCH run %s: %d case(s) into %s"), *Args[0], Run->Cases.Num(), *Run->OutDir);
	}

	// --- Load and memory ---------------------------------------------------------------------------

	TArray<FString> Recipes()
	{
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(FFolioModule::Get().GetPluginRoot() / TEXT("rcss/recipes/*.rml")), true, false);
		Files.Sort();
		return Files;
	}

	/**
	 * Through the host's UI/recipes link rather than /folio/recipes/: mock data is only mounted for a
	 * document under the content root, and without it every binding stays unresolved.
	 */
	FString RecipePath(const FString& File)
	{
		return TEXT("UI/recipes/") + File;
	}

	double Median(TArray<double> Values)
	{
		if (Values.IsEmpty())
		{
			return 0.0;
		}
		Values.Sort();
		const int32 Mid = Values.Num() / 2;
		return Values.Num() % 2 ? Values[Mid] : 0.5 * (Values[Mid - 1] + Values[Mid]);
	}

	/** Create, load and lay out one document: what a screen costs from the load call to its first layout. */
	void LoadOnce(const FString& Path, double& OutLoadMs, double& OutLayoutMs, bool& bOutLaidOut)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::LoadOnce);

		FOLIO_RML_SCOPE();
		FFolioDocumentHost Host;
		const double Start = FPlatformTime::Seconds();
		Host.Create(TEXT("bench"), FIntPoint(1920, 1080));
		Host.LoadDocument(Path);
		const double Loaded = FPlatformTime::Seconds();
		Host.Update(1.0f / 60.0f, 1.0f, 1.0f);
		const double LaidOut = FPlatformTime::Seconds();
		bOutLaidOut = Host.IsLaidOut();
		Host.Destroy();

		OutLoadMs = (Loaded - Start) * 1000.0;
		OutLayoutMs = (LaidOut - Loaded) * 1000.0;
	}

	/** bench.Load <label> [warm repeats]: every recipe, first load in the process and the median of the rest. */
	void RunLoad(const TArray<FString>& Args)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::RunLoad);

		const FString Label = Args.Num() > 0 ? Args[0] : TEXT("load");
		const int32 Repeats = Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 15;
		const FString OutDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Bench") / Label);
		IFileManager::Get().MakeDirectory(*OutDir, true);

		// The library stylesheets and font faces every recipe shares, paid once before any recipe is timed.
		{
			double A, B;
			bool bLaid;
			LoadOnce(TEXT("/folio/lib/lib.rml"), A, B, bLaid);
		}

		FString Csv = TEXT("recipe,first_load_ms,first_layout_ms,first_total_ms,warm_load_ms,warm_layout_ms,warm_total_ms,laid_out\n");
		for (const FString& File : Recipes())
		{
			const FString Path = RecipePath(File);
			double FirstLoad, FirstLayout;
			bool bLaid = false;
			LoadOnce(Path, FirstLoad, FirstLayout, bLaid);

			TArray<double> Loads, Layouts, Totals;
			for (int32 Repeat = 0; Repeat < Repeats; ++Repeat)
			{
				double LoadMs, LayoutMs;
				bool bAgain;
				LoadOnce(Path, LoadMs, LayoutMs, bAgain);
				Loads.Add(LoadMs);
				Layouts.Add(LayoutMs);
				Totals.Add(LoadMs + LayoutMs);
			}

			Csv += FString::Printf(TEXT("%s,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d\n"), *FPaths::GetBaseFilename(File),
				FirstLoad, FirstLayout, FirstLoad + FirstLayout, Median(Loads), Median(Layouts), Median(Totals), bLaid ? 1 : 0);
		}

		FFileHelper::SaveStringToFile(Csv, *(OutDir / TEXT("load.csv")));
		UE_LOG(LogFolioBench, Display, TEXT("FOLIOBENCH load written to %s"), *(OutDir / TEXT("load.csv")));
	}

	/**
	 * bench.Memory <label> [count]: per recipe, how much the process's committed memory grows while Count
	 * documents are loaded and laid out, divided by Count. Before the first draw, so compiled geometry and
	 * textures are not included. Allocator caching makes one sample coarse; run it several times.
	 */
	void RunMemory(const TArray<FString>& Args)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::RunMemory);

		const FString Label = Args.Num() > 0 ? Args[0] : TEXT("memory");
		const int32 Count = Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 20;
		// A third argument limits the run to one recipe, for a memory trace bracketed by bookmarks.
		const FString Only = Args.Num() > 2 ? Args[2] : FString();
		const FString OutDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Bench") / Label);
		IFileManager::Get().MakeDirectory(*OutDir, true);

		FString Csv = TEXT("recipe,count,committed_bytes_per_doc\n");
		for (const FString& File : Recipes())
		{
			if (!Only.IsEmpty() && FPaths::GetBaseFilename(File) != Only)
			{
				continue;
			}
			const FString Path = RecipePath(File);

			// One load first, so shared stylesheets, images and glyphs are not charged to the documents.
			{
				double A, B;
				bool bLaid;
				LoadOnce(Path, A, B, bLaid);
			}

			FOLIO_RML_SCOPE();
			TArray<TUniquePtr<FFolioDocumentHost>> Hosts;
			Hosts.Reserve(Count);

			TRACE_BOOKMARK(TEXT("FolioMemoryA"));
			const uint64 Before = FPlatformMemory::GetStats().UsedVirtual;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				TUniquePtr<FFolioDocumentHost>& Host = Hosts.Add_GetRef(MakeUnique<FFolioDocumentHost>());
				Host->Create(TEXT("bench"), FIntPoint(1920, 1080));
				Host->LoadDocument(Path);
				Host->Update(1.0f / 60.0f, 1.0f, 1.0f);
			}

			const int64 Net = int64(FPlatformMemory::GetStats().UsedVirtual) - int64(Before);
			TRACE_BOOKMARK(TEXT("FolioMemoryB"));
			Hosts.Reset();

			Csv += FString::Printf(TEXT("%s,%d,%lld\n"),*FPaths::GetBaseFilename(File), Count, Net / Count);
		}

		FFileHelper::SaveStringToFile(Csv, *(OutDir / TEXT("memory.csv")));
		UE_LOG(LogFolioBench, Display, TEXT("FOLIOBENCH memory written to %s"), *(OutDir / TEXT("memory.csv")));
	}

	FAutoConsoleCommand RunCommand(TEXT("bench.Run"),
		TEXT("bench.Run <label> <case,case,...> [measure s] [settle s] [stay]. Cases: empty, folio_pause, umg_pause, "
			"folio_party, umg_party, markers_idle_N, markers_busy_N, shot_<recipe>. Suffixes on the screen cases: _gi turns on Slate "
			"global invalidation, _worker updates Folio off the game thread, _still turns on reduced motion, _perdraw turns off folio.Paint.SingleElement, _tween eases the UMG party bars over 0.15 s; folio_party_direct sets the Folio bars from C++."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&StartRun));
	FAutoConsoleCommand ShowCommand(TEXT("bench.Show"), TEXT("bench.Show <case>. Puts one case up and leaves it."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.Num() > 0)
			{
				Setup(Args[0]);
			}
		}));
	FAutoConsoleCommand ClearCommand(TEXT("bench.Clear"), TEXT("Takes the current case down."),
		FConsoleCommandDelegate::CreateStatic(&Clear));
	FAutoConsoleCommand LoadCommand(TEXT("bench.Load"), TEXT("bench.Load <label> [repeats]. Load and first layout of every recipe."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunLoad));
	FAutoConsoleCommand MemoryCommand(TEXT("bench.Memory"), TEXT("bench.Memory <label> [count]. Memory per document for every recipe."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunMemory));
}

/**
 * Runs -Sequence="cmd;cmd;..." one console command per second once the game is up. "wait" skips a
 * second; "quit" exits.
 */
class FFolioBenchModule : public FDefaultGameModuleImpl
{
public:
	virtual void StartupModule() override
	{
		FeedHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&FolioBench::Feed));
		RunHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&FolioBench::StepRun));

		FString Sequence;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-Sequence="), Sequence, false))
		{
			return;
		}
		Sequence.ParseIntoArray(Commands, TEXT(";"), true);

		SequenceHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
		{
			if (!GEngine || !GEngine->GameViewport)
			{
				return true;
			}
			if (Next >= Commands.Num())
			{
				return false;
			}
			const FString Command = Commands[Next++].TrimStartAndEnd();
			if (Command == TEXT("quit"))
			{
				FPlatformMisc::RequestExit(false, TEXT("FolioBench"));
			}
			else if (Command != TEXT("wait"))
			{
				GEngine->Exec(GEngine->GameViewport->GetWorld(), *Command);
			}
			return true;
		}), 1.0f);
	}

	virtual void ShutdownModule() override
	{
		FTSTicker::GetCoreTicker().RemoveTicker(FeedHandle);
		FTSTicker::GetCoreTicker().RemoveTicker(RunHandle);
		FTSTicker::GetCoreTicker().RemoveTicker(SequenceHandle);
		FolioBench::Scene = FolioBench::FScene();
	}

private:
	TArray<FString> Commands;
	int32 Next = 0;
	FTSTicker::FDelegateHandle FeedHandle;
	FTSTicker::FDelegateHandle RunHandle;
	FTSTicker::FDelegateHandle SequenceHandle;
};

IMPLEMENT_PRIMARY_GAME_MODULE(FFolioBenchModule, FolioBench, "FolioBench");
