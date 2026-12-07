# A settings screen

Video, audio, controls and accessibility on tabs, with sliders, toggles, a dropdown and a segmented choice. Changes preview as the player makes them. Apply saves them, Revert goes back to what was last applied, and leaving with changes pending asks first.

![The accessibility tab: a text size slider, a text speed choice and three toggles, with unsaved-change dots on two tabs and Revert and Apply at the bottom](images/settings.png)

The markup is the `settings.rml` recipe, with a mock in `UI/mock/settings.json`. Open it in Studio from **Library > Recipes**. Your game supplies the values and saves them.

---

## 1. The model

Copy `rcss/recipes/settings.rml` into your `UI/screens/`. The controls write their values straight into the model with `data-value` and `data-checked`, so those properties are `BlueprintReadWrite`:

| Name | Type | |
|---|---|---|
| `DisplayMode` | string | `fullscreen`, `borderless` or `windowed` |
| `Resolution` | string | One of `Resolutions`, such as `1920 x 1080` |
| `bVSync` | bool | |
| `Brightness` | float | 0 to 100 |
| `MasterVolume`, `MusicVolume`, `EffectsVolume`, `SpeechVolume` | float | 0 to 100 |
| `LookSensitivity` | float | 10 to 200, a percentage |
| `bInvertY`, `bInvertX`, `bVibration` | bool | |
| `TextScale` | float | 80 to 200, a percentage of the authored size |
| `TextSpeed` | string | `slow`, `normal`, `fast` or `instant` |
| `bReducedMotion`, `bHighContrast`, `bScreenEffects` | bool | |

The rest are read only:

| Name | Type | |
|---|---|---|
| `Resolutions` | array of string | The dropdown's options |
| `bDirty` | bool | Something differs from what was last applied. Enables Apply and Revert |
| `bVideoDirty`, `bAudioDirty`, `bControlsDirty`, `bAccessDirty` | bool | A dot on that tab |
| `bLeaving` | bool | The player pressed back with changes pending: the dialog is up |

The commands are `Apply`, `Revert`, `Back`, `LeaveApply`, `LeaveDiscard`, `OpenBindings` and `TabChanged(index)`.

The Controls tab has no key list of its own. **Change bindings** calls `OpenBindings`, which opens the screen from [a controls screen](keybinding.md).

## 2. The view model

```cpp
// SettingsViewModel.h
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "SettingsViewModel.generated.h"

UCLASS()
class USettingsViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite, Category = "Settings") FString DisplayMode = TEXT("fullscreen");
	UPROPERTY(BlueprintReadWrite, Category = "Settings") FString Resolution;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") bool bVSync = true;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") float Brightness = 50.f;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") float MasterVolume = 100.f;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") float MusicVolume = 100.f;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") float EffectsVolume = 100.f;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") float SpeechVolume = 100.f;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") float LookSensitivity = 100.f;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") bool bInvertY = false;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") bool bInvertX = false;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") bool bVibration = true;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") float TextScale = 100.f;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") FString TextSpeed = TEXT("normal");
	UPROPERTY(BlueprintReadWrite, Category = "Settings") bool bReducedMotion = false;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") bool bHighContrast = false;
	UPROPERTY(BlueprintReadWrite, Category = "Settings") bool bScreenEffects = true;

	UPROPERTY(BlueprintReadOnly, Category = "Settings") TArray<FString> Resolutions;
	UPROPERTY(BlueprintReadOnly, Category = "Settings") bool bDirty = false;
	UPROPERTY(BlueprintReadOnly, Category = "Settings") bool bVideoDirty = false;
	UPROPERTY(BlueprintReadOnly, Category = "Settings") bool bAudioDirty = false;
	UPROPERTY(BlueprintReadOnly, Category = "Settings") bool bControlsDirty = false;
	UPROPERTY(BlueprintReadOnly, Category = "Settings") bool bAccessDirty = false;
	UPROPERTY(BlueprintReadOnly, Category = "Settings") bool bLeaving = false;

	UFUNCTION(BlueprintCallable, Category = "Settings") void Apply();
	UFUNCTION(BlueprintCallable, Category = "Settings") void Revert();
	UFUNCTION(BlueprintCallable, Category = "Settings") void Back();
	UFUNCTION(BlueprintCallable, Category = "Settings") void LeaveApply();
	UFUNCTION(BlueprintCallable, Category = "Settings") void LeaveDiscard();
	UFUNCTION(BlueprintCallable, Category = "Settings") void OpenBindings();
	UFUNCTION(BlueprintCallable, Category = "Settings") void TabChanged(int32 Index);

	/** Reads the current settings. Call once, before the document loads. */
	void Load();

	/** Updates the dirty flags and previews the pending values. Call every frame the screen is up. */
	void Refresh();

	static constexpr const TCHAR* TabIds[] = { TEXT("tab-video"), TEXT("tab-audio"), TEXT("tab-controls"), TEXT("tab-access") };

	FSimpleDelegate OnClose;
	FSimpleDelegate OnOpenBindings;

	/** An element the screen should focus as soon as it exists. */
	FString PendingFocus;

	int32 ActiveTab = 0;

private:
	static void CopyValues(const USettingsViewModel& From, USettingsViewModel& To);
	bool Differs(std::initializer_list<FName> Names) const;
	void Preview() const;
	void Commit();

	/** The values as last applied, which Revert goes back to. */
	UPROPERTY() TObjectPtr<USettingsViewModel> Applied;
};
```

