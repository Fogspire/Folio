# Dependency patches

Any `.patch` in `patches/<dependency>/` is applied to that dependency when CMake fetches it, in sorted filename order. This carries a fix that exists upstream but not in the pinned release, without forking or hand-editing the build tree.

Generate one from a checkout of the dependency with the earlier patches applied, so it holds only the new change:

    git -C build/win64-RelWithDebInfo/_deps/rmlui-src diff > patches/RmlUi/0001-short-description.patch

A new patch is applied to an existing build tree at the next configure. Each applied patch is recorded with its hash in `.folio-patches` in the dependency's source tree. When a patch already applied is edited or removed, or one is added before it, the next configure restores the source from git and applies every patch again.

Every patch says in its commit message why it exists and what upstream state makes it removable.
