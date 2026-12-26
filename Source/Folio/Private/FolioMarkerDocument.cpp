#include "FolioMarkerDocument.h"

#include "FolioAsyncUpdate.h"
#include "FolioDocumentHost.h"

#include "FolioDocumentPath.h"
#include "FolioMarkerLayer.h"
#include "FolioModule.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#include "Blueprint/WidgetLayoutLibrary.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Engine/LocalPlayer.h"
#include "Kismet/GameplayStatics.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SceneView.h"
#include "Engine/World.h"

TArray<UFolioMarkerDocument*> UFolioMarkerDocument::LiveMarkers;

const TArray<UFolioMarkerDocument*>& UFolioMarkerDocument::GetLive()
{
	return LiveMarkers;
}

UFolioMarkerDocument::UFolioMarkerDocument()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;

	// After the camera has moved for the frame. Projecting before it means every marker trails the
	// view by a frame, which reads as the whole HUD lagging rather than as a marker being wrong.
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

#if WITH_EDITOR
void UFolioMarkerDocument::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetPropertyName()
		!= GET_MEMBER_NAME_CHECKED(UFolioMarkerDocument, DocumentPath))
	{
		return;
	}

	// An absolute path is wrong the moment anyone else opens the level, so it is rewritten here rather
	// than left to fail on someone else's machine.
	DocumentPath = UFolioDocumentPathLibrary::MakeDocumentPathPortable(DocumentPath);

	if (!DocumentPath.IsEmpty() && !UFolioDocumentPathLibrary::DocumentExists(DocumentPath))
	{
		UFolioDocumentPathLibrary::ReportMissingDocument(DocumentPath, TEXT("Folio Marker Document"), this);
	}
}
#endif

void UFolioMarkerDocument::OnRegister()
{
	Super::OnRegister();

	if (!FFolioModule::IsAvailable() || !FFolioModule::Get().IsRmlInitialised())
	{
		return;
	}

	// Only in a game. A marker is a projection through a player's camera, and there is no player in
	// the level editor - a preview would have to invent a view and would be showing something else.
	const UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}

	Host = MakeShared<FFolioDocumentHost>();
	Host->SetReferencer(this);

	if (!Host->Create(TEXT("marker"), FIntPoint(
		FMath::Max(1, FMath::RoundToInt(Size.X)),
		FMath::Max(1, FMath::RoundToInt(Size.Y)))))
	{
		Host.Reset();
		return;
	}

	Host->SetSizeToContent(bSizeToContent);

	LiveMarkers.AddUnique(this);
	FFolioMarkerLayer::EnsureAttached(World);

	// Bound before the document loads, because a document resolves its bindings as it loads and RmlUi
	// gives no way to attach a model afterwards.
	ApplyBindings();

	if (!DocumentPath.IsEmpty())
	{
		Host->LoadDocument(DocumentPath);
	}
}

void UFolioMarkerDocument::OnUnregister()
{
	LiveMarkers.RemoveSingleSwap(this);
	Host.Reset();
	bOnScreen = false;

	Super::OnUnregister();
}

void UFolioMarkerDocument::TickComponent(const float DeltaTime, const ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (!Host.IsValid())
	{
		return;
	}

	// On the worker, RmlUi belongs to it while the world ticks: the data is read and the next update asked
	// for once it has finished, in RequestWorkerUpdates. Only the placement is worked out here.
	bOnWorker = Folio::Async::UsesWorker(UpdateThread) && Host->IsLaidOut();
	if (bOnWorker)
	{
		static const bool bHooked = [] {
			Folio::Async::OnFinished().AddStatic(&UFolioMarkerDocument::RequestWorkerUpdates);
			return true;
		}();
		(void)bHooked;

		PendingDeltaTime += DeltaTime;
		float WorkerOpacity = 1.0f;
		bOnScreen = IsVisible() && Project(WorkerOpacity);
		Placement.Host = Host.Get();
		Placement.Size = GetLaidOutSize();
		Placement.Opacity = WorkerOpacity;
		Placement.SortOrder = SortOrder;
		Placement.PlayerIndex = PlayerIndex;
		return;
	}

	// Before anything else, and whether or not the marker is on screen. A polled model is only noticed
	// by being read, so without this a marker shows whatever its source held the instant the document
	// loaded and never changes again - and never marks itself dirty, which leaves the invalidation path
	// skipping the update entirely and every animation frozen with it.
	Host->TickDataModels();
	Host->SetSizeToContent(bSizeToContent);

	float Opacity = 1.0f;
	bOnScreen = IsVisible() && Project(Opacity);

	if (!bOnScreen)
	{
		// Still updated. A marker that stopped animating while off screen would arrive mid-animation
		// when it came back, and the invalidation path already makes an idle document nearly free.
		Host->Update(DeltaTime, 1.0f, 1.0f);
		return;
	}

	// While sizing to content the context is only room to measure in; what is drawn is the content.
	const FVector2D Room = bSizeToContent
		? FVector2D(MaxContentWidth > 0.0f ? MaxContentWidth : 8192.0f, 8192.0f)
		: Size;

	Host->SetSize(FIntPoint(
		FMath::Max(1, FMath::RoundToInt(Room.X)),
		FMath::Max(1, FMath::RoundToInt(Room.Y))));
	Host->Update(DeltaTime, 1.0f, 1.0f);

	Placement.Host = Host.Get();
	Placement.Size = GetLaidOutSize();
	Placement.Opacity = Opacity;
	Placement.SortOrder = SortOrder;
	Placement.PlayerIndex = PlayerIndex;
}

