function(flux_read_version version_file output_variable)
  if(NOT EXISTS "${version_file}")
    message(FATAL_ERROR "Missing component version file: ${version_file}")
  endif()

  # Editing the file must re-run CMake so generated headers follow it.
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${version_file}")
  file(STRINGS "${version_file}" version_label LIMIT_COUNT 1)
  string(STRIP "${version_label}" version_label)
  if(version_label STREQUAL "")
    message(FATAL_ERROR "Component version file is empty: ${version_file}")
  endif()

  set(${output_variable} "${version_label}" PARENT_SCOPE)
endfunction()

function(flux_extract_semver version_label output_variable)
  string(REGEX MATCH
      "v\\.?([0-9]+\\.[0-9]+\\.[0-9]+(-[A-Za-z0-9.-]+)?)"
      version_match "${version_label}")
  if(NOT version_match)
    message(FATAL_ERROR "Version label has no semantic version: ${version_label}")
  endif()
  set(${output_variable} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()

# A component VERSION.txt holds the release label on its first line and
# "Development Version <number>" on its own line.
function(flux_read_development_version version_file output_variable)
  file(STRINGS "${version_file}" development_line
       REGEX "^Development Version [0-9]+[ \t]*$" LIMIT_COUNT 1)
  string(REGEX MATCH "[0-9]+" development_version "${development_line}")
  if(development_version STREQUAL "")
    message(FATAL_ERROR "No 'Development Version <number>' line in ${version_file}")
  endif()
  set(${output_variable} "${development_version}" PARENT_SCOPE)
endfunction()

# Writes <output_dir>/flux-version.h for one component from its VERSION.txt.
# Only files that include the header are rebuilt when a version changes.
function(flux_generate_version_header version_file template output_dir)
  flux_read_version("${version_file}" FLUX_HEADER_LABEL)
  flux_extract_semver("${FLUX_HEADER_LABEL}" FLUX_HEADER_SEMVER)
  flux_read_development_version("${version_file}" FLUX_HEADER_DEVELOPMENT)
  string(REGEX MATCH "^([0-9]+)\\.([0-9]+)\\.([0-9]+)" unused "${FLUX_HEADER_SEMVER}")
  set(FLUX_HEADER_MAJOR "${CMAKE_MATCH_1}")
  set(FLUX_HEADER_MINOR "${CMAKE_MATCH_2}")
  set(FLUX_HEADER_PATCH "${CMAKE_MATCH_3}")
  configure_file("${template}" "${output_dir}/flux-version.h" @ONLY)
endfunction()
