cmake_minimum_required(VERSION 3.25)
project(Folio LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING "" FORCE)
endif()

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

# One exception model across every object, or a throw from nlohmann_json cannot unwind through
# code that was compiled without it.
if(EMSCRIPTEN)
	add_compile_options(-fwasm-exceptions)
	add_link_options(-fwasm-exceptions)
endif()

include(FetchContent)

# Off when another engine's build pulls Folio in with add_subdirectory and only wants folio_core.
option(FOLIO_BUILD_TOOLS "Build uipreview, msdfbake and Studio's engine" ${PROJECT_IS_TOP_LEVEL})

set(FOLIO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
if(APPLE)
	set(FOLIO_BIN_DIR "${FOLIO_ROOT}/bin/mac")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	set(FOLIO_BIN_DIR "${FOLIO_ROOT}/bin/linux")
else()
	set(FOLIO_BIN_DIR "${FOLIO_ROOT}/bin/win64")
endif()
include("${FOLIO_ROOT}/cmake/Pins.cmake")

find_package(Git REQUIRED)
folio_patch_command(RmlUi RMLUI_PATCH_COMMAND)
folio_patch_command(freetype FREETYPE_PATCH_COMMAND)
folio_patch_command(glfw GLFW_PATCH_COMMAND)
folio_patch_command(msdfgen MSDFGEN_PATCH_COMMAND)

FetchContent_Declare(freetype
	GIT_REPOSITORY "${FOLIO_FREETYPE_REPOSITORY}"
	GIT_TAG        "${FOLIO_FREETYPE_TAG}"
	GIT_SHALLOW    FALSE
	PATCH_COMMAND  ${FREETYPE_PATCH_COMMAND}
)
FetchContent_Declare(glfw
	GIT_REPOSITORY "${FOLIO_GLFW_REPOSITORY}"
	GIT_TAG        "${FOLIO_GLFW_TAG}"
	PATCH_COMMAND  ${GLFW_PATCH_COMMAND}
)
FetchContent_Declare(RmlUi
	GIT_REPOSITORY "${FOLIO_RMLUI_REPOSITORY}"
	GIT_TAG        "${FOLIO_RMLUI_TAG}"
	PATCH_COMMAND  ${RMLUI_PATCH_COMMAND}
)
FetchContent_Declare(nlohmann_json
	GIT_REPOSITORY "${FOLIO_JSON_REPOSITORY}"
	GIT_TAG        "${FOLIO_JSON_TAG}"
)
# lodepng ships no library target worth consuming, so SOURCE_SUBDIR points at a path with no
# CMakeLists.txt to suppress add_subdirectory. The target is declared by hand below.
FetchContent_Declare(lodepng
	GIT_REPOSITORY "${FOLIO_LODEPNG_REPOSITORY}"
	GIT_TAG        "${FOLIO_LODEPNG_TAG}"
	SOURCE_SUBDIR  "folio-no-cmake"
)
FetchContent_Declare(msdfgen
	GIT_REPOSITORY "${FOLIO_MSDFGEN_REPOSITORY}"
	GIT_TAG        "${FOLIO_MSDFGEN_TAG}"
	PATCH_COMMAND  ${MSDFGEN_PATCH_COMMAND}
)
# Built by folio_add_harfbuzz below rather than by its own CMakeLists, so SOURCE_SUBDIR points at
# a path with no CMakeLists.txt to suppress add_subdirectory.
FetchContent_Declare(harfbuzz
	GIT_REPOSITORY "${FOLIO_HARFBUZZ_REPOSITORY}"
	GIT_TAG        "${FOLIO_HARFBUZZ_TAG}"
	SOURCE_SUBDIR  "folio-no-cmake"
)
# Built by folio_add_sheenbidi below, from its amalgam.
FetchContent_Declare(sheenbidi
	GIT_REPOSITORY "${FOLIO_SHEENBIDI_REPOSITORY}"
	GIT_TAG        "${FOLIO_SHEENBIDI_TAG}"
	SOURCE_SUBDIR  "folio-no-cmake"
)
# Headers only, like lodepng.
FetchContent_Declare(nanosvg
	GIT_REPOSITORY "${FOLIO_NANOSVG_REPOSITORY}"
	GIT_TAG        "${FOLIO_NANOSVG_TAG}"
	SOURCE_SUBDIR  "folio-no-cmake"
)

# Strip FreeType down to what RmlUi's font engine actually uses.
set(FT_DISABLE_ZLIB     ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2    ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG      ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI   ON CACHE BOOL "" FORCE)

set(GLFW_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL        OFF CACHE BOOL "" FORCE)

set(JSON_BuildTests OFF CACHE BOOL "" FORCE)

folio_set_rmlui_options()
folio_set_msdfgen_options()
folio_add_skia()
set(RMLUI_FONT_ENGINE "none" CACHE STRING "RmlUi font engine (freetype or none)")

# RmlUi resolves its font engine through find_package(Freetype), but treats it as a soft
# dependency and only checks whether the Freetype::Freetype target exists. FreeType's own
# build declares that name as an EXPORT_NAME, which only applies to installed packages, so
# the alias has to be made here before RmlUi is configured.
FetchContent_MakeAvailable(freetype)
if(NOT TARGET Freetype::Freetype)
	add_library(Freetype::Freetype ALIAS freetype)
endif()

# Emscripten implements GLFW itself, in JavaScript against the canvas, so there is nothing to build.
if(EMSCRIPTEN)
	add_library(glfw INTERFACE)
	target_link_options(glfw INTERFACE -sUSE_GLFW=3)
elseif(FOLIO_BUILD_TOOLS)
	FetchContent_MakeAvailable(glfw)
endif()

FetchContent_MakeAvailable(RmlUi nlohmann_json lodepng msdfgen nanosvg harfbuzz sheenbidi)

add_library(lodepng STATIC "${lodepng_SOURCE_DIR}/lodepng.cpp")
target_include_directories(lodepng PUBLIC "${lodepng_SOURCE_DIR}")

folio_add_harfbuzz("${harfbuzz_SOURCE_DIR}")
folio_add_sheenbidi("${sheenbidi_SOURCE_DIR}")

# nanosvg is header-only, and only the vector baking tool includes it.
add_library(nanosvg INTERFACE)
target_include_directories(nanosvg INTERFACE "${nanosvg_SOURCE_DIR}/src")

# The MSDF font engine and atlas code is shared with the Unreal plugin, which builds the same
# sources as the FolioCore module. Everything here is portable: RmlUi, FreeType and msdfgen only.
# FolioCoreModule.cpp is the one file that includes an Unreal header, so it is excluded.
file(GLOB FOLIO_CORE_SOURCES CONFIGURE_DEPENDS "${FOLIO_ROOT}/Source/FolioCore/Private/*.cpp")
list(FILTER FOLIO_CORE_SOURCES EXCLUDE REGEX "FolioCoreModule\\.cpp$")

add_library(folio_core STATIC ${FOLIO_CORE_SOURCES})
target_include_directories(folio_core PUBLIC
	"${FOLIO_ROOT}/Source/FolioCore/Public"
	"${FOLIO_ROOT}/Source/FolioCore/Private"
)
target_link_libraries(folio_core PUBLIC RmlUi::Core Freetype::Freetype msdfgen::msdfgen harfbuzz sheenbidi)
target_compile_definitions(folio_core PRIVATE FOLIO_WITH_FREETYPE=1 FOLIO_WITH_HARFBUZZ=1)
target_compile_features(folio_core PUBLIC cxx_std_20)

if(FOLIO_BUILD_TOOLS)
	add_subdirectory(Tools/uipreview)
	if(EMSCRIPTEN)
		add_subdirectory(Tools/studio/engine)
	else()
		add_subdirectory(Tools/msdfbake)
	endif()
endif()