namespace
{
	/**
	 * UGameplayStatics::ProjectWorldToScreen, with the view's projection worked out once a frame for every
	 * marker rather than once each. Recomputed whenever the frame, the player, the camera's view or the
	 * viewport's size differ, so a camera that moves between two markers' ticks is still followed.
	 */
	bool ProjectWorldToScreen(APlayerController* Controller, const FVector& WorldPosition, FVector2D& OutScreen)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioMarkerDocument::ProjectWorldToScreen);

		OutScreen = FVector2D::ZeroVector;
		ULocalPlayer* const Player = Controller ? Controller->GetLocalPlayer() : nullptr;
		if (!Player || !Player->ViewportClient || !Player->ViewportClient->Viewport || !Controller->PlayerCameraManager)
		{
			return UGameplayStatics::ProjectWorldToScreen(Controller, WorldPosition, OutScreen);
		}

		struct FCached
		{
			uint64 Frame = ~uint64(0);
			TWeakObjectPtr<ULocalPlayer> Player;
			FMinimalViewInfo View;
			FIntPoint ViewportSize = FIntPoint::ZeroValue;
			bool bValid = false;
			FMatrix ViewProjection;
			FIntRect ViewRect;
		};
		static FCached Cached;

		const FMinimalViewInfo& View = Controller->PlayerCameraManager->GetCameraCacheView();
		const FIntPoint ViewportSize = Player->ViewportClient->Viewport->GetSizeXY();
		if (Cached.Frame != GFrameCounter || Cached.Player.Get() != Player || Cached.ViewportSize != ViewportSize
			|| !Cached.View.Equals(View))
		{
			Cached.Frame = GFrameCounter;
			Cached.Player = Player;
			Cached.View = View;
			Cached.ViewportSize = ViewportSize;

			FSceneViewProjectionData Projection;
			Cached.bValid = Player->GetProjectionData(Player->ViewportClient->Viewport, Projection);
			if (Cached.bValid)
			{
				Cached.ViewProjection = Projection.ComputeViewProjectionMatrix();
				Cached.ViewRect = Projection.GetConstrainedViewRect();
			}
		}

		if (!Cached.bValid)
		{
			return false;
		}

		const bool bInFront = FSceneView::ProjectWorldToScreen(WorldPosition, Cached.ViewRect, Cached.ViewProjection, OutScreen);
		return bInFront && Controller->PostProcessWorldToScreen(WorldPosition, OutScreen, /*bPlayerViewportRelative*/ false);
	}

	/**
	 * How far through a distance band a marker is: 1 before it starts, 0 at the end.
	 *
	 * An end of zero, or one that is not past the start, means there is no band and nothing happens.
	 */
	float BandAlpha(const float Distance, const float Start, const float End)
	{
		if (End <= 0.0f || End <= Start)
		{
			return 1.0f;
		}

		if (Distance >= End)
		{
			return 0.0f;
		}

		if (Distance <= Start)
		{
			return 1.0f;
		}

		return 1.0f - (Distance - Start) / (End - Start);
	}

	/** Turns that into what the marker actually does, which is the part a game gets to choose. */
	void ApplyTransition(const EFolioMarkerTransition Transition, const float Alpha, const float FloorScale,
		float& InOutOpacity, float& InOutScale)
	{
		switch (Transition)
		{
		case EFolioMarkerTransition::None:
			break;

		case EFolioMarkerTransition::Fade:
			InOutOpacity *= Alpha;
			break;

		case EFolioMarkerTransition::Scale:
			// Eased rather than linear: a marker that shrinks at a constant rate reads as being pulled
			// away, and one that eases out reads as receding.
			InOutScale *= FMath::Lerp(FloorScale, 1.0f, FMath::InterpEaseOut(0.0f, 1.0f, Alpha, 2.0f));
			break;

		case EFolioMarkerTransition::FadeAndScale:
			InOutOpacity *= Alpha;
			InOutScale *= FMath::Lerp(FloorScale, 1.0f, FMath::InterpEaseOut(0.0f, 1.0f, Alpha, 2.0f));
			break;
		}
	}
}