## 3. Load, preview and apply

The `BlueprintReadWrite` properties are the values, so copying and comparing them is a loop over the class.

```cpp
// SettingsViewModel.cpp
#include "SettingsViewModel.h"

#include "FolioAccessibilityLibrary.h"
#include "GameFramework/GameUserSettings.h"
#include "Kismet/KismetSystemLibrary.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void USettingsViewModel::Load()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SettingsViewModel::Load);

	UGameUserSettings* User = UGameUserSettings::GetGameUserSettings();
	static const TCHAR* Modes[] = { TEXT("fullscreen"), TEXT("borderless"), TEXT("windowed") };
	DisplayMode = Modes[User->GetFullscreenMode()];
	const FIntPoint Size = User->GetScreenResolution();
	Resolution = FString::Printf(TEXT("%d x %d"), Size.X, Size.Y);
	bVSync = User->IsVSyncEnabled();

	TArray<FIntPoint> Sizes;
	UKismetSystemLibrary::GetSupportedFullscreenResolutions(Sizes);
	Resolutions.Reset();
	for (const FIntPoint& Each : Sizes)
	{
		Resolutions.AddUnique(FString::Printf(TEXT("%d x %d"), Each.X, Each.Y));
	}

	TextScale = UFolioAccessibilityLibrary::GetTextScale() * 100.f;
	bReducedMotion = UFolioAccessibilityLibrary::IsReducedMotionOn();
	bHighContrast = UFolioAccessibilityLibrary::IsHighContrastOn();
	bScreenEffects = UFolioAccessibilityLibrary::AreScreenEffectsOn();
	const float Speed = UFolioAccessibilityLibrary::GetTextSpeed();
	TextSpeed = UFolioAccessibilityLibrary::IsInstantTextOn() ? TEXT("instant") : Speed < 0.75f ? TEXT("slow") : Speed > 1.5f ? TEXT("fast") : TEXT("normal");

	// Brightness, volumes and controls come from wherever your game saves them.

	Applied = NewObject<USettingsViewModel>(this);
	CopyValues(*this, *Applied);
}

void USettingsViewModel::CopyValues(const USettingsViewModel& From, USettingsViewModel& To)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SettingsViewModel::CopyValues);

	for (TFieldIterator<FProperty> It(StaticClass()); It; ++It)
	{
		if (It->HasAnyPropertyFlags(CPF_BlueprintVisible) && !It->HasAnyPropertyFlags(CPF_BlueprintReadOnly))
		{
			It->CopyCompleteValue_InContainer(&To, &From);
		}
	}
}

bool USettingsViewModel::Differs(std::initializer_list<FName> Names) const
{
	for (const FName Name : Names)
	{
		const FProperty* Property = GetClass()->FindPropertyByName(Name);
		if (Property && !Property->Identical_InContainer(this, Applied))
		{
			return true;
		}
	}
	return false;
}

void USettingsViewModel::Refresh()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SettingsViewModel::Refresh);

	bVideoDirty = Differs({ TEXT("DisplayMode"), TEXT("Resolution"), TEXT("bVSync"), TEXT("Brightness") });
	bAudioDirty = Differs({ TEXT("MasterVolume"), TEXT("MusicVolume"), TEXT("EffectsVolume"), TEXT("SpeechVolume") });
	bControlsDirty = Differs({ TEXT("LookSensitivity"), TEXT("bInvertY"), TEXT("bInvertX"), TEXT("bVibration") });
	bAccessDirty = Differs({ TEXT("TextScale"), TEXT("TextSpeed"), TEXT("bReducedMotion"), TEXT("bHighContrast"), TEXT("bScreenEffects") });
	bDirty = bVideoDirty || bAudioDirty || bControlsDirty || bAccessDirty;
	Preview();
}

void USettingsViewModel::Preview() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SettingsViewModel::Preview);

	UFolioAccessibilityLibrary::SetTextScale(TextScale / 100.f);
	UFolioAccessibilityLibrary::SetReducedMotion(bReducedMotion);
	UFolioAccessibilityLibrary::SetInstantText(TextSpeed == TEXT("instant"));
	UFolioAccessibilityLibrary::SetTextSpeed(TextSpeed == TEXT("slow") ? 0.5f : TextSpeed == TEXT("fast") ? 2.f : 1.f);

	// These two redraw every open document on each call, so only call them on a change.
	if (UFolioAccessibilityLibrary::IsHighContrastOn() != bHighContrast)
	{
		UFolioAccessibilityLibrary::SetHighContrast(bHighContrast);
	}
	if (UFolioAccessibilityLibrary::AreScreenEffectsOn() != bScreenEffects)
	{
		UFolioAccessibilityLibrary::SetScreenEffects(bScreenEffects);
	}

	// Set your sound mix from the volumes here, so the player hears the change while dragging.
}

void USettingsViewModel::Commit()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SettingsViewModel::Commit);

	UGameUserSettings* User = UGameUserSettings::GetGameUserSettings();
	User->SetFullscreenMode(DisplayMode == TEXT("fullscreen") ? EWindowMode::Fullscreen
		: DisplayMode == TEXT("windowed") ? EWindowMode::Windowed : EWindowMode::WindowedFullscreen);
	FString Width, Height;
	if (Resolution.Split(TEXT(" x "), &Width, &Height))
	{
		User->SetScreenResolution(FIntPoint(FCString::Atoi(*Width), FCString::Atoi(*Height)));
	}
	User->SetVSyncEnabled(bVSync);
	User->ApplySettings(false);

	Preview();
	// Save the rest with your game's settings here, accessibility included.

	CopyValues(*this, *Applied);
}
```

