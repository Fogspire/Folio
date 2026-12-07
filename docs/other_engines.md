# Hosting Folio in another engine

**Other engines are unsupported.** This page is a starting point for embedding Folio's portable core in an engine that is not Unreal. It is not a shipped integration, and it is not tested between releases.

You end up with a Folio document drawn by your engine's own renderer and answering the mouse. Godot is the worked example.

![The lcd_terminal example drawn in Godot 4.6: the Atrium Console panel with sharp text, a gradient Connect button, rounded fields and a Files window with a soft shadow](images/godot_host.png)

## What you get and what you do not

The core is RmlUi with Folio's patches, plus `Source/FolioCore`: the distance-field font engine, shaping, the decorators, filters, `<text>`, `<path>`, `<scale>`, `<line-graph>` and `<flipbook>`. Your host supplies files, time, logging and drawing.

The rest of `Source/Folio` stays behind: the screen reader tree and speech, world documents, view model binding, input prompts and the Unreal render passes. A host that wants one of those writes its own.

## Get it working

The Godot example is a GDExtension built with CMake and MSVC against Godot 4.6.

1. Put the Folio plugin and [godot-cpp](https://github.com/godotengine/godot-cpp) side by side, and build both into one library. Folio's dependencies use the DLL runtime, so godot-cpp has to as well:

   ```cmake
   set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL" CACHE STRING "" FORCE)
   set(GODOTCPP_USE_STATIC_CPP OFF CACHE BOOL "" FORCE)
   add_subdirectory(godot-cpp)

   set(FOLIO_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
   add_subdirectory(path/to/Folio folio)

   add_library(folio_godot SHARED register_types.cpp folio_host.cpp folio_render.cpp folio_view.cpp)
   target_link_libraries(folio_godot PRIVATE godot-cpp folio_core)
   ```

   `FOLIO_BUILD_TOOLS OFF` skips GLFW and the tools. The first configure fetches RmlUi, FreeType, HarfBuzz and msdfgen at the pins in `cmake/Pins.cmake` and applies the patches in `patches/`.

2. Start the core once, in this order. The file interface, system interface and core host are small; the render interface is the real work (step 3).

   ```cpp
   Rml::SetFileInterface(files);
   Rml::SetSystemInterface(system);
   Rml::SetRenderInterface(render);

   Folio::SetHost(core_host);                         // ReadFile, LogError, LogWarning
   fonts = std::make_unique<Folio::FFolioFontEngine>(*render);   // render is also the atlas sink
   Rml::SetFontEngineInterface(fonts.get());

   Rml::Initialise();
   Folio::RegisterCore();                             // decorators, filters, elements
   Rml::LoadFontFace(folio_root + "/fonts/Inter-Variable.ttf");
   ```

   The file interface resolves Folio's own mount before your content root:

   ```cpp
   std::string Resolve(std::string path) const
   {
       if (const std::string mounted = Folio::MapFolioMount(path); !mounted.empty())
           return folio_root + "/" + mounted;            // /folio/folio.rcss, /folio/examples/...
       while (!path.empty() && path.front() == '/')
           path.erase(0, 1);
       return content_root + "/" + path;
   }
   ```

3. Write the render interface. It derives from `Rml::RenderInterface` and `Folio::IMsdfTextureSink`. In Godot each draw becomes a canvas item under the view's own, with RmlUi's premultiplied colours and a `CanvasItemMaterial` set to premultiplied alpha:

   ```cpp
   void Render::RenderGeometry(Rml::CompiledGeometryHandle g, Rml::Vector2f offset, Rml::TextureHandle t)
   {
       // points offset by `offset`, colours from the premultiplied vertex colours
       RID item = NextItem(IsField(t) ? FieldMaterial(t) : premultiplied->get_rid());
       RenderingServer::get_singleton()->canvas_item_add_triangle_array(
           item, indices, points, colours, uvs, {}, {}, TextureRid(t));
   }
   ```

   Atlas pages are RGBA8 images the font engine writes glyphs into. Upload changed pages once at the start of a frame rather than per glyph. A draw whose texture is a page uses a shader translated from `Shaders/Private/FolioMsdf.ush`, with uniforms from `Folio::MakeMsdfShaderParams`:

   ```glsl
   shader_type canvas_item;
   render_mode blend_premul_alpha, unshaded;
   uniform vec2 unit_range;
   uniform float threshold = 0.5;
   varying vec4 vertex_colour;
   void vertex() { vertex_colour = COLOR; }
   void fragment() {
       vec4 s = texture(TEXTURE, UV);
       float d = max(min(s.r, s.g), min(max(s.r, s.g), s.b));
       float spread = max(0.5 * dot(unit_range, 1.0 / fwidth(UV)), 1.0);
       COLOR = vertex_colour * clamp((d - threshold) * spread + 0.5, 0.0, 1.0);
   }
   ```

   That is the fill branch only. Outline and glow read the alpha channel; the `.ush` file has all three.

   Gradients need no shader. Keep the parsed gradient in `CompileShader` and bake it in `RenderShader`:

   ```cpp
   Folio::FGradient gradient;
   Folio::ParseGradient(name, parameters, gradient);                       // CompileShader
   Folio::RasterizeGradient(gradient, {0, 0}, box, w, h, Folio::EGradientPixels::Rgba, pixels);  // RenderShader
   // draw the geometry with that texture, UVs divided by `box`
   ```

   `box` is the largest texture coordinate in the geometry, which RmlUi gives in pixels inside the element.

4. Run a frame from the view's process callback, and forward the mouse from its input callback:

   ```cpp
   void FolioView::_process(double)
   {
       context->Update();
       render.BeginFrame(get_canvas_item());      // clears last frame's items
       context->Render();
   }

   void FolioView::_gui_input(const Ref<InputEvent>& event)
   {
       if (Ref<InputEventMouseMotion> m = event; m.is_valid())
           context->ProcessMouseMove(m->get_position().x, m->get_position().y, 0);
       if (Ref<InputEventMouseButton> b = event; b.is_valid())
           b->is_pressed() ? context->ProcessMouseButtonDown(0, 0) : context->ProcessMouseButtonUp(0, 0);
   }
   ```

5. Load `/folio/examples/lcd_terminal.rml` into a context sized to the view. You should see the screenshot above, and hovering **Reset** lightens its border.

[Internals](internals.md#what-a-host-implements) lists each seam with where the Unreal module and `uipreview` implement it, which are the complete references.

## Troubleshooting

**`Rml::Initialise` fails.** No font engine was installed. `RMLUI_FONT_ENGINE` is `none` in Folio's build, so `Rml::SetFontEngineInterface` has to come first.

**The elements run together on one line.** `/folio/folio.rcss` did not load, so nothing is `display: block`. The file interface is not checking `Folio::MapFolioMount` before the content root, or is only matching the form with a leading slash.

**No text, everything else draws.** The core host was not installed before the first face loaded, or `ReadFile` cannot reach `/folio/` or your fonts. `LogWarning` says which file.

**Text is a field of soft blobs or solid rectangles.** The page was premultiplied, made sRGB, or drawn without the field shader. Pages are distances, not colour.

**Text is blurry or blocky at all sizes.** The unit range was halved twice or not passed. Use `Folio::MakeMsdfShaderParams` as it is.

**A white or empty rectangle where a panel with `box-shadow` should be.** `SaveLayerAsTexture` returned 0. RmlUi renders the shadow and the element's background into one texture, so without layers the background goes too. In Godot the example replays the layer's draws into a viewport that keeps rendering and returns that viewport's texture.

**Link errors about the runtime library (`LNK2038`).** One side built with the static CRT. Godot-cpp defaults to it on Windows.

## Going further

- **Layer effects.** The Godot example composites layers as canvas groups and supports `opacity` and `blur`. Drop shadows, glow, `backdrop-filter` and `mask-image` need their own passes. The feature table in [internals](internals.md#which-advanced-rendering-features-folio-implements) says what breaks without each.
- **Clip masks.** The example skips them, so `overflow: hidden` on a transformed element clips to a rectangle, and a shadow under a translucent panel shows through it.
- **Keyboard and gamepad.** Forward keys with `ProcessKeyDown` and text with `ProcessTextInput`. RmlUi moves focus with the arrow keys where a document sets `nav-*`. Folio's other key schemes, the gamepad and wrapping at the end of a list are in the Unreal module.
