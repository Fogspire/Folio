# A round minimap

A round map in the corner of the HUD that turns with the camera or stays north-up. Allies, enemies and objectives are icons on it. An objective out of range is drawn on the rim with an arrow pointing at it.

![The same minimap north-up on the left and turned with the camera on the right, with blue ally circles, red enemy diamonds, and gold objective stars clamped to the rim](images/minimap.png)

The markup is the `minimap.rml` recipe, with a mock in `UI/mock/minimap.json`. Open it in Studio from **Library > Recipes**. Your game supplies the map image, where the player is on it, and where each icon goes.

---

## 1. Put the map in your HUD

Copy `rcss/recipes/minimap.rml` into your `UI/hud/`. It is a full-screen layer that takes no input, with the map in the top-right corner.

The model it binds:

| Name | Type | |
|---|---|---|
| `MapX`, `MapY` | float | Where the player is on the map image, in its pixels |
| `Zoom` | float | dp per map pixel. 1 draws the image at its own size |
| `Rotation` | float | Degrees the map is turned: the camera's yaw, or 0 for north-up |
| `PlayerAngle` | float | Degrees clockwise from the top of the window that the player faces |
| `Icons` | array | One row per thing on the map |

Each row of `Icons`:

| Name | Type | |
|---|---|---|
| `Kind` | string | `ally`, `enemy` or `objective` |
| `X`, `Y` | float | dp from the centre of the window, already turned and clamped |
| `bShown` | bool | In range, or an objective |
| `bEdge` | bool | An objective clamped to the rim. Draws the arrow |
| `Angle` | float | Degrees clockwise from up that the arrow points |

The map image is turned and moved under a round `mask-image`. The icons are outside the mask, so only the map costs a render layer.

## 2. Choose where the map image comes from

**Authored art.** The recipe draws `/folio/recipes/art/minimap_terrain.png`, a painted stand-in. Replace it with your own top-down art of the level and change the `src` on the `.minimap-terrain` image. Painted maps suit stylised games and let you leave out clutter.

**A top-down capture.** Point an orthographic scene capture straight down over the play area, capture it once, and register the render target with the document:

```cpp
USceneCaptureComponent2D* Capture = NewObject<USceneCaptureComponent2D>(this);
Capture->ProjectionType = ECameraProjectionMode::Orthographic;
Capture->OrthoWidth = Frame.WorldSize;
Capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
Capture->bCaptureEveryFrame = false;
Capture->bCaptureOnMovement = false;
Capture->TextureTarget = NewObject<UTextureRenderTarget2D>(this);
Capture->TextureTarget->InitAutoFormat(1024, 1024);
Capture->RegisterComponentWithWorld(GetWorld());
// Pitched straight down with no yaw, the image has world +X at the top and +Y to the right.
Capture->SetWorldLocationAndRotation(FVector(Frame.Centre, 20000.f), FRotator(-90.f, 0.f, 0.f));
Capture->CaptureScene();

Document->RegisterTexture(TEXT("hud/minimap"), Capture->TextureTarget);
```

Then point the image at it:

```html
<img class="minimap-terrain" src="folio://hud/minimap" .../>
```