Video waits for **Apply** because a resolution change is disruptive. Accessibility previews at once, and a player who turns on high contrast sees this screen change.

The commands:

```cpp
void USettingsViewModel::Apply()
{
	Commit();
}

void USettingsViewModel::Revert()
{
	CopyValues(*Applied, *this);
}

void USettingsViewModel::Back()
{
	if (bLeaving)
	{
		bLeaving = false;
		PendingFocus = TabIds[ActiveTab];
	}
	else if (bDirty)
	{
		bLeaving = true;
		PendingFocus = TEXT("leave-apply");
	}
	else
	{
		OnClose.ExecuteIfBound();
	}
}

void USettingsViewModel::LeaveApply()
{
	bLeaving = false;
	Commit();
	OnClose.ExecuteIfBound();
}

void USettingsViewModel::LeaveDiscard()
{
	bLeaving = false;
	Revert();
	Preview();
	OnClose.ExecuteIfBound();
}

void USettingsViewModel::OpenBindings()
{
	OnOpenBindings.ExecuteIfBound();
}

void USettingsViewModel::TabChanged(int32 Index)
{
	ActiveTab = Index;
}
```

With the dialog up, `Back` closes the dialog. The pad's back button and Escape both cancel it.

## 4. Host it

A `UUserWidget` with a `UFolioWidget` named `Document` in its designer:

```cpp
// SettingsScreen.h
#pragma once

#include "Blueprint/UserWidget.h"
#include "SettingsScreen.generated.h"

class UFolioWidget;
class USettingsViewModel;

UCLASS()
class USettingsScreen : public UUserWidget
{
	GENERATED_BODY()

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual UWidget* NativeGetDesiredFocusTarget() const override;

private:
	UFUNCTION() void HandleBack();
	UFUNCTION() void HandleKey(FKey Key);

	UPROPERTY(meta = (BindWidget)) TObjectPtr<UFolioWidget> Document;
	UPROPERTY() TObjectPtr<USettingsViewModel> Model;
};
```

