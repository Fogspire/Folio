# Working with a UI artist

Your UI artist builds the screens that ship, and a programmer connects each one to the game once. Nobody rebuilds a mockup by hand, because the `.rml` and `.rcss` files the artist edits are the ones the game loads.

The two of you meet at one file per screen: a schema listing the values the screen shows and the commands it calls. The artist builds against it with sample data, and the programmer generates C++ from it.

## Set it up

1. **Agree on each screen's schema.** For a HUD that might be `Health`, `MaxHealth`, `Ammo` and a `Reload` command. In [Folio Studio](studio.md), open **Data** and create a schema for the model. Studio saves it as `UI/schema/<model>.json` and writes sample data to `UI/mock/<model>.json`. The format is in [generating a view model](view_models.md#from-a-schema-instead).
2. **The artist builds the screen in Studio.** The canvas uses the game's renderer and shows the screen with the sample data. Studio flags any binding the schema does not have. Artists who work with an AI agent should hand it [AGENTS.md](../AGENTS.md) first.
3. **The programmer generates the C++ base class** from the schema, derives the real view model from it, fills it from gameplay and binds it:

   ```bash
   ./scripts/viewmodel.sh --schema UI/schema/hud.json \
       --out Source/MyGame/UI/Generated/HudModelBase.h --api MYGAME_API
   ```

   See [generating a view model](view_models.md#from-a-schema-instead) for the class to derive and the `BindViewModel` call.
4. **The artist keeps iterating.** With the game running in the editor, saving a document in Studio reloads it there with live data.

The artist only needs the programmer again when a screen needs a new value or command. Add it to the schema, regenerate the base class and implement it.

A Blueprint can be the view model instead. Give it variables named as in the schema, and functions or custom events named as its commands, then bind it with the **Bind View Model** node. Skip step 3, which generates C++ only. Folio re-reads a plain Blueprint's values every frame. A Blueprint derived from `MVVMViewModelBase`, with **Field Notify** set on its variables, updates only on a change.

If the game already has view model classes, skip step 1: play the screens once in the Unreal editor and choose **Folio > Export View Model Schemas**. That writes a schema for each class that was bound.

## If something is wrong

| What you see | What to do |
|---|---|
| A binding is flagged in Studio | The name is not in the schema. Fix the typo, or add it to the schema and regenerate the base class. |
| The canvas shows the screen with no data | The model has no mock. Open **Data** and create a schema or a mock. |
| An edit to `UI/mock/<model>.json` does not show in the running game | Mock data does not hot reload in the engine. Reopen the document. |
| A magenta box with a name across it | The art does not exist yet. `ASSETS_WANTED.md` lists each missing sprite with the size it was drawn at. See [images and sprites](images.md). |
| A build step should catch mismatches | Run `viewmodel.sh` with `--strict`. It fails when the schema and its documents disagree. |
