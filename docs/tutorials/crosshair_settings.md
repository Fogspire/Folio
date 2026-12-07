# Crosshair settings and share codes

This screen lets the player edit the crosshair from [the crosshair tutorial](crosshair.md) and watch it change in a live preview. Hip fire and aiming have separate settings, and each weapon can draw its own reticle or the player's. Players can apply presets and share their crosshair as a code. It works with a gamepad as well as a keyboard and mouse.

![The crosshair settings screen: colour swatches, outline, dot and line settings on the left, and a magnified preview over a sky with motion, target, backdrop, zoom, preset and share code controls on the right](images/crosshair_settings.png)

The markup is the `crosshair_settings.rml` recipe, with a mock in `UI/mock/crosshair_settings.json`. In the preview tool the controls work on the mock. You can try the screen before writing any C++.

---

## 1. Put the screen in your game

Copy `rcss/recipes/crosshair_settings.rml` into your `UI/screens/`. The reticle in its preview is the one from `crosshair.rml` without reload ticks and hit markers. When you change one, change the other to match.

The model binds the profile fields from `crosshair.rml`, plus these:

| Name | Type | |
|---|---|---|
| `Editing` | string | The page: `hip`, `aim` or `weapons` |
| `Move`, `Fire` | float | The preview's error in dp, set by the **Motion** control |
| `Motion`, `Target`, `Backdrop`, `Zoom` | string | The preview controls' state |
| `Motif`, `bLines` | string, bool | The preview's weapon reticle, set when a weapon row is focused |
| `Code` | string | The share code |
| `CodeNote` | string | What the last copy or paste did. It is read out when it changes |
| `Presets` | array | Rows with a `Name` |
| `Weapons` | array | One row per weapon, as `FCrosshairWeaponRow` below |

The commands it calls:

| Command | When |
|---|---|
| `Edited()` | Any control in the list changed |
| `SwitchProfile(page)` | A page tab was picked |
| `StepWeapon(row, key)` | A weapon row got left, right or a click |
| `ApplyPreset(row)` | A preset was picked |
| `CopyCode()`, `PasteCode()` | The share code buttons |
| `CodeEdited(enter)` | The share code field changed. `enter` is true when Enter was pressed |

## 2. The settings model

The model derives from `UCrosshairLook`, and the sliders write straight into its profile fields. While the screen is up, `Settings` is the player's crosshair.

```cpp
// CrosshairSettingsModel.h
#pragma once

#include "CrosshairModel.h"
#include "CrosshairSettingsModel.generated.h"

USTRUCT(BlueprintType)
struct FCrosshairPresetRow
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FText Name;
	UPROPERTY() FString Code;
};

USTRUCT(BlueprintType)
struct FCrosshairWeaponRow
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FText Name;
	UPROPERTY(BlueprintReadOnly) FText MotifName;
	UPROPERTY(BlueprintReadOnly) FText ChoiceName;
	UPROPERTY(BlueprintReadOnly) FString Motif;
	UPROPERTY(BlueprintReadOnly) bool bLines = true;
};

UCLASS()
class UCrosshairSettingsModel : public UCrosshairLook
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite) FString Editing = TEXT("hip");
	UPROPERTY(BlueprintReadWrite) float Move = 0.f;
	UPROPERTY(BlueprintReadWrite) float Fire = 0.f;
	UPROPERTY(BlueprintReadWrite) FString Motion = TEXT("still");
	UPROPERTY(BlueprintReadWrite) FString Target = TEXT("none");
	UPROPERTY(BlueprintReadWrite) FString Backdrop = TEXT("sky");
	UPROPERTY(BlueprintReadWrite) FString Zoom = TEXT("x3");
	UPROPERTY(BlueprintReadWrite) FString Motif = TEXT("none");
	UPROPERTY(BlueprintReadWrite) bool bLines = true;
	UPROPERTY(BlueprintReadWrite) FString Code;
	UPROPERTY(BlueprintReadOnly) FString CodeNote;
	UPROPERTY(BlueprintReadOnly) TArray<FCrosshairPresetRow> Presets;
	UPROPERTY(BlueprintReadOnly) TArray<FCrosshairWeaponRow> Weapons;

	FCrosshairSettings Settings;

	void Open(const FCrosshairSettings& InSettings, const TArray<FCrosshairWeapon>& InWeapons);

	UFUNCTION(BlueprintCallable) void Edited();
	UFUNCTION(BlueprintCallable) void SwitchProfile(const FString& Page);
	UFUNCTION(BlueprintCallable) void StepWeapon(int32 Row, int32 Key);
	UFUNCTION(BlueprintCallable) void ApplyPreset(int32 Row);
	UFUNCTION(BlueprintCallable) void CopyCode();
	UFUNCTION(BlueprintCallable) void PasteCode();
	UFUNCTION(BlueprintCallable) void CodeEdited(bool bEnter);

private:
	FCrosshairProfile& Current() { return Editing == TEXT("aim") ? Settings.Aim : Settings.Hip; }
	void Load();
	void Import(const FString& Text);

	TArray<FCrosshairWeapon> WeaponDefs;
};
```

