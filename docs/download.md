# Download Folio and Folio Studio

On Windows you can use Folio and Folio Studio without building anything. Both are on the [latest release](https://github.com/Fogspire/Folio/releases/latest) page, as zips.

## Folio Studio

1. Download `FolioStudio_<version>_Win64.zip` from the [latest release](https://github.com/Fogspire/Folio/releases/latest).
2. Unzip it anywhere, for example into your Documents folder.
3. Open `Folio Studio.exe` in the unzipped folder.
4. Choose **File > Open Project…** and pick your game's project folder, the one with the `UI` folder in it.
5. Choose **File > Create Shortcuts** to add Folio Studio to the desktop and the Start menu.

[Folio Studio](studio.md) shows what to do next.

## Folio in Unreal

If your team's project already has Folio in its `Plugins` folder, skip this.

1. Download the zip for your engine from the [latest release](https://github.com/Fogspire/Folio/releases/latest): `Folio_<version>_UE5.8_Win64.zip` or `Folio_<version>_UE5.9_Win64.zip`.
2. Unzip it into `<YourProject>/Plugins/Folio/`.
3. Open the project in Unreal, choose **Edit > Plugins**, turn on **Folio**, and restart the editor.

[Hello world](hello_world.md#3-write-a-document) puts your first document on screen. Packaging a game compiles Folio, so the person who packages needs Visual Studio.

## If it goes wrong

- **Windows says it protected your PC when you open Folio Studio.** The download is not code-signed. Choose **More info**, then **Run anyway**.
- **Files says there are no documents.** The project you opened has no `UI` folder. Choose **File > Open Project…** and pick the folder that has one.
- **Unreal says the Folio modules are missing or were built with a different engine version.** The zip is for a different Unreal version. Download the one whose name matches your engine, such as `UE5.8`.
- **You are on macOS or Linux.** There are no prebuilt downloads. Follow [build from source](build_from_source.md).