`uipreview` and Studio have no engine, so they draw a placeholder for `folio://hud/minimap`. Put a still of the capture at `UI/art/preview/hud/minimap.png` to preview with it. See [textures the game provides](../images.md#textures-the-game-provides).

Capture again when the level changes in a way the map should show, such as a building going up. A capture every frame costs a full scene render.

## 3. The view model

```cpp
USTRUCT(BlueprintType)
struct FMinimapIcon
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FString Kind;
	UPROPERTY(BlueprintReadOnly) float X = 0.f;
	UPROPERTY(BlueprintReadOnly) float Y = 0.f;
	UPROPERTY(BlueprintReadOnly) bool bShown = false;
	UPROPERTY(BlueprintReadOnly) bool bEdge = false;
	UPROPERTY(BlueprintReadOnly) float Angle = 0.f;
};

UCLASS()
class UMinimapViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) float MapX = 0.f;
	UPROPERTY(BlueprintReadOnly) float MapY = 0.f;
	UPROPERTY(BlueprintReadOnly) float Zoom = 0.9f;
	UPROPERTY(BlueprintReadOnly) float Rotation = 0.f;
	UPROPERTY(BlueprintReadOnly) float PlayerAngle = 0.f;
	UPROPERTY(BlueprintReadOnly) TArray<FMinimapIcon> Icons;
};
```

Host the document the way [floating damage numbers](damage_numbers.md#3-host-the-document) does, binding this model as `minimap`.

## 4. World to map

The map image covers a square of the world. `Frame` says which square, and turns a world location into a pixel on the image:

```cpp
struct FMinimapFrame
{
	/** World X and Y at the middle of the image. */
	FVector2D Centre = FVector2D::ZeroVector;

	/** World units across the image, and pixels across the image. */
	float WorldSize = 40000.f;
	float ImageSize = 1024.f;

	/** Image right is world +Y and image down is world -X, as the capture above sees it. */
	FVector2D ToMap(const FVector& World) const
	{
		const float Scale = ImageSize / WorldSize;
		return FVector2D(ImageSize * 0.5f + (World.Y - Centre.Y) * Scale, ImageSize * 0.5f - (World.X - Centre.X) * Scale);
	}
};
```

For painted art, measure `Centre` and `WorldSize` from two landmarks you can find in both the level and the image.

Each frame, put the player in the middle, then place every icon relative to them. The offset is turned by the same angle as the map, so an icon stays on its spot while the map turns:

```cpp
void UMyHud::UpdateMinimap()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyHud::UpdateMinimap);

	const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Pawn || !Minimap)
	{
		return;
	}

	const FVector2D Player = Frame.ToMap(Pawn->GetActorLocation());
	Minimap->MapX = Player.X;
	Minimap->MapY = Player.Y;
	Minimap->Rotation = bRotateWithCamera ? PC->PlayerCameraManager->GetCameraRotation().Yaw : 0.f;
	Minimap->PlayerAngle = Pawn->GetActorRotation().Yaw - Minimap->Rotation;

	Minimap->Icons.SetNum(Targets.Num());
	for (int32 Index = 0; Index < Targets.Num(); ++Index)
	{
		FMinimapIcon& Icon = Minimap->Icons[Index];
		const AActor* Actor = Targets[Index].Actor.Get();
		Icon.Kind = Targets[Index].Kind;
		Icon.bShown = false;
		if (!Actor)
		{
			continue;
		}

		FVector2D Offset = ((Frame.ToMap(Actor->GetActorLocation()) - Player) * Minimap->Zoom).GetRotated(-Minimap->Rotation);
		const float Distance = Offset.Size();
		const bool bObjective = Icon.Kind == TEXT("objective");

		Icon.bEdge = bObjective && Distance > EdgeRadius;
		Icon.bShown = bObjective || Distance <= EdgeRadius;
		if (Icon.bEdge)
		{
			Offset *= EdgeRadius / Distance;
		}
		Icon.X = Offset.X;
		Icon.Y = Offset.Y;
		Icon.Angle = FMath::RadiansToDegrees(FMath::Atan2(Offset.X, -Offset.Y));
	}
}
```

`Targets` is the game's list of tracked actors, each with its `Kind`. `EdgeRadius` is 104, a little inside the 120dp rim. Keep `Targets` in a stable order: a row of a `data-for` is bound to its index.

## When it goes wrong

- **The map turns the same way as the camera:** `Rotation` must be the camera's yaw. The markup turns the map by minus it.
- **Icons slide across the map while it turns:** the icon offsets are not turned. Rotate them by `-Rotation`, the same angle as the map.
- **East is on the left, or the map is upside down:** `ToMap` does not match the image. For a capture, check its rotation is `(-90, 0, 0)`. For painted art, flip the sign of the axis that is wrong.
- **Icons sit at the right bearing but the wrong distance:** the offset was not multiplied by `Zoom`.
- **The map shows as a square:** the `.minimap-window` lost its `mask-image`. The mask masks the window's children, the image included.
- **A grey placeholder instead of the map in Studio:** expected for `folio://hud/minimap`. Add the preview still from step 2.

## Tune it

- **North-up or turning:** `bRotateWithCamera`. Make it a player option. Players often prefer north-up, and many play better with a turning map.
- **How much it shows:** `Zoom`. Lower shows more of the map.
- **Size:** 240dp across. Change it on `.minimap`, `.minimap-window`, `.minimap-shade`, `.minimap-rim` and `.minimap-rim-inner`, move `.minimap-centre` to half of it, change the `-120dp` in the north marker, and scale `EdgeRadius`.
- **Icons:** the `path-fill` colours on `.minimap-ally`, `.minimap-enemy` and `.minimap-objective`, and the shapes in the `d` attributes. Each kind has its own shape so the map works without colour.
- **The rim pulse:** `minimap-pulse`. Under reduced motion the star only grows.
- **Darker edge:** the second stop of `.minimap-shade`'s gradient.