bool UFolioMarkerDocument::Project(float& OutOpacity)
{
	const UWorld* World = GetWorld();
	APlayerController* Controller = UGameplayStatics::GetPlayerController(World, PlayerIndex);
	if (!Controller || !Controller->PlayerCameraManager)
	{
		return false;
	}

	const FVector Location = GetComponentLocation();

	// The pawn only when there is one: a spectator, a cinematic, the frames before possession all
	// leave the camera as the only thing standing anywhere, and banding off the origin would take
	// every marker in the level out at once.
	const APawn* Pawn = DistanceFrom == EFolioMarkerDistanceFrom::Pawn ? Controller->GetPawn() : nullptr;
	const FVector From = Pawn ? Pawn->GetActorLocation() : Controller->PlayerCameraManager->GetCameraLocation();

	const float Distance = float(FVector::Dist(From, Location));

	OutOpacity = 1.0f;
	float TransitionScaleFactor = 1.0f;

	const float DistanceAlpha = BandAlpha(Distance, FadeStartDistance, FadeEndDistance);
	if (DistanceAlpha <= 0.0f)
	{
		return false;
	}

	ApplyTransition(DistanceTransition, DistanceAlpha, TransitionScale, OutOpacity, TransitionScaleFactor);

	FVector2D Screen = FVector2D::ZeroVector;
	const bool bInFront = ProjectWorldToScreen(Controller, Location, Screen);

	// Viewport pixels in, dp out. Everything below is in dp because that is what the document is laid
	// out in, and mixing the two is the mistake this exists to stop a game making.
	const float DpiScale = UWidgetLayoutLibrary::GetViewportScale(World);
	const float SafeDpi = DpiScale > KINDA_SMALL_NUMBER ? DpiScale : 1.0f;

	FVector2D Viewport = FVector2D(1920.0, 1080.0);
	if (World->GetGameViewport())
	{
		World->GetGameViewport()->GetViewportSize(Viewport);
	}

	const FVector2D ViewportDp = Viewport / SafeDpi;
	FVector2D Anchored = Screen / SafeDpi;

	float Scale = bScaleWithDistance
		? FMath::Clamp(ReferenceDistance / FMath::Max(1.0f, Distance), MinScale, MaxScale)
		: 1.0f;

	if (!bInFront || Anchored.X < 0.0 || Anchored.Y < 0.0
		|| Anchored.X > ViewportDp.X || Anchored.Y > ViewportDp.Y)
	{
		if (!bClampToScreenEdge)
		{
			return false;
		}

		// Past the cut-off an off-screen marker is hidden rather than pinned, so the edge of the screen
		// carries the ones worth walking towards instead of every marker in the level. The band before
		// it is what stops that being a pop.
		const float ClampAlpha = BandAlpha(Distance, ClampStartDistance, ClampEndDistance);
		if (ClampAlpha <= 0.0f)
		{
			return false;
		}

		ApplyTransition(ClampTransition, ClampAlpha, TransitionScale, OutOpacity, TransitionScaleFactor);

		// Behind the camera, the projection mirrors through the origin, so the direction has to be
		// flipped before it means anything. Without this a marker behind you is pinned to the opposite
		// edge from where it actually is.
		const FVector2D Centre = ViewportDp * 0.5;
		FVector2D Direction = Anchored - Centre;
		if (!bInFront)
		{
			Direction = -Direction;
		}

		if (Direction.IsNearlyZero())
		{
			Direction = FVector2D(0.0, -1.0);
		}

		Direction.Normalize();

		const FVector2D Limit = Centre - FVector2D(ClampMargin, ClampMargin);
		const double Steps = FMath::Min(
			Limit.X / FMath::Max(UE_KINDA_SMALL_NUMBER, FMath::Abs(Direction.X)),
			Limit.Y / FMath::Max(UE_KINDA_SMALL_NUMBER, FMath::Abs(Direction.Y)));

		Anchored = Centre + Direction * Steps;
	}

	// After both bands, so a marker that is both far away and clamped shrinks once rather than twice.
	Scale *= TransitionScaleFactor;

	Anchored += ScreenOffset;

	ScreenPosition = Anchored * SafeDpi;

	// The anchor is a fraction of the *scaled* document, so a shrinking nameplate keeps its bottom
	// centre on the same point rather than drifting off it.
	const FVector2D LaidOut = GetLaidOutSize();
	Placement.Position = Anchored - LaidOut * Anchor * double(Scale);
	Placement.Scale = Scale;

	ScreenTopLeft = Placement.Position * SafeDpi;
	ScreenSize = LaidOut * double(Scale) * SafeDpi;

	return true;
}

