#pragma once

#include <RmlUi/Core/Types.h>

#include <map>
#include <string>
#include <vector>

namespace uipreview {

/**
 * Decoded PNGs by source, kept while RmlUi releases its textures on every reload. Decoding a large
 * image takes long enough to stall Studio on each pause in typing; comparing its bytes does not.
 */
struct CachedImage {
	std::vector<unsigned char> encoded;
	Rml::TextureHandle texture = {};
	Rml::Vector2i size;
	bool requested = false;
	float drawn_scale = 0.0f;
};

using CachedImages = std::map<std::string, CachedImage>;

} // namespace uipreview