```cpp
// SettingsScreen.cpp
#include "SettingsScreen.h"

#include "FolioWidget.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/Elements/ElementTabSet.h"
#include "SettingsViewModel.h"
#include "SFolioCanvas.h"

void USettingsScreen::NativeOnInitialized()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SettingsScreen::NativeOnInitialized);

	Super::NativeOnInitialized();

	Model = NewObject<USettingsViewModel>(this);
	Model->Load();
	Model->OnClose.BindUObject(this, &UUserWidget::RemoveFromParent);
	Document->BindViewModel(TEXT("settings"), Model);

	Document->OnBack.AddDynamic(this, &USettingsScreen::HandleBack);
	Document->ClaimKey(EKeys::Gamepad_LeftShoulder);
	Document->ClaimKey(EKeys::Gamepad_RightShoulder);
	Document->OnUnclaimedKey.AddDynamic(this, &USettingsScreen::HandleKey);
}

UWidget* USettingsScreen::NativeGetDesiredFocusTarget() const
{
	return Document;
}

void USettingsScreen::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SettingsScreen::NativeTick);

	Super::NativeTick(MyGeometry, InDeltaTime);
	Model->Refresh();

	// The dialog is built on the frame after bLeaving changes, and focusing it fails until then.
	if (!Model->PendingFocus.IsEmpty() && Document->FocusElement(Model->PendingFocus))
	{
		Model->PendingFocus.Reset();
	}
}

void USettingsScreen::HandleBack()
{
	Model->Back();
}

void USettingsScreen::HandleKey(FKey Key)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SettingsScreen::HandleKey);

	const int32 Step = Key == EKeys::Gamepad_RightShoulder ? 1 : Key == EKeys::Gamepad_LeftShoulder ? -1 : 0;
	Rml::ElementDocument* Rml = Document->GetCanvas() ? Document->GetCanvas()->GetDocument() : nullptr;
	auto* Tabs = Rml ? rmlui_dynamic_cast<Rml::ElementTabSet*>(Rml->GetElementById("settings-tabs")) : nullptr;
	if (Step == 0 || !Tabs || Model->bLeaving)
	{
		return;
	}

	const int32 Count = Tabs->GetNumTabs();
	Tabs->SetActiveTab((Tabs->GetActiveTab() + Step + Count) % Count);
	Document->FocusElement(USettingsViewModel::TabIds[Tabs->GetActiveTab()]);
}
```

The shoulder buttons move focus through the tab order unless the screen claims them, and a claimed key arrives at `OnUnclaimedKey`. `SetActiveTab` is RmlUi's, so add `RmlUiLibrary` to your module's dependencies. See [switching tabs](../form_controls.md#switching-tabs).

## When it goes wrong

- **A toggle shows off in the preview when its mock value is true:** the toggle lost its `value="1"`. The preview's mock returns bools as the text `1`, and `data-checked` compares that text with the value.
- **A slider or toggle does not move in the game:** its property is `BlueprintReadOnly`. A control writes its value back and needs `BlueprintReadWrite`. The log names the field when the document opens.
- **Apply and Revert stay greyed out:** `Refresh` is not running. Call it every frame the screen is up.
- **Up from the top of a page lands on the wrong tab:** a new first row lost its `settings-up-video`, `settings-up-audio`, `settings-up-controls` or `settings-up-access` class, which sends up to that page's own tab.
- **Pressing back with changes pending leaves focus behind the dialog:** `PendingFocus` is not being consumed. The dialog only exists from the next frame. Keep calling `FocusElement` until it returns true.
- **The shoulder buttons jump focus between controls instead of switching tabs:** the keys were not claimed and arrived as Tab and Shift+Tab.
- **Every open document redraws every frame while the screen is up:** `SetHighContrast` or `SetScreenEffects` is being called each frame. Call them only when the value changes, as `Preview` does.
- **Accessibility settings are back to default on the next launch:** Folio does not save them. Save them with your other settings and set them again at startup.

## Tune it

- **Rows:** a row is a `.setting` holding a `.setting-label` and one control. The label column is a fixed 40% so every control starts at the same x, which is what lets down find the control below.
- **Which settings preview live:** move a group between `Preview` and `Commit`.
- **Text speed values:** the 0.5 and 2 in `Preview`.
- **The dropdown's look:** the `select` rules in the recipe. RmlUi builds its parts, `selectvalue`, `selectarrow` and `selectbox`, and the library does not style them.
- **The dialog's default:** `PendingFocus` in `Back`. It is Apply, which saves what the player was looking at.
- **Opening on the last tab used:** store `ActiveTab` and call `SetActiveTab` before the first frame.
