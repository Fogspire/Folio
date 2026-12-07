# Applies every patch in a directory to a dependency's source tree, skipping any that is
# already applied.
#
# Run with cmake -P. It exists because `git apply` has no equivalent of GNU patch's --forward:
# re-applying a patch is an error, and FetchContent re-runs its patch command whenever the build
# tree is re-configured.
#
# Each patch applied is recorded with its hash in .folio-patches in the source tree, and a recorded
# patch is skipped. When the record is no longer the start of the current list, because a patch was
# edited, removed or added before the last one applied, the source tree is restored from git and
# every patch is applied again, so a changed patch needs no --clean. --reverse --check is only the fallback for a tree patched before that record
# existed: a later patch that changes lines an earlier one left as context makes the earlier one
# stop reversing cleanly, and it would then be applied a second time and fail.
#
# Expects FOLIO_PATCH_DIR and FOLIO_SOURCE_DIR.

file(GLOB patches "${FOLIO_PATCH_DIR}/*.patch")
if(NOT patches)
	return()
endif()

list(SORT patches)

find_package(Git QUIET REQUIRED)

set(record "${FOLIO_SOURCE_DIR}/.folio-patches")
set(recorded "")
if(EXISTS "${record}")
	file(STRINGS "${record}" recorded)
endif()

set(expected "")
foreach(patch IN LISTS patches)
	get_filename_component(name "${patch}" NAME)
	file(SHA256 "${patch}" hash)
	list(APPEND expected "${name} ${hash}")
endforeach()

list(LENGTH recorded recorded_count)
if(recorded_count GREATER 0)
	list(SUBLIST expected 0 ${recorded_count} expected_start)
	if(NOT expected_start STREQUAL recorded)
		if(NOT EXISTS "${FOLIO_SOURCE_DIR}/.git")
			message(FATAL_ERROR "Folio: the patches changed since ${FOLIO_SOURCE_DIR} was patched, and it is not a git checkout to restore. Rebuild with --clean.")
		endif()
		message(STATUS "Folio: the patches changed, so the source is restored and every patch applied again")
		execute_process(COMMAND ${GIT_EXECUTABLE} checkout -- . WORKING_DIRECTORY "${FOLIO_SOURCE_DIR}" RESULT_VARIABLE failed)
		if(NOT failed)
			execute_process(COMMAND ${GIT_EXECUTABLE} clean -fdq WORKING_DIRECTORY "${FOLIO_SOURCE_DIR}" RESULT_VARIABLE failed)
		endif()
		if(failed)
			message(FATAL_ERROR "Folio: could not restore ${FOLIO_SOURCE_DIR}. Rebuild with --clean.")
		endif()
		file(REMOVE "${record}")
		set(recorded "")
	endif()
endif()

foreach(patch IN LISTS patches)
	get_filename_component(name "${patch}" NAME)
	file(SHA256 "${patch}" hash)
	set(entry "${name} ${hash}")

	list(FIND recorded "${entry}" recorded_index)
	if(NOT recorded_index EQUAL -1)
		message(STATUS "Folio: ${name} already applied")
		continue()
	endif()

	execute_process(
		COMMAND ${GIT_EXECUTABLE} apply --ignore-whitespace --reverse --check "${patch}"
		WORKING_DIRECTORY "${FOLIO_SOURCE_DIR}"
		RESULT_VARIABLE already_applied
		OUTPUT_QUIET ERROR_QUIET)

	if(already_applied EQUAL 0)
		message(STATUS "Folio: ${name} already applied")
	else()
		execute_process(
			COMMAND ${GIT_EXECUTABLE} apply --ignore-whitespace "${patch}"
			WORKING_DIRECTORY "${FOLIO_SOURCE_DIR}"
			RESULT_VARIABLE failed
			ERROR_VARIABLE error)

		if(failed)
			message(FATAL_ERROR "Folio: could not apply ${name}\n${error}")
		endif()

		message(STATUS "Folio: applied ${name}")
	endif()

	list(APPEND recorded "${entry}")
	list(JOIN recorded "\n" contents)
	file(WRITE "${record}" "${contents}\n")
endforeach()