`Load` puts the page's profile into the fields and rebuilds the weapon rows and the code. Each command changes `Settings` and calls it.

```cpp
// CrosshairSettingsModel.cpp
#include "CrosshairSettingsModel.h"

#include "CrosshairCodec.h"
#include "HAL/PlatformApplicationMisc.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#define LOCTEXT_NAMESPACE "Crosshair"

namespace
{
	FText MotifName(ECrosshairMotif Motif)
	{
		switch (Motif)
		{
		case ECrosshairMotif::Brackets:  return LOCTEXT("Brackets", "Brackets");
		case ECrosshairMotif::Ring:      return LOCTEXT("Ring", "Ring");
		case ECrosshairMotif::Precision: return LOCTEXT("Precision", "Precision");
		default:                         return LOCTEXT("Lines", "Lines");
		}
	}

	void AddPreset(TArray<FCrosshairPresetRow>& Rows, const FText& Name, const TCHAR* Code)
	{
		FCrosshairPresetRow& Row = Rows.AddDefaulted_GetRef();
		Row.Name = Name;
		Row.Code = Code;
	}

	FText ChoiceName(ECrosshairChoice Choice)
	{
		switch (Choice)
		{
		case ECrosshairChoice::Mine: return LOCTEXT("Mine", "My crosshair");
		case ECrosshairChoice::Both: return LOCTEXT("Both", "Both");
		default:                     return LOCTEXT("Weapon", "Weapon reticle");
		}
	}
}

void UCrosshairSettingsModel::Open(const FCrosshairSettings& InSettings, const TArray<FCrosshairWeapon>& InWeapons)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairSettingsModel::Open);

	Settings = InSettings;
	WeaponDefs = InWeapons;

	// A preset is a share code. It sets the shape of the page being edited and keeps the player's colour.
	Presets.Reset();
	AddPreset(Presets, LOCTEXT("Default", "Default"), TEXT("XH1"));
	AddPreset(Presets, LOCTEXT("Dot", "Dot"), TEXT("XH1;h.d=1;h.ds=3;h.i=0;h.o=0"));
	AddPreset(Presets, LOCTEXT("Tight", "Tight"), TEXT("XH1;h.il=4;h.ig=2;h.o=0"));
	AddPreset(Presets, LOCTEXT("Dynamic", "Dynamic"), TEXT("XH1;h.im=1;h.if=1;h.og=12"));

	Editing = TEXT("hip");
	Load();
}

void UCrosshairSettingsModel::Load()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairSettingsModel::Load);

	SetLook(Current(), Settings);

	Weapons.SetNum(WeaponDefs.Num());
	for (int32 Index = 0; Index < WeaponDefs.Num(); ++Index)
	{
		const FCrosshairWeapon& Def = WeaponDefs[Index];
		const ECrosshairChoice* Found = Settings.Weapons.Find(Def.Id);
		const ECrosshairChoice Choice = Found ? *Found : ECrosshairChoice::Weapon;

		FCrosshairWeaponRow& Row = Weapons[Index];
		Row.Name = Def.Name;
		Row.MotifName = MotifName(Def.Motif);
		Row.ChoiceName = ChoiceName(Choice);
		ECrosshairMotif Motif = ECrosshairMotif::None;
		Crosshair::Resolve(Def, Choice, Motif, Row.bLines);
		Row.Motif = Crosshair::ToToken(Motif);
	}

	Code = CrosshairCodec::Export(Settings);
}

void UCrosshairSettingsModel::Edited()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairSettingsModel::Edited);

	// A colour typed into the hex field waits until all seven characters are there.
	FCrosshairProfile Look = GetLook();
	if (Editing == TEXT("weapons") || !CrosshairCodec::IsColor(Look.Color) || !CrosshairCodec::IsColor(EnemyColor))
	{
		return;
	}

	Current() = Look;
	Settings.bEnemyColor = bEnemyColor;
	Settings.EnemyColor = EnemyColor;
	Code = CrosshairCodec::Export(Settings);
}

void UCrosshairSettingsModel::SwitchProfile(const FString& Page)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairSettingsModel::SwitchProfile);

	Editing = Page;
	Load();
}

void UCrosshairSettingsModel::StepWeapon(int32 Row, int32 Key)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairSettingsModel::StepWeapon);

	// RmlUi's key identifiers: 90 is left and 92 is right. A click arrives as 0 and steps forward.
	const int32 Step = Key == 90 ? -1 : (Key == 92 || Key == 0) ? 1 : 0;
	if (Step == 0 || !WeaponDefs.IsValidIndex(Row))
	{
		return;
	}

	const FName Id = WeaponDefs[Row].Id;
	const ECrosshairChoice* Found = Settings.Weapons.Find(Id);
	const int32 Next = ((Found ? static_cast<int32>(*Found) : 0) + Step + 3) % 3;
	if (Next == 0)
	{
		Settings.Weapons.Remove(Id);
	}
	else
	{
		Settings.Weapons.Add(Id, static_cast<ECrosshairChoice>(Next));
	}

	Load();
	Motif = Weapons[Row].Motif;
	bLines = Weapons[Row].bLines;
}

void UCrosshairSettingsModel::ApplyPreset(int32 Row)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairSettingsModel::ApplyPreset);

	FCrosshairSettings Preset;
	if (!Presets.IsValidIndex(Row) || !CrosshairCodec::Import(Presets[Row].Code, Preset))
	{
		return;
	}

	FCrosshairProfile& Profile = Current();
	const FString KeptColor = Profile.Color;
	Profile = Preset.Hip;
	Profile.Color = KeptColor;
	Load();
}

void UCrosshairSettingsModel::CopyCode()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairSettingsModel::CopyCode);

	FPlatformApplicationMisc::ClipboardCopy(*Code);
	CodeNote = LOCTEXT("Copied", "Copied. Paste it anywhere to share your crosshair.").ToString();
}

void UCrosshairSettingsModel::PasteCode()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairSettingsModel::PasteCode);

	FString Text;
	FPlatformApplicationMisc::ClipboardPaste(Text);
	Import(Text);
}

void UCrosshairSettingsModel::CodeEdited(bool bEnter)
{
	if (bEnter)
	{
		Import(Code);
	}
}

void UCrosshairSettingsModel::Import(const FString& Text)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairSettingsModel::Import);

	FCrosshairSettings Imported;
	if (!CrosshairCodec::Import(Text, Imported))
	{
		CodeNote = LOCTEXT("NotACode", "That isn't a crosshair code.").ToString();
		return;
	}

	Settings = Imported;
	Load();
	CodeNote = LOCTEXT("Imported", "Crosshair imported.").ToString();
}

#undef LOCTEXT_NAMESPACE
```

