# Build from source

Builds Folio and Folio Studio from a checkout, on Windows, macOS or Linux. On Windows you can [download both prebuilt](download.md) instead.

You need an Unreal 5.8 or 5.9 project that already builds, and:

- **Windows:** Visual Studio 2022 with the C++ desktop workload, and [Git for Windows](https://gitforwindows.org/) for Git Bash. Folio finds the CMake and Ninja that ship with Visual Studio.
- **macOS:** Xcode, plus CMake and Ninja (`brew install cmake ninja`).
- **Linux:** the engine's own toolchain, which the engine's `Setup.sh` installs, plus CMake and Ninja.
- **Folio Studio:** [Node](https://nodejs.org) 20 or newer.

macOS and Linux are beta; see [platform support](overview.md#platform-support).

## 1. Put Folio in the project

Clone or copy Folio to:

```
<YourProject>/Plugins/Folio/
```

## 2. Build the libraries Folio needs

Folio compiles RmlUi and msdfgen from source against your engine's toolchain. This is a one-off. On Windows, run it from a Git Bash prompt:

```bash
cd <YourProject>/Plugins/Folio
./scripts/build_ue_libs.sh
```

A cold run takes a few minutes and clones dependencies. Skip it and the project fails to build with a message telling you to run it.

The engine comes from your `.uproject`'s `EngineAssociation`. If that cannot be resolved, pass it:

```bash
./scripts/build_ue_libs.sh --engine-dir "Z:/Epic Games/Src/5.8/Engine"
```

## 3. Enable the plugin and build

Add Folio to your `.uproject`:

```json
{
	"Name": "Folio",
	"Enabled": true
}
```

Then build your editor target. [Hello world](hello_world.md#3-write-a-document) puts your first document on screen.

## 4. Run Folio Studio

```bash
./scripts/studio.sh
```

The first run installs dependencies and takes a minute. [Running it from a checkout](studio.md#run-it-from-a-checkout) covers shortcuts and updating.

## If it goes wrong

**A Git Bash window opens and closes straight away.** The script was opened from Explorer, PowerShell or cmd, which gives it a window of its own. It waits for Enter before closing so the error can be read. Run it from a Git Bash prompt to keep the output.

**The editor build fails with unresolved `__std_rotate`, `__std_find_not_ch_1` or similar from `rmlui.lib`.** The libraries were built with a different MSVC toolset than Unreal's. The script uses the toolset UnrealBuildTool picks by default and does not read `CompilerVersion` from `BuildConfiguration.xml`. Rerun it with `--toolset <version>`, using the `MSVC\<version>` folder named on the `Using Visual Studio ... toolchain` line in UBT's log.

**The build says RmlUi was built without the patches now in `patches/RmlUi`.** A pull changed the patches. Run `./scripts/build_ue_libs.sh` again.
