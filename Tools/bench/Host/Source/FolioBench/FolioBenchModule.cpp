#include "Modules/ModuleManager.h"

#include "BenchModels.h"
#include "BenchScreens.h"
#include "BenchShared.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "FolioDocumentHost.h"
#include "FolioMarkerDocument.h"
#include "FolioModule.h"
#include "FolioThreading.h"
#include "FolioWidget.h"
#include "FolioWorldDocument.h"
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

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>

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
		/** Marker actors, and the actor holding a world_ case's document. Destroyed on Clear. */
		TArray<TWeakObjectPtr<AActor>> Markers;
		TArray<TStrongObjectPtr<UBenchNameplateModel>> Nameplates;
		bool bBusyMarkers = false;
		bool bGlobalInvalidation = false;
		bool bReducedMotion = false;
		bool bSingleElement = false;
		/** gradients_N: the screen whose grid is resized every frame, so every gradient is made again. */
		UFolioWidget* ResizedGrid = nullptr;
		/** scroll_large: the list scrolled a step every frame. */
		UFolioWidget* ScrolledList = nullptr;
		/** stress_worker: folio.UpdateOffGameThread flips every frame. */
		bool bFlipWorker = false;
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
		if (Scene.bFlipWorker)
		{
			SetCVar(TEXT("folio.UpdateOffGameThread"), -1);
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

	/** Where generated documents are written: outside the repo, and loadable by their absolute path. */
	FString GeneratedDir()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Bench") / TEXT("generated"));
	}

	/**
	 * 1000 tiles in a wrapping grid, each animating forever. bTransform animates `transform`, which moves no
	 * layout; otherwise `width`, `height` and `padding`, which lay the grid out again every frame.
	 */
	FString WriteTiles(const bool bTransform)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::WriteTiles);

		const TCHAR* Keyframes = bTransform
			? TEXT("@keyframes pulse { from { transform: scale(0.5); } to { transform: scale(1); } }")
			: TEXT("@keyframes pulse { from { width: 20dp; height: 18dp; padding: 0dp; } to { width: 36dp; height: 32dp; padding: 2dp; } }");

		FString Rml = FString::Printf(TEXT("<rml>\n<head>\n<style>\n"
			"body { width: 100%%; height: 100%%; display: flex; flex-wrap: wrap; align-content: flex-start; }\n"
			".tile { width: 36dp; height: 32dp; margin: 3dp; border-radius: 4dp; background-color: #3a6ea5; }\n"
			"%s\n</style>\n</head>\n<body>\n"), Keyframes);
		for (int32 Index = 0; Index < 1000; ++Index)
		{
			// Staggered, so the tiles are not all at the same point of the animation.
			Rml += FString::Printf(TEXT("<div class=\"tile\" style=\"animation: 0.8s cubic-in-out %.2fs infinite alternate pulse\"/>\n"),
				(Index % 40) * 0.02f);
		}
		Rml += TEXT("</body>\n</rml>\n");

		const FString Path = GeneratedDir() / (bTransform ? TEXT("tiles_transform.rml") : TEXT("tiles_size.rml"));
		FFileHelper::SaveStringToFile(Rml, *Path);
		return Path;
	}

	/**
	 * Count tiles with a layer effect each: a blurred box-shadow, or a drop-shadow filter. Static, so this is what keeping
	 * that many layers costs once they are made.
	 */
	FString WriteEffects(const int32 Count, const bool bFilter)
	{
		FString Rml = FString::Printf(TEXT("<rml>\n<head>\n<style>\n"
			"body { width: 100%%; height: 100%%; display: flex; flex-wrap: wrap; align-content: flex-start; padding: 8dp; }\n"
			".t { width: 60dp; height: 32dp; margin: 6dp; border-radius: 6dp; background-color: #2a2a33; %s }\n"
			"</style>\n</head>\n<body>\n"),
			bFilter ? TEXT("filter: drop-shadow(#000000c0 0 4dp 6dp);") : TEXT("box-shadow: #00000099 0 4dp 10dp;"));
		for (int32 Index = 0; Index < Count; ++Index)
		{
			// A colour each, so no two layers are the same and none is shared.
			Rml += FString::Printf(TEXT("<div class=\"t\" style=\"background-color: #%02x%02x%02x\"/>\n"),
				40 + Index % 200, 40 + (Index * 7) % 200, 60 + (Index * 13) % 180);
		}
		Rml += TEXT("</body>\n</rml>\n");

		const FString Path = GeneratedDir() / FString::Printf(TEXT("effects_%s_%d.rml"), bFilter ? TEXT("filter") : TEXT("shadow"), Count);
		FFileHelper::SaveStringToFile(Rml, *Path);
		return Path;
	}

	/** Count tiles with a gradient each, no two alike, in a grid whose width the bench changes every frame. */
	FString WriteGradients(const int32 Count)
	{
		FString Rml = TEXT("<rml>\n<head>\n<style>\n"
			"#grid { width: 100%; display: flex; flex-wrap: wrap; }\n"
			".g { width: 4%; height: 40dp; margin: 2dp; }\n"
			"</style>\n</head>\n<body>\n<div id=\"grid\">\n");
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Rml += FString::Printf(TEXT("<div class=\"g\" style=\"decorator: linear-gradient(%ddeg, #%02x3050 0%%, #20%02x60 100%%)\"/>\n"),
				(Index * 37) % 360, 40 + Index % 200, 40 + (Index * 3) % 200);
		}
		Rml += TEXT("</div>\n</body>\n</rml>\n");

		const FString Path = GeneratedDir() / FString::Printf(TEXT("gradients_%d.rml"), Count);
		FFileHelper::SaveStringToFile(Rml, *Path);
		return Path;
	}

	/**
	 * A world-space document square to the camera and filling most of the view: the party frames, changing every
	 * frame, or with a recipe given, that recipe with its mock data.
	 */
	void AddWorldDocument(const bool bWorker, const FString& Recipe = FString(),
		const EFolioWorldDrawMode DrawMode = EFolioWorldDrawMode::AfterTonemap)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::AddWorldDocument);

		UWorld* World = GameWorld();
		APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
		if (!Player || !Player->PlayerCameraManager)
		{
			UE_LOG(LogFolioBench, Error, TEXT("world_ cases need a player camera"));
			return;
		}

		const FVector Eye = Player->PlayerCameraManager->GetCameraLocation();
		const FRotator View = Player->PlayerCameraManager->GetCameraRotation();
		const FVector Forward = View.Vector();
		const FVector Right = FRotationMatrix(View).GetUnitAxis(EAxis::Y);

		// The document's X along the view's right and its Y along the view's up.
		const FVector Location = Eye + Forward * 400.0;
		const FVector Up = FRotationMatrix(View).GetUnitAxis(EAxis::Z);
		const FRotator Facing = FRotationMatrix::MakeFromXY(Right, Up).Rotator();

		AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(Facing, Location));
		UFolioWorldDocument* Document = NewObject<UFolioWorldDocument>(Actor);
		Document->DrawMode = DrawMode;
		Document->PixelsPerUnit = 2.0f;
		Document->UpdateThread = bWorker ? EFolioUpdateThread::Worker : EFolioUpdateThread::GameThread;
		if (Recipe.IsEmpty())
		{
			Document->DocumentPath = FFolioDocumentPath(TEXT("/folio/recipes/party_frames.rml"));
			Document->WorldSize = FVector2D(480.0, 150.0);
			Document->BindViewModel(TEXT("party_frames"), MakeParty(), /*bPollEveryFrame*/ true);
		}
		else
		{
			Document->DocumentPath = FFolioDocumentPath(Recipe.Contains(TEXT("/")) ? Recipe : FString::Printf(TEXT("UI/recipes/%s.rml"), *Recipe));
			Document->PixelsPerUnit = 4.0f;
			Document->WorldSize = FVector2D(480.0, 270.0);
		}

		Actor->SetRootComponent(Document);
		Document->RegisterComponent();
		Actor->SetActorLocationAndRotation(Location, Facing);
		Scene.Markers.Add(Actor);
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
		else if (Case.StartsWith(TEXT("worldshot_")))
		{
			// worldshot_dialogue, worldshot_minimap_inscene: a recipe with its mock data as a world-space document.
			FString Recipe = Case.Mid(10);
			const bool bInScene = Recipe.RemoveFromEnd(TEXT("_inscene"));
			AddWorldDocument(/*bWorker*/ false, Recipe,
				bInScene ? EFolioWorldDrawMode::InScene : EFolioWorldDrawMode::AfterTonemap);
			return true;
		}
		else if (Case.StartsWith(TEXT("worldexample_")))
		{
			// worldexample_tiling, worldexample_shader_filters_inscene: one of the plugin's examples as a world-space document.
			FString Example = Case.Mid(13);
			const bool bInScene = Example.RemoveFromEnd(TEXT("_inscene"));
			AddWorldDocument(/*bWorker*/ false, FString::Printf(TEXT("/folio/examples/%s.rml"), *Example),
				bInScene ? EFolioWorldDrawMode::InScene : EFolioWorldDrawMode::AfterTonemap);
			return true;
		}
		else if (Case.StartsWith(TEXT("world_effects_")))
		{
			// world_effects_500: WriteEffects's box-shadow tiles as a world-space document.
			AddWorldDocument(/*bWorker*/ false, WriteEffects(FCString::Atoi(*Case.Mid(14)), /*bFilter*/ false));
			return true;
		}
		else if (Case.StartsWith(TEXT("effects_")))
		{
			// effects_shadow_500, effects_filter_500.
			TArray<FString> Parts;
			Case.ParseIntoArray(Parts, TEXT("_"));
			if (Parts.Num() < 3)
			{
				return false;
			}
			AddScreen<UBenchFolioScreen>()->Setup(WriteEffects(FCString::Atoi(*Parts[2]), Parts[1] == TEXT("filter")), FString(),
				nullptr, /*bInteractive*/ false, EFolioUpdateThread::GameThread);
		}
		else if (Case.StartsWith(TEXT("gradients_")))
		{
			UBenchFolioScreen* Screen = AddScreen<UBenchFolioScreen>();
			Screen->Setup(WriteGradients(FCString::Atoi(*Case.Mid(10))), FString(), nullptr, /*bInteractive*/ false,
				EFolioUpdateThread::GameThread);
			Scene.ResizedGrid = Screen->GetDocument();
		}
		else if (Case == TEXT("large_idle") || Case == TEXT("scroll_large"))
		{
			// The 7,142-row list on screen, still or scrolled every frame. Scrolling should cost about what still does.
			UBenchFolioScreen* Screen = AddScreen<UBenchFolioScreen>();
			Screen->Setup(WriteLarge(7142, false), FString(), nullptr, /*bInteractive*/ false, EFolioUpdateThread::GameThread);
			if (Case == TEXT("scroll_large"))
			{
				Scene.ScrolledList = Screen->GetDocument();
			}
		}
		else if (Case == TEXT("stress_worker"))
		{
			// Every kind of document on the worker at once, with the worker switched on and off every frame.
			AddScreen<UBenchFolioScreen>()->Setup(TEXT("/folio/recipes/party_frames.rml"), TEXT("party_frames"), MakeParty(),
				/*bInteractive*/ false, EFolioUpdateThread::Worker);
			AddMarkers(50, /*bBusy*/ true, /*bWorker*/ true);
			AddWorldDocument(/*bWorker*/ true);
			Scene.bFlipWorker = true;
		}
		else if (Case.StartsWith(TEXT("world_busy")))
		{
			// world_busy, world_busy_worker: the party frames as a world-space document, changing every frame.
			AddWorldDocument(Case.EndsWith(TEXT("_worker")));
			return true;
		}
		else if (Case.StartsWith(TEXT("tiles_")))
		{
			// tiles_transform, tiles_size, either with _worker.
			const EFolioUpdateThread Thread = Case.Contains(TEXT("_worker")) ? EFolioUpdateThread::Worker : EFolioUpdateThread::GameThread;
			AddScreen<UBenchFolioScreen>()->Setup(WriteTiles(Case.StartsWith(TEXT("tiles_transform"))), FString(), nullptr,
				/*bInteractive*/ false, Thread);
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
		if (Scene.ScrolledList)
		{
			Scene.ScrolledList->ScrollElement(TEXT("list"), float(FMath::Fmod(Clock * 0.05, 1.0)));
		}
		if (Scene.ResizedGrid)
		{
			Scene.ResizedGrid->SetElementProperty(TEXT("grid"), TEXT("width"), (GFrameCounter % 2) ? TEXT("90%") : TEXT("100%"));
		}
		if (Scene.bFlipWorker)
		{
			SetCVar(TEXT("folio.UpdateOffGameThread"), int32(GFrameCounter % 2));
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
	 * A table of Rows rows, each a row element and three cells of text: seven elements a row, counting the
	 * text. In a scrolling panel, so most of it is laid out but off screen, as a long list or log is.
	 */
	FString WriteLarge(const int32 Rows, const bool bFlat)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::WriteLarge);

		FString Rml = TEXT("<rml>\n<head>\n<link type=\"text/template\" href=\"/folio/lib/lib.rml\"/>\n<style>\n"
			"#list { width: 100%; height: 100%; overflow-y: auto; }\n"
			"#list.flat { height: auto; overflow-y: visible; }\n"
			".r { display: flex; padding: 2dp 8dp; }\n"
			".r span { width: 200dp; }\n"
			"@media (theme: bench-wide) { .r { padding: 4dp 12dp; } }\n"
			".r:nth-child(odd) { background-color: #ffffff08; }\n"
			".r.hot { background-color: #f0c67433; }\n"
			".r:hover { background-color: #ffffff14; }\n"
			"</style>\n</head>\n<body class=\"screen\">\n");
		Rml += bFlat ? TEXT("<div id=\"list\" class=\"flat\">\n") : TEXT("<div id=\"list\">\n");
		for (int32 Row = 0; Row < Rows; ++Row)
		{
			Rml += FString::Printf(TEXT("<div class=\"r\"><span>Row %d</span><span>%d.%d</span><span>%s</span></div>\n"),
				Row, Row * 7 % 1000, Row % 10, Row % 3 ? TEXT("ok") : TEXT("warn"));
		}
		Rml += TEXT("</div>\n</body>\n</rml>\n");

		const FString Path = GeneratedDir() / FString::Printf(TEXT("large_%d%s.rml"), Rows, bFlat ? TEXT("_flat") : TEXT(""));
		FFileHelper::SaveStringToFile(Rml, *Path);
		return Path;
	}

	/** Says whether every row was laid out: the last row's place and the list's height should both cover all of them. */
	void LogLaidOut(Rml::ElementDocument& Document, const TCHAR* When)
	{
		Rml::Element* List = Document.GetElementById("list");
		if (!List || List->GetNumChildren() == 0)
		{
			return;
		}
		Rml::Element* First = List->GetChild(0);
		Rml::Element* Last = List->GetChild(List->GetNumChildren() - 1);
		UE_LOG(LogFolioBench, Display, TEXT("FOLIOBENCH large %s: %d rows, first row height %.1f, last row top %.1f, list scroll height %.1f"),
			When, List->GetNumChildren(), First->GetOffsetHeight(), Last->GetOffsetTop(), List->GetScrollHeight());
	}

	int32 CountElements(const Rml::Element* Element)
	{
		int32 Count = 1;
		for (int32 Index = 0; Index < Element->GetNumChildren(true); ++Index)
		{
			Count += CountElements(Element->GetChild(Index));
		}
		return Count;
	}

	/**
	 * bench.Large <label> [rows] [repeats]: one large document. Times creating and loading it, its first
	 * layout, and an update after a class change on the body that restyles and lays out every row.
	 */
	void RunLarge(const TArray<FString>& Args)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBench::RunLarge);

		const FString Label = Args.Num() > 0 ? Args[0] : TEXT("large");
		const int32 Rows = Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 7142;
		const int32 Repeats = Args.Num() > 2 ? FCString::Atoi(*Args[2]) : 5;
		// flat: the rows in the body's flow rather than in a scrolling panel.
		const bool bFlat = Args.Num() > 3 && Args[3] == TEXT("flat");
		const FString OutDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Bench") / Label);
		IFileManager::Get().MakeDirectory(*OutDir, true);
		const FString Path = WriteLarge(Rows, bFlat);

		// The library's stylesheets and fonts, paid once before anything is timed.
		{
			double A, B;
			bool bLaid;
			LoadOnce(TEXT("/folio/lib/lib.rml"), A, B, bLaid);
		}

		FString Csv = TEXT("rows,elements,load_ms,layout_ms,open_ms,class_change_ms\n");
		for (int32 Repeat = 0; Repeat < Repeats; ++Repeat)
		{
			FOLIO_RML_SCOPE();
			FFolioDocumentHost Host;
			const double Start = FPlatformTime::Seconds();
			Host.Create(TEXT("bench"), FIntPoint(1920, 1080));
			Host.LoadDocument(Path);
			const double Loaded = FPlatformTime::Seconds();
			Host.Update(1.0f / 60.0f, 1.0f, 1.0f);
			const double LaidOut = FPlatformTime::Seconds();

			int32 Elements = 0;
			double ClassChange = 0.0;
			if (Rml::ElementDocument* Document = Host.GetDocument())
			{
				Elements = CountElements(Document);
				LogLaidOut(*Document, TEXT("first layout"));
				TRACE_BEGIN_REGION(TEXT("FolioLargeClassChange"));
				const double Before = FPlatformTime::Seconds();
				// Through Folio, which restyles every row as a settings change would. The bench's own copy of RmlUi
				// is never set up, so it cannot be the one to change the document.
				FFolioDocumentHost::SetTheme(TEXT("bench-wide"), true);
				Host.Update(1.0f / 60.0f, 1.0f, 1.0f);
				ClassChange = (FPlatformTime::Seconds() - Before) * 1000.0;
				TRACE_END_REGION(TEXT("FolioLargeClassChange"));
				LogLaidOut(*Document, TEXT("after class change"));
			}
			Host.Destroy();
			FFolioDocumentHost::SetTheme(TEXT("bench-wide"), false);

			Csv += FString::Printf(TEXT("%d,%d,%.3f,%.3f,%.3f,%.3f\n"), Rows, Elements, (Loaded - Start) * 1000.0,
				(LaidOut - Loaded) * 1000.0, (LaidOut - Start) * 1000.0, ClassChange);
		}

		FFileHelper::SaveStringToFile(Csv, *(OutDir / (bFlat ? TEXT("large_flat.csv") : TEXT("large.csv"))));
		UE_LOG(LogFolioBench, Display, TEXT("FOLIOBENCH large written to %s"), *(OutDir / TEXT("large.csv")));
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
			"folio_party, umg_party, markers_idle_N, markers_busy_N, world_busy, tiles_transform, tiles_size, shot_<recipe>. Suffixes on the screen cases: _gi turns on Slate "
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
	FAutoConsoleCommand LargeCommand(TEXT("bench.Large"), TEXT("bench.Large <label> [rows] [repeats]. Open and class change of one large document."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunLarge));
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