The clipboard needs `ApplicationCore` in your `Build.cs`. Consoles have no clipboard, so hide **Copy** and **Paste** there and let players type the code.

## 3. Open and close the screen

Open it from your pause menu like any other screen, with the player's settings and your game's list of weapons. Back saves and closes.

```cpp
void AMyHud::OpenCrosshairSettings()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyHud::OpenCrosshairSettings);

	Crosshair = PlayerOwner->FindComponentByClass<UCrosshairComponent>();
	SettingsModel = NewObject<UCrosshairSettingsModel>(this);
	SettingsModel->Open(Crosshair->GetSettings(), AllWeaponCrosshairs);

	SettingsDocument = NewObject<UFolioWidget>(this);
	SettingsDocument->DocumentPath = TEXT("UI/screens/crosshair_settings.rml");
	SettingsDocument->BindViewModel(TEXT("crosshair_settings"), SettingsModel);
	SettingsDocument->OnBack.AddDynamic(this, &AMyHud::CloseCrosshairSettings);

	SettingsWidget = SettingsDocument->TakeWidget();
	GetWorld()->GetGameViewport()->AddViewportWidgetContent(SettingsWidget.ToSharedRef(), 20);
	SettingsDocument->TakeFocus();
}

void AMyHud::CloseCrosshairSettings()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyHud::CloseCrosshairSettings);

	Crosshair->ApplySettings(SettingsModel->Settings);
	UCrosshairSave::SaveSettings(SettingsModel->Settings);
	GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(SettingsWidget.ToSharedRef());
	SettingsWidget.Reset();
}
```