bool UFolioMarkerDocument::GetScreenRect(FVector2D& TopLeft, FVector2D& RectSize) const
{
	const bool bDrawn = IsOnScreen();
	TopLeft = bDrawn ? ScreenTopLeft : FVector2D::ZeroVector;
	RectSize = bDrawn ? ScreenSize : FVector2D::ZeroVector;
	return bDrawn;
}

void UFolioMarkerDocument::RequestWorkerUpdates()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioMarkerDocument::RequestWorkerUpdates);

	for (UFolioMarkerDocument* Marker : LiveMarkers)
	{
		if (!Marker || !Marker->bOnWorker || !Marker->Host.IsValid())
		{
			continue;
		}

		FFolioDocumentHost& Host = *Marker->Host;
		Host.TickDataModels();
		Host.SetSizeToContent(Marker->bSizeToContent);

		const FVector2D Room = Marker->bSizeToContent
			? FVector2D(Marker->MaxContentWidth > 0.0f ? Marker->MaxContentWidth : 8192.0f, 8192.0f)
			: Marker->Size;
		Host.SetSize(FIntPoint(FMath::Max(1, FMath::RoundToInt(Room.X)), FMath::Max(1, FMath::RoundToInt(Room.Y))));

		Host.TakeRequestedUpdate();
		Host.RequestUpdate(Marker->PendingDeltaTime, 1.0f, 1.0f);
		Folio::Async::NoteRequest();
		Marker->PendingDeltaTime = 0.0f;
		Marker->WorkerContentSize = Host.GetContentSize();
	}
}

FVector2D UFolioMarkerDocument::GetLaidOutSize() const
{
	if (bSizeToContent && Host.IsValid())
	{
		const FVector2f Content = bOnWorker ? WorkerContentSize : Host->GetContentSize();
		if (Content.X > 0.0f || Content.Y > 0.0f)
		{
			// Rounded up, so the body never wraps for want of a fraction of a dp.
			return FVector2D(FMath::CeilToDouble(Content.X), FMath::CeilToDouble(Content.Y));
		}
	}

	return Size;
}

void UFolioMarkerDocument::LoadDocument(const FString& InDocumentPath)
{
	DocumentPath = InDocumentPath;

	if (Host.IsValid())
	{
		Host->LoadDocument(InDocumentPath);
	}
}

void UFolioMarkerDocument::BindViewModel(const FString& ModelName, UObject* Source, const bool bPollEveryFrame)
{
	if (ModelName.IsEmpty() || !Source)
	{
		return;
	}

	FBinding& Binding = Bindings.AddDefaulted_GetRef();
	Binding.ModelName = ModelName;
	Binding.Source = Source;
	Binding.bPollEveryFrame = bPollEveryFrame;

	ApplyBindings();
}

void UFolioMarkerDocument::ApplyBindings()
{
	if (!Host.IsValid())
	{
		return;
	}

	for (const FBinding& Binding : Bindings)
	{
		UObject* Source = Binding.Source.Get();
		if (Source && !Host->HasObjectModel(Binding.ModelName))
		{
			Host->BindObjectModel(Binding.ModelName, Source, Binding.bPollEveryFrame);
		}
	}
}

void UFolioMarkerDocument::MarkDirty()
{
	if (Host.IsValid())
	{
		Host->MarkDirty(TEXT("game code"));
	}
}

#if WITH_EDITOR

void UFolioMarkerDocument::CheckForErrors()
{
	Super::CheckForErrors();
	UFolioDocumentPathLibrary::ValidateDocumentPath(*this, DocumentPath.Path, nullptr);
}

EDataValidationResult UFolioMarkerDocument::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);

	// A warning does not make the asset invalid: an unstaged document is correct in the editor and in
	// a standalone run, and failing validation over it would fail a cook that is otherwise fine.
	const EFolioDocumentPathIssue Issue =
		UFolioDocumentPathLibrary::ValidateDocumentPath(*this, DocumentPath.Path, &Context);

	if (Issue != EFolioDocumentPathIssue::None && Issue != EFolioDocumentPathIssue::Unstaged)
	{
		Result = EDataValidationResult::Invalid;
	}

	return Result;
}

#endif
