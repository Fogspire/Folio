#include "FolioModule.h"
#include "SFolioCanvas.h"

#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ShaderCompiler.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SViewport.h"

/**
 * folio.Screen.Shot          draws a document on the game viewport and writes what reached the backbuffer
 * folio.Screen.QuitWhenDone  quits once every queued shot is written
 */
namespace
{
	struct FShotJob
	{
		FString Document;
		FString Out;
		float DpRatio = 1.0f;
		int32 Frames = 10;
	};

	/**
	 * The engine's half of an image comparison with `uipreview --screenshot`: the document is drawn by Slate
	 * on the real viewport, over opaque black as the preview clears its window, and the backbuffer is read
	 * back. Nothing stands in for the screen path, so whatever Slate does to colour is in the picture.
	 *
	 * Latent, because drawing takes frames. Shots queue and run one after another; the viewport's size is the
	 * picture's, so launch with -resx and -resy.
	 */
	class FScreenShots
	{
	public:
		static FScreenShots& Get()
		{
			static FScreenShots Instance;
			return Instance;
		}

		void Enqueue(FShotJob&& Job)
		{
			Queue.Add(MoveTemp(Job));
			StartTicking();
		}

		void QuitWhenDone()
		{
			bQuitWhenDone = true;
			StartTicking();
		}

	private:
		TArray<FShotJob> Queue;
		TSharedPtr<SWidget> Shown;
		int32 FramesLeft = 0;
		bool bQuitWhenDone = false;
		FTSTicker::FDelegateHandle Ticker;

		void StartTicking()
		{
			if (!Ticker.IsValid())
			{
				Ticker = FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateRaw(this, &FScreenShots::Tick));
			}
		}

		bool Tick(float)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Folio_ScreenShotTick);

			UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport : nullptr;
			if (!Viewport)
			{
				return true;
			}

			if (!Shown.IsValid())
			{
				if (Queue.IsEmpty())
				{
					if (bQuitWhenDone)
					{
						GEngine->DeferredCommands.Add(TEXT("quit"));
					}
					Ticker.Reset();
					return false;
				}

				Show(*Viewport, Queue[0]);
				return true;
			}

			// The first frames are what ask for the text material's shaders, and text draws nothing until
			// they exist.
			if (--FramesLeft == Queue[0].Frames / 2 && GShaderCompilingManager)
			{
				GShaderCompilingManager->FinishAllCompilation();
			}

			if (FramesLeft > 0)
			{
				return true;
			}

			Capture(*Viewport, Queue[0]);

			Viewport->RemoveViewportWidgetContent(Shown.ToSharedRef());
			Shown.Reset();
			Queue.RemoveAt(0);
			return true;
		}

		void Show(UGameViewportClient& Viewport, const FShotJob& Job)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Folio_ScreenShotShow);

			const TSharedRef<SFolioCanvas> Canvas = SNew(SFolioCanvas)
				.DocumentPath(Job.Document)
				.Interactive(false)
				.ScaleFollow(0.0f)
				.Scale(Job.DpRatio);

			if (!Canvas->GetDocument())
			{
				UE_LOG(LogFolio, Error, TEXT("folio screen shot: could not load '%s'"), *Job.Document);
			}

			// Black underneath rather than the scene, which is what the preview clears its window to.
			Shown = SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SNew(SImage)
					.Image(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
					.ColorAndOpacity(FLinearColor::Black)
				]
				+ SOverlay::Slot()
				[
					Canvas
				];

			Viewport.AddViewportWidgetContent(Shown.ToSharedRef(), 10000);
			FramesLeft = FMath::Max(Job.Frames, 2);
		}

		static void Capture(UGameViewportClient& Viewport, const FShotJob& Job)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Folio_ScreenShotCapture);

			const TSharedPtr<SViewport> Widget = Viewport.GetGameViewportWidget();
			TArray<FColor> Pixels;
			FIntVector Size = FIntVector::ZeroValue;
			if (!Widget.IsValid() || !FSlateApplication::Get().TakeScreenshot(Widget.ToSharedRef(), Pixels, Size)
				|| Pixels.Num() != Size.X * Size.Y || Pixels.IsEmpty())
			{
				UE_LOG(LogFolio, Error, TEXT("folio screen shot: nothing could be read back for '%s'"), *Job.Document);
				return;
			}

			// The backbuffer's alpha is not part of what anyone sees.
			for (FColor& Pixel : Pixels)
			{
				Pixel.A = 255;
			}

			IImageWrapperModule& Wrappers = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
			const TSharedPtr<IImageWrapper> Wrapper = Wrappers.CreateImageWrapper(EImageFormat::PNG);
			if (!Wrapper.IsValid()
				|| !Wrapper->SetRaw(Pixels.GetData(), Pixels.Num() * sizeof(FColor), Size.X, Size.Y, ERGBFormat::BGRA, 8))
			{
				UE_LOG(LogFolio, Error, TEXT("folio screen shot: could not encode a PNG"));
				return;
			}

			const FString Out = FPaths::IsRelative(Job.Out) ? FPaths::Combine(FPaths::ProjectDir(), Job.Out) : Job.Out;
			if (!FFileHelper::SaveArrayToFile(Wrapper->GetCompressed(100), *Out))
			{
				UE_LOG(LogFolio, Error, TEXT("folio screen shot: could not write '%s'"), *Out);
				return;
			}

			UE_LOG(LogFolio, Display, TEXT("folio screen shot: '%s' at %dx%d, dp %.2f -> %s"),
				*Job.Document, Size.X, Size.Y, Job.DpRatio, *Out);
		}
	};

	void RunScreenShot(const TArray<FString>& Args)
	{
		if (Args.Num() < 2)
		{
			UE_LOG(LogFolio, Warning, TEXT("usage: folio.Screen.Shot <document> <out.png> [dp] [frames]"));
			return;
		}

		FShotJob Job;
		Job.Document = Args[0];
		Job.Out = Args[1];
		Job.DpRatio = Args.Num() > 2 ? FMath::Max(0.1f, FCString::Atof(*Args[2])) : 1.0f;
		Job.Frames = Args.Num() > 3 ? FMath::Clamp(FCString::Atoi(*Args[3]), 2, 600) : 10;
		FScreenShots::Get().Enqueue(MoveTemp(Job));
	}

	FAutoConsoleCommand ScreenShotCommand(
		TEXT("folio.Screen.Shot"),
		TEXT("folio.Screen.Shot <document> <out.png> [dp] [frames]. Draws a document on the game viewport over "
			"black, as a screen document draws, and writes what reached the backbuffer. The viewport's size is the "
			"picture's. Compare it with uipreview --screenshot at the same size and dp."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunScreenShot));

	FAutoConsoleCommand QuitWhenDoneCommand(
		TEXT("folio.Screen.QuitWhenDone"),
		TEXT("Quits once every queued folio.Screen.Shot is written, so -ExecCmds can end a run with it."),
		FConsoleCommandDelegate::CreateLambda([]() { FScreenShots::Get().QuitWhenDone(); }));
}