`CloseCrosshairSettings` is a `UFUNCTION()`, because `OnBack` is a dynamic delegate. If your menus use CommonUI, see [hosting a document](../hosting.md) for the focus target.

## 4. Share codes

A share code is the player's crosshair on one line. It lists only what differs from the defaults, and a lightly tuned crosshair has a short code:

```text
XH1;h.c=3cff8c;h.d=1;a.ds=4;g.ec=ff5fd2;w.Shotgun=both
```

`XH1` is the format version. Each field after it is `scope.key=value`:

| Scope | Means |
|---|---|
| `h`, `a` | The hip fire and aiming profiles |
| `g` | Global: `e` turns the enemy colour on or off, `ec` is the enemy colour |
| `w` | A weapon, by its `Id`. The value is `weapon`, `mine` or `both` |

The keys inside a profile:

| Key | Field | Key | Field |
|---|---|---|---|
| `c` | Colour | `s` | Size |
| `b` | Outline on | `ba` | Outline opacity |
| `bt` | Outline thickness | `d` | Dot on |
| `da` | Dot opacity | `ds` | Dot size |
| `i` | Inner lines on | `ia` | Inner line opacity |
| `il` | Inner line length | `it` | Inner line thickness |
| `ig` | Inner line gap | `im` | Inner movement error |
| `if` | Inner firing error | `o`... | The outer lines, with the same second letters |

The importer skips a key it doesn't know. A code from a newer build then loads what this build understands. Numbers are clamped to the slider ranges, because a code can come from anyone.

```cpp
// CrosshairCodec.h
#pragma once

#include "CrosshairTypes.h"

namespace CrosshairCodec
{
	FString Export(const FCrosshairSettings& Settings);

	/** False, with OutSettings untouched, when the text is not a crosshair code. */
	bool Import(const FString& Code, FCrosshairSettings& OutSettings);

	/** `#rrggbb`, which is the only form the document's swatches and colours compare against. */
	bool IsColor(const FString& Color);
}
```

```cpp
// CrosshairCodec.cpp
#include "CrosshairCodec.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
	const TCHAR* Version = TEXT("XH1");

	/** The keys are the format: rename a property freely, but never a key. */
	struct FNumberField { const TCHAR* Key; float FCrosshairProfile::* Member; float Min; float Max; };
	struct FFlagField { const TCHAR* Key; bool FCrosshairProfile::* Member; };

	const FNumberField Numbers[] = {
		{ TEXT("s"),  &FCrosshairProfile::Scale, 0.5f, 3.f },
		{ TEXT("ba"), &FCrosshairProfile::OutlineOpacity, 0.f, 1.f },
		{ TEXT("bt"), &FCrosshairProfile::OutlineThickness, 0.5f, 3.f },
		{ TEXT("da"), &FCrosshairProfile::DotOpacity, 0.f, 1.f },
		{ TEXT("ds"), &FCrosshairProfile::DotSize, 1.f, 8.f },
		{ TEXT("ia"), &FCrosshairProfile::InnerOpacity, 0.f, 1.f },
		{ TEXT("il"), &FCrosshairProfile::InnerLength, 0.f, 20.f },
		{ TEXT("it"), &FCrosshairProfile::InnerThickness, 0.5f, 10.f },
		{ TEXT("ig"), &FCrosshairProfile::InnerOffset, 0.f, 20.f },
		{ TEXT("im"), &FCrosshairProfile::InnerMoveMult, 0.f, 3.f },
		{ TEXT("if"), &FCrosshairProfile::InnerFireMult, 0.f, 3.f },
		{ TEXT("oa"), &FCrosshairProfile::OuterOpacity, 0.f, 1.f },
		{ TEXT("ol"), &FCrosshairProfile::OuterLength, 0.f, 20.f },
		{ TEXT("ot"), &FCrosshairProfile::OuterThickness, 0.5f, 10.f },
		{ TEXT("og"), &FCrosshairProfile::OuterOffset, 0.f, 40.f },
		{ TEXT("om"), &FCrosshairProfile::OuterMoveMult, 0.f, 3.f },
		{ TEXT("of"), &FCrosshairProfile::OuterFireMult, 0.f, 3.f },
	};

	const FFlagField Flags[] = {
		{ TEXT("b"), &FCrosshairProfile::bOutline },
		{ TEXT("d"), &FCrosshairProfile::bDot },
		{ TEXT("i"), &FCrosshairProfile::bInner },
		{ TEXT("o"), &FCrosshairProfile::bOuter },
	};

	const TCHAR* Choices[] = { TEXT("weapon"), TEXT("mine"), TEXT("both") };

	void ExportProfile(const TCHAR* Scope, const FCrosshairProfile& Profile, const FCrosshairProfile& Default, TArray<FString>& Out)
	{
		if (Profile.Color != Default.Color)
		{
			Out.Add(FString::Printf(TEXT("%s.c=%s"), Scope, *Profile.Color.RightChop(1)));
		}
		for (const FNumberField& Field : Numbers)
		{
			// Compared as written, so 0.8 and 0.80000001 are the same setting.
			const FString Value = FString::SanitizeFloat(Profile.*Field.Member, 0);
			if (Value != FString::SanitizeFloat(Default.*Field.Member, 0))
			{
				Out.Add(FString::Printf(TEXT("%s.%s=%s"), Scope, Field.Key, *Value));
			}
		}
		for (const FFlagField& Field : Flags)
		{
			if (Profile.*Field.Member != Default.*Field.Member)
			{
				Out.Add(FString::Printf(TEXT("%s.%s=%d"), Scope, Field.Key, Profile.*Field.Member ? 1 : 0));
			}
		}
	}

	void ImportField(FCrosshairProfile& Profile, const FString& Key, const FString& Value)
	{
		if (Key == TEXT("c"))
		{
			const FString Color = TEXT("#") + Value.ToLower();
			if (CrosshairCodec::IsColor(Color))
			{
				Profile.Color = Color;
			}
			return;
		}
		for (const FNumberField& Field : Numbers)
		{
			if (Key == Field.Key)
			{
				Profile.*Field.Member = FMath::Clamp(FCString::Atof(*Value), Field.Min, Field.Max);
				return;
			}
		}
		for (const FFlagField& Field : Flags)
		{
			if (Key == Field.Key)
			{
				Profile.*Field.Member = Value == TEXT("1");
				return;
			}
		}
	}
}

bool CrosshairCodec::IsColor(const FString& Color)
{
	if (Color.Len() != 7 || Color[0] != TEXT('#'))
	{
		return false;
	}
	for (int32 Index = 1; Index < 7; ++Index)
	{
		if (!FChar::IsHexDigit(Color[Index]))
		{
			return false;
		}
	}
	return true;
}

FString CrosshairCodec::Export(const FCrosshairSettings& Settings)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairCodec::Export);

	const FCrosshairSettings Defaults;
	TArray<FString> Parts = { Version };
	ExportProfile(TEXT("h"), Settings.Hip, Defaults.Hip, Parts);
	ExportProfile(TEXT("a"), Settings.Aim, Defaults.Aim, Parts);

	if (Settings.bEnemyColor != Defaults.bEnemyColor)
	{
		Parts.Add(Settings.bEnemyColor ? TEXT("g.e=1") : TEXT("g.e=0"));
	}
	if (Settings.EnemyColor != Defaults.EnemyColor)
	{
		Parts.Add(TEXT("g.ec=") + Settings.EnemyColor.RightChop(1));
	}
	for (const TPair<FName, ECrosshairChoice>& Weapon : Settings.Weapons)
	{
		Parts.Add(FString::Printf(TEXT("w.%s=%s"), *Weapon.Key.ToString(), Choices[static_cast<int32>(Weapon.Value)]));
	}
	return FString::Join(Parts, TEXT(";"));
}

bool CrosshairCodec::Import(const FString& Code, FCrosshairSettings& OutSettings)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairCodec::Import);

	TArray<FString> Parts;
	Code.TrimStartAndEnd().ParseIntoArray(Parts, TEXT(";"));
	if (Parts.IsEmpty() || Parts[0] != Version)
	{
		return false;
	}

	FCrosshairSettings Settings;
	for (int32 Index = 1; Index < Parts.Num(); ++Index)
	{
		FString Field, Value, Scope, Key;
		if (!Parts[Index].Split(TEXT("="), &Field, &Value) || !Field.Split(TEXT("."), &Scope, &Key))
		{
			continue;
		}

		if (Scope == TEXT("h") || Scope == TEXT("a"))
		{
			ImportField(Scope == TEXT("h") ? Settings.Hip : Settings.Aim, Key, Value);
		}
		else if (Scope == TEXT("g") && Key == TEXT("e"))
		{
			Settings.bEnemyColor = Value == TEXT("1");
		}
		else if (Scope == TEXT("g") && Key == TEXT("ec") && IsColor(TEXT("#") + Value.ToLower()))
		{
			Settings.EnemyColor = TEXT("#") + Value.ToLower();
		}
		else if (Scope == TEXT("w"))
		{
			for (int32 Choice = 0; Choice < UE_ARRAY_COUNT(Choices); ++Choice)
			{
				if (Value == Choices[Choice])
				{
					Settings.Weapons.Add(FName(*Key), static_cast<ECrosshairChoice>(Choice));
				}
			}
		}
	}

	OutSettings = MoveTemp(Settings);
	return true;
}
```

`FString` compares without case, so `xh1;H.C=3CFF8C` reads the same as the lowercase code.

## 5. Save it

Save the share code rather than the struct. A save written by an older build then loads like an old code: fields it lacks keep their defaults, and fields this build doesn't know are skipped.

```cpp
// CrosshairSave.h
#pragma once

#include "CrosshairCodec.h"
#include "GameFramework/SaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "CrosshairSave.generated.h"

UCLASS()
class UCrosshairSave : public USaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY() FString Code;

	static FCrosshairSettings LoadSettings()
	{
		FCrosshairSettings Settings;
		if (const UCrosshairSave* Save = Cast<UCrosshairSave>(UGameplayStatics::LoadGameFromSlot(TEXT("Crosshair"), 0)))
		{
			CrosshairCodec::Import(Save->Code, Settings);
		}
		return Settings;
	}

	static void SaveSettings(const FCrosshairSettings& Settings)
	{
		UCrosshairSave* Save = NewObject<UCrosshairSave>();
		Save->Code = CrosshairCodec::Export(Settings);
		UGameplayStatics::SaveGameToSlot(Save, TEXT("Crosshair"), 0);
	}
};
```

The crosshair component calls `LoadSettings` in `BeginPlay`. Use the local player's index instead of `0` if more than one player shares the machine.

## When it goes wrong

- **A slider moves but the preview and the code don't change:** the field is `BlueprintReadOnly` and the slider can't write it. The log names the field when the screen opens.
- **The preview changes but the HUD keeps the old crosshair:** nothing called `ApplySettings` on close. `OnBack` fires for Escape and the pad's back button. A close button has to call `CloseCrosshairSettings` itself.
- **Hip fire and aiming show the same values:** `SwitchProfile` is not bound. The tabs still switch pages, because `data-checked` writes `Editing` itself.
- **Focus can't get into or out of the list with a pad:** the list scrolls, and a direction press searches only inside the scroll container it starts in. The recipe crosses it by id (`#xs-hip`, `#xs-sw-first`, `#xs-w-first`, `#pv-still`). Keep those ids if you restructure the list.
- **A typed colour makes the crosshair vanish:** the preview reads the field as it is typed, and `#3cf` is not yet the colour the player meant. `Edited` ignores it until it is `#rrggbb`.
- **A pasted code from a friend changes nothing:** it does not start with `XH1`, and `CodeNote` says so. Chat apps sometimes add a space or a line break at the ends, which `Import` trims.
- **In the preview tool, a toggle unchecks itself or a number joins onto another:** the mock stores what a control writes back as text. The recipe works around it with `value="1"` on its checkboxes and by never adding two fields with `+`. Keep both if you edit the reticle.

## Tune it

- **Swatches:** the `.sw-*` classes and the `Color = '#...'` in each swatch's click. Keep them lowercase, as the codec writes them.
- **Slider ranges:** the attributes on each `<input type="range">`, and the matching `Min` and `Max` in the codec's `Numbers` table.
- **Presets:** the codes in `Open`. Write one by tuning a crosshair on the screen and copying its code.
- **The preview's error:** the `Move = 12` and `Fire = 16` in the **Motion** control's clicks. To show the error moving, set `Move` and `Fire` from a timer in C++ while `Motion` is `moving` or `firing`.
- **Backdrops:** the gradients in the `.crosshair-settings-preview` rules. Use a screenshot of your own game with `decorator: image(...)` to judge the crosshair against the real thing.
- **More profiles:** a sniper scope or a vehicle profile is another `FCrosshairProfile` in `FCrosshairSettings`, another scope letter in the codec, another tab, and another case in `Current()` and in the component's `Refresh`.
