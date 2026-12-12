cmake_minimum_required(VERSION 3.28)

# AppGL supports Apple silicon Macs running macOS 27 or later. Pin the
# deployment target and the architecture so AppGL and its vendored shader
# translator dependencies (glslang, SPIRV-Cross) produce object files for the
# same platform version, whatever the host's SDK defaults to. A project that
# links the static libraries must target macOS 27.0 or later as well, or the
# linker warns that every translation unit was built for a newer system.
#
# macOS 27 does not run on Intel Macs, so no Intel configuration is built or
# measured.
#
# Set BEFORE `project()` so both propagate to every sub-project registered
# via add_subdirectory (including third_party/glslang and SPIRV-Cross). A
# build directory configured earlier keeps its cached values: configure a
# new one.
set(CMAKE_OSX_DEPLOYMENT_TARGET "27.0" CACHE STRING "Minimum macOS deployment target")
set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "AppGL builds for Apple silicon only")

project(AppGL LANGUAGES C CXX OBJCXX)

include(CTest)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

option(APPGL_REGENERATE "Regenerate AppGL generated files at configure time." OFF)
option(APPGL_VENDOR_THIRD_PARTY "Add vendored shader translator dependencies to the CMake graph." OFF)
option(APPGL_FP64_EMULATION
  "Enable the Decision F df64 emulation module substrate. Extension advertising remains gated by runtime validation."
  OFF)
option(APPGL_ENABLE_ASAN
  "Build with AddressSanitizer for development/debugging. DO NOT ship."
  OFF)
option(APPGL_DCR_SENTINEL_HOOKS
  "Compile DCR red-stub sentinel hooks for test harnesses. DO NOT ship."
  OFF)
option(APPGL_LOG_ALL "Compile all AppGL structured logging channels." OFF)
option(APPGL_LOG_DRAW "Compile AppGL draw-channel structured logging." OFF)
option(APPGL_LOG_SHADER "Compile AppGL shader-channel structured logging." OFF)
option(APPGL_LOG_TEXTURE "Compile AppGL texture-channel structured logging." OFF)
option(APPGL_LOG_BUFFER "Compile AppGL buffer-channel structured logging." OFF)
option(APPGL_LOG_PIPELINE "Compile AppGL pipeline-channel structured logging." OFF)

# AddressSanitizer flags applied globally when APPGL_ENABLE_ASAN is on.
# Apple's clang accepts `-fsanitize=address` for both compile and link.
# `-fno-omit-frame-pointer` keeps the leaf frame visible in ASAN reports.
# We drop `-O*` overrides to `-O1` so the report line numbers stay
# faithful while performance remains workable for CTS runs.
#
# Usage: `cmake -S . -B build -DAPPGL_ENABLE_ASAN=ON && cmake --build build`
# Runtime: `ASAN_OPTIONS="detect_leaks=0:abort_on_error=1" ./glcts ...`
#
# CTS suites are fork-bombed from glcts — use `abort_on_error=1` so the
# first heap-corruption report aborts the process at the failure site
# with a full backtrace, instead of sprays from subsequent corruption
# cascading through test teardown.
if(APPGL_ENABLE_ASAN)
  message(STATUS "AppGL: AddressSanitizer ENABLED (dev build)")
  add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g -O1)
  add_link_options(-fsanitize=address)
endif()

set(APPGL_GENERATOR "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_from_registry/generate_from_registry.py")

if(APPGL_REGENERATE)
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${APPGL_GENERATOR}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    COMMAND_ERROR_IS_FATAL ANY
  )
endif()

add_custom_target(appgl-codegen
  COMMAND "${Python3_EXECUTABLE}" "${APPGL_GENERATOR}"
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  COMMENT "Regenerating AppGL generated files"
)

set(APPGL_SOURCES
  src/runtime/AppGLRuntime.cpp
  src/runtime/AppGLGroup8.cpp
  src/runtime/AppGLExternalObjects.mm
  src/runtime/AppGLMultisampleAdvanced.mm
  src/runtime/AppGLPerformanceMonitor.cpp
  src/runtime/AppGLDiagnostics.cpp
  src/runtime/AppGLFeatureFlags.mm
  src/runtime/AppGLMemoryPressure.mm
  src/runtime/AppGLMatrixOverrides.cpp
  src/runtime/AppGLImmediateMode.cpp
  src/runtime/AppGLVertexArrayEXT.cpp
  src/runtime/AppGLEnvmapBumpmap.cpp
  src/runtime/AppGLFragmentShaderATI.cpp
  src/caps/GLCapabilities.mm
  src/context/GLContext.mm
  src/context/GLContextTextureHelpers.mm
  src/context/MetalFrameGraph.mm
  src/context/SampleCountEmulation.mm
  src/context/SampleCountEmulationFetch.mm
  src/context/SampleCountEmulationMsl.cpp
  src/extensions/ExtensionAdvertising.mm
  src/extensions/ExtensionContext.mm
  src/extensions/ExtensionRegistry.mm
  src/extensions/fp64/Fp64Extension.mm
  src/extensions/fp64/Fp64Module.mm
  src/extensions/fp64/Fp64StateBinding.mm
  src/extensions/fp64/Fp64Translation.mm
  src/extensions/fragment_shading_rate/FragmentShadingRateExtension.mm
  src/extensions/fragment_shading_rate/FragmentShadingRateModule.mm
  src/extensions/fragment_shading_rate/RasterizationRateMap.mm
  src/extensions/sparse_texture/MultisampleStorageImageEmulation.mm
  src/extensions/sparse_texture/SparseStorageImageEmulation.mm
  src/extensions/sparse_texture/SparseTextureAlloc.mm
  src/extensions/sparse_texture/SparseTextureBind.mm
  src/extensions/sparse_texture/SparseTextureExtension.mm
  src/extensions/sparse_texture/SparseTextureModule.mm
  src/debug/CoverageStore.cpp
  src/debug/TraceLog.cpp
  src/loader/DispatchInstall.cpp
  src/objects/GLObjectStore.cpp
  src/shader/AssemblyProgramLowering.cpp
  src/shader/AssemblyProgramParser.cpp
  src/shader/FragmentShaderAti.cpp
  src/shader/CompatShaderRewrite.cpp
  src/shader/GeometryShaderEmulator.cpp
  src/shader/GlslDeclaredVersion.cpp
  src/shader/GLSLReflection.cpp
  src/shader/PipelineCache.cpp
  src/shader/ShaderInterpreter.cpp
  src/shader/ShaderTranslator.cpp
  src/shader/StorageImageAliasing.cpp
  src/shader/TessellationEmulator.cpp
  src/shader/VertexStageCost.cpp
  src/state/GLStateTracker.cpp
  src/state/IndexExpansion.cpp
  src/state/MatrixStateMirror.cpp
  src/state/MetalVertexDescriptorBuilder.mm
  src/generated/gl_entrypoints.gen.cpp
  src/generated/gl_procaddress.gen.cpp
  src/generated/gl_aliases.gen.cpp
  src/generated/gl_fixed_function.gen.cpp
)

set(APPGL_TEST_SUPPORT_SOURCES
  tests/GoldenCompare.cpp
  tests/GauntletRunner.cpp
  tests/LivePresentSentinel.mm
)

set(APPGL_PUBLIC_HEADERS
  include/AppGL/AppGL.h
  include/AppGL/extensions/ExtensionRegistry.h
  include/AppGL/extensions/fp64.h
  include/AppGL/extensions/fragment_shading_rate.h
  include/AppGL/extensions/sparse_texture.h
  include/AppGL/glcorearb.h
  include/AppGL/khrplatform.h
)

add_library(AppGLTestsSupport OBJECT ${APPGL_TEST_SUPPORT_SOURCES})

add_library(AppGL SHARED ${APPGL_SOURCES} ${APPGL_PUBLIC_HEADERS})
add_library(AppGL_static STATIC ${APPGL_SOURCES} ${APPGL_PUBLIC_HEADERS})

add_dependencies(AppGL appgl-codegen)
add_dependencies(AppGL_static appgl-codegen)
add_dependencies(AppGLTestsSupport appgl-codegen)

set_target_properties(AppGL PROPERTIES
  OUTPUT_NAME AppGL
  PUBLIC_HEADER "${APPGL_PUBLIC_HEADERS}"
)

set_target_properties(AppGL_static PROPERTIES
  OUTPUT_NAME AppGL
)

target_include_directories(AppGL
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests"
)

target_include_directories(AppGL_static
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests"
)

target_include_directories(AppGLTestsSupport
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests"
)

target_sources(AppGL PRIVATE $<TARGET_OBJECTS:AppGLTestsSupport>)
target_sources(AppGL_static PRIVATE $<TARGET_OBJECTS:AppGLTestsSupport>)

foreach(target AppGL AppGL_static AppGLTestsSupport)
  target_compile_definitions(${target} PRIVATE
    GL_SILENCE_DEPRECATION=1
    APPGL_FP64_EMULATION=$<IF:$<BOOL:${APPGL_FP64_EMULATION}>,1,0>
    APPGL_ENABLE_DCR_SENTINEL_HOOKS=$<IF:$<BOOL:${APPGL_DCR_SENTINEL_HOOKS}>,1,0>
    $<$<BOOL:${APPGL_LOG_ALL}>:APPGL_LOG_ALL=1>
    $<$<BOOL:${APPGL_LOG_DRAW}>:APPGL_LOG_DRAW=1>
    $<$<BOOL:${APPGL_LOG_SHADER}>:APPGL_LOG_SHADER=1>
    $<$<BOOL:${APPGL_LOG_TEXTURE}>:APPGL_LOG_TEXTURE=1>
    $<$<BOOL:${APPGL_LOG_BUFFER}>:APPGL_LOG_BUFFER=1>
    $<$<BOOL:${APPGL_LOG_PIPELINE}>:APPGL_LOG_PIPELINE=1>
  )
endforeach()

foreach(target AppGL AppGL_static)
  target_link_libraries(${target}
    PRIVATE
      "-framework Foundation"
      "-framework AppKit"
      "-framework QuartzCore"
      "-framework Metal"
  )
endforeach()

add_executable(appgl_gauntlet_cli tests/HeadlessGauntletMain.cpp)
add_dependencies(appgl_gauntlet_cli appgl-codegen)
target_include_directories(appgl_gauntlet_cli
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests"
)
target_compile_definitions(appgl_gauntlet_cli PRIVATE GL_SILENCE_DEPRECATION=1)
target_link_libraries(appgl_gauntlet_cli PRIVATE AppGL_static)

# Focused public-surface coverage for GL_ARB_geometry_shader4. The default
# CTest lane excludes the separately adjudicated 128-component spill probe;
# run that datum explicitly with --f2-only so PASS and SPILL-FLAG remain
# distinguishable in review evidence.
add_executable(appgl_arb_geometry_shader4_probe
  tests/ArbGeometryShader4Probe.cpp
)
add_dependencies(appgl_arb_geometry_shader4_probe appgl-codegen)
target_include_directories(appgl_arb_geometry_shader4_probe
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_compile_definitions(appgl_arb_geometry_shader4_probe PRIVATE GL_SILENCE_DEPRECATION=1)
target_link_libraries(appgl_arb_geometry_shader4_probe PRIVATE AppGL)

if(BUILD_TESTING)
  add_test(
    NAME appgl_arb_geometry_shader4_semantics
    COMMAND appgl_arb_geometry_shader4_probe --blockers-only
  )
  add_test(
    NAME appgl_arb_geometry_shader4_codegen
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_arb_geometry_shader4_codegen.py"
  )
  add_test(
    NAME appgl_glslang_extension_sets
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_glslang_extension_sets.py"
  )
endif()

# Standalone ASAN reproducer for the SpirvModule heap-corruption bug
# (session-12 gl_in_array_length SIGSEGV). dlopens the shared dylib
# rather than static-linking so the DYLD_LIBRARY_PATH / ASAN-build
# wiring matches how real apps load the runtime. Only useful when
# APPGL_ENABLE_ASAN is on — otherwise the release dylib runs the
# shader without ever surfacing the corruption.
add_executable(asan_repro tests/asan_repro_gl_in_array_length.cpp)
target_include_directories(asan_repro
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(asan_repro PRIVATE "-ldl")

# DCR3 bar-b differential harness. It intentionally dlopens libAppGL.dylib
# and uses only the public loader surface so the same benchmark binary can
# be run against current and historical runtime dylibs.
add_executable(appgl_bar_b_benchmark tests/BarBBenchmarkMain.cpp)
target_include_directories(appgl_bar_b_benchmark
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_compile_definitions(appgl_bar_b_benchmark PRIVATE GL_SILENCE_DEPRECATION=1)
target_link_libraries(appgl_bar_b_benchmark PRIVATE "-ldl")

add_executable(appgl_feature_flags_probe tests/FeatureFlagsProbe.cpp)
add_dependencies(appgl_feature_flags_probe appgl-codegen)
target_sources(appgl_feature_flags_probe PRIVATE
  src/runtime/AppGLDiagnostics.cpp
  src/runtime/AppGLFeatureFlags.mm
)
target_include_directories(appgl_feature_flags_probe
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_definitions(appgl_feature_flags_probe PRIVATE
  GL_SILENCE_DEPRECATION=1
  APPGL_FP64_EMULATION=$<IF:$<BOOL:${APPGL_FP64_EMULATION}>,1,0>
)
target_link_libraries(appgl_feature_flags_probe PRIVATE "-framework Foundation")

add_executable(appgl_memory_pressure_probe
  tests/MemoryPressureProbe.cpp
  src/runtime/AppGLMemoryPressure.mm
)
target_include_directories(appgl_memory_pressure_probe
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

add_executable(appgl_r5_residency_probe
  tests/R5ResidencyDryRunProbe.cpp
)
target_include_directories(appgl_r5_residency_probe
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(appgl_r5_residency_probe PRIVATE AppGL)

add_executable(appgl_coverage_store_concurrency_probe
  tests/CoverageStoreConcurrencyProbe.cpp
  src/debug/CoverageStore.cpp
)
target_include_directories(appgl_coverage_store_concurrency_probe
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

if(APPGL_VENDOR_THIRD_PARTY)
  # -- Assert the vendored SPIRV-Cross is the revision this tree expects ------
  #
  # third_party/SPIRV-Cross is gitignored and fetched, not vendored, so no
  # runtime commit records which fork revision it needs; scripts/
  # fetch_third_party.sh holds that in SPIRV_CROSS_PIN. fetch_pinned already
  # verifies the checkout landed on the commit it asked for, but nothing
  # verified that the commit it asked for was the right one -- and a stale pin
  # is REACHABLE, so the fetch succeeds and yields a tree several commits short
  # with no error to show for it. That has happened twice: once 88 commits
  # behind, so a clean checkout reproduced none of the recorded LC_UUIDs, and
  # once four behind, which would have shipped a library that was never gated.
  #
  # Read the pin from that script instead of restating it here. Two copies of a
  # constant drift, and this check exists because one already did.
  #
  # glslang cannot use a single equality: its model is a base pin plus replayed
  # patches, so a fetched tree sits at GLSLANG_PIN with the series applied on
  # top while a fork checkout sits at GLSLANG_FORK_PIN. HEAD must be one of
  # the two; anything else is a tree nothing was gated on. A HEAD at the base
  # pin is accepted only when every file the fork changes carries the fork
  # tip's digest (GLSLANG_EXPECT), since an unpatched base has the same HEAD.
  #
  # Both checks run at configure time only. Two SPIRV-Cross advances (46cbb610,
  # e275e30f) went unnoticed because the build directory was already configured
  # and nothing forced a reconfigure until an unrelated edit here did. Each
  # fork's HEAD and reflog are therefore listed as configure dependencies, so a
  # moved tip re-runs the check on the next build.
  set(_appgl_fetch_script "${CMAKE_CURRENT_SOURCE_DIR}/scripts/fetch_third_party.sh")
  set(_appgl_sc_dir "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SPIRV-Cross")
  if(EXISTS "${_appgl_fetch_script}" AND IS_DIRECTORY "${_appgl_sc_dir}/.git")
    foreach(_appgl_dep "${_appgl_sc_dir}/.git/HEAD" "${_appgl_sc_dir}/.git/logs/HEAD")
      if(EXISTS "${_appgl_dep}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_appgl_dep}")
      endif()
    endforeach()
    file(STRINGS "${_appgl_fetch_script}" _appgl_pin_line
         REGEX "^SPIRV_CROSS_PIN=\"[0-9a-f]+\"")
    if(_appgl_pin_line)
      string(REGEX REPLACE "^SPIRV_CROSS_PIN=\"([0-9a-f]+)\".*" "\\1"
             _appgl_want "${_appgl_pin_line}")
      find_package(Git QUIET)
      if(Git_FOUND)
        execute_process(
          COMMAND "${GIT_EXECUTABLE}" -C "${_appgl_sc_dir}" rev-parse HEAD
          OUTPUT_VARIABLE _appgl_have
          OUTPUT_STRIP_TRAILING_WHITESPACE
          ERROR_QUIET
          RESULT_VARIABLE _appgl_git_rc)
        if(_appgl_git_rc EQUAL 0)
          if(NOT _appgl_have STREQUAL _appgl_want)
            message(FATAL_ERROR
              "third_party/SPIRV-Cross is at ${_appgl_have} but this tree "
              "requires ${_appgl_want}. The build would otherwise produce a "
              "library that was never gated. Run scripts/fetch_third_party.sh "
              "to correct the checkout, or update SPIRV_CROSS_PIN if the fork "
              "was advanced deliberately.")
          endif()
          message(STATUS "AppGL: SPIRV-Cross pin verified (${_appgl_want})")
          set(_appgl_gl_dir "${CMAKE_CURRENT_SOURCE_DIR}/third_party/glslang")
          if(IS_DIRECTORY "${_appgl_gl_dir}/.git")
            file(STRINGS "${_appgl_fetch_script}" _appgl_gl_pin_lines
                 REGEX "^GLSLANG(_FORK)?_PIN=\"[0-9a-f]+\"")
            set(_appgl_gl_want "")
            foreach(_appgl_gl_line IN LISTS _appgl_gl_pin_lines)
              string(REGEX REPLACE "^GLSLANG(_FORK)?_PIN=\"([0-9a-f]+)\".*" "\\2"
                     _appgl_gl_sha "${_appgl_gl_line}")
              list(APPEND _appgl_gl_want "${_appgl_gl_sha}")
            endforeach()
            execute_process(
              COMMAND "${GIT_EXECUTABLE}" -C "${_appgl_gl_dir}" rev-parse HEAD
              OUTPUT_VARIABLE _appgl_gl_have
              OUTPUT_STRIP_TRAILING_WHITESPACE
              ERROR_QUIET
              RESULT_VARIABLE _appgl_gl_rc)
            if(_appgl_gl_rc EQUAL 0)
              list(FIND _appgl_gl_want "${_appgl_gl_have}" _appgl_gl_idx)
              if(_appgl_gl_idx EQUAL -1)
                message(FATAL_ERROR
                  "third_party/glslang is at ${_appgl_gl_have} but this tree "
                  "requires the fork tip or the patched base (${_appgl_gl_want}). "
                  "Run scripts/fetch_third_party.sh to correct the checkout, or "
                  "update GLSLANG_FORK_PIN if the fork was advanced deliberately.")
              endif()
              # A checkout at the base revision is the fetch script's patched tree
              # only if every file the fork changes carries the fork tip's digest;
              # an unpatched base has the same HEAD and would build a translator
              # that was never gated.
              file(STRINGS "${_appgl_fetch_script}" _appgl_gl_fork_pin_line
                   REGEX "^GLSLANG_FORK_PIN=\"[0-9a-f]+\"")
              string(REGEX REPLACE "^GLSLANG_FORK_PIN=\"([0-9a-f]+)\".*" "\\1"
                     _appgl_gl_fork_pin "${_appgl_gl_fork_pin_line}")
              if(NOT _appgl_gl_have STREQUAL _appgl_gl_fork_pin)
                file(STRINGS "${_appgl_fetch_script}" _appgl_gl_expect_lines
                     REGEX "^    \"[^\" ]+ +[0-9a-f]+\"")
                list(LENGTH _appgl_gl_expect_lines _appgl_gl_expect_count)
                if(_appgl_gl_expect_count EQUAL 0)
                  message(FATAL_ERROR
                    "third_party/glslang is at the base revision and the fetch "
                    "script lists no digests to verify the patched tree against.")
                endif()
                foreach(_appgl_gl_expect IN LISTS _appgl_gl_expect_lines)
                  string(REGEX REPLACE "^    \"([^\" ]+) +([0-9a-f]+)\".*" "\\1"
                         _appgl_gl_rel "${_appgl_gl_expect}")
                  string(REGEX REPLACE "^    \"([^\" ]+) +([0-9a-f]+)\".*" "\\2"
                         _appgl_gl_sha_want "${_appgl_gl_expect}")
                  if(NOT EXISTS "${_appgl_gl_dir}/${_appgl_gl_rel}")
                    message(FATAL_ERROR
                      "third_party/glslang is at the base revision without the "
                      "fork's patches (${_appgl_gl_rel} is missing). Run "
                      "scripts/fetch_third_party.sh.")
                  endif()
                  file(SHA256 "${_appgl_gl_dir}/${_appgl_gl_rel}" _appgl_gl_sha_have)
                  if(NOT _appgl_gl_sha_have STREQUAL _appgl_gl_sha_want)
                    message(FATAL_ERROR
                      "third_party/glslang is at the base revision but "
                      "${_appgl_gl_rel} does not match the fork tip; the fork's "
                      "patches are missing or stale. Run "
                      "scripts/fetch_third_party.sh to correct the checkout.")
                  endif()
                  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                               "${_appgl_gl_dir}/${_appgl_gl_rel}")
                endforeach()
                message(STATUS "AppGL: glslang patched base verified against "
                               "${_appgl_gl_expect_count} fork-tip digests")
              endif()
              message(STATUS "AppGL: glslang pin verified (${_appgl_gl_have})")
              foreach(_appgl_dep "${_appgl_gl_dir}/.git/HEAD" "${_appgl_gl_dir}/.git/logs/HEAD")
                if(EXISTS "${_appgl_dep}")
                  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_appgl_dep}")
                endif()
              endforeach()
            else()
              message(FATAL_ERROR "AppGL: git rev-parse HEAD failed in third_party/glslang "
                                  "(exit ${_appgl_gl_rc}); its revision cannot be checked against the pins.")
            endif()
          else()
            message(WARNING "AppGL: glslang pin NOT checked: third_party/glslang/.git is not a "
                            "directory (a git worktree, or a copy made without git).")
          endif()
        else()
          message(FATAL_ERROR "AppGL: git rev-parse HEAD failed in third_party/SPIRV-Cross "
                              "(exit ${_appgl_git_rc}); its revision cannot be checked against the pins.")
        endif()
      else()
        message(WARNING "AppGL: SPIRV-Cross and glslang pins NOT checked: git was not found.")
      endif()
    else()
      message(FATAL_ERROR "AppGL: scripts/fetch_third_party.sh has no line SPIRV_CROSS_PIN=\"<sha>\", "
                          "so the pins cannot be read and the fork checkouts cannot be checked.")
    endif()
  elseif(NOT EXISTS "${_appgl_fetch_script}")
    message(WARNING "AppGL: SPIRV-Cross and glslang pins NOT checked: "
                    "scripts/fetch_third_party.sh is missing.")
  else()
    message(WARNING "AppGL: SPIRV-Cross and glslang pins NOT checked: third_party/SPIRV-Cross/.git "
                    "is not a directory (a git worktree, or a copy made without git).")
  endif()

  set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
  set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
  set(ENABLE_GLSLANG_JS OFF CACHE BOOL "" FORCE)
  set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
  set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
  set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)

  set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)

  add_subdirectory(third_party/glslang EXCLUDE_FROM_ALL)
  add_subdirectory(third_party/SPIRV-Cross EXCLUDE_FROM_ALL)

  foreach(target AppGL AppGL_static)
    target_compile_definitions(${target} PRIVATE APPGL_HAS_SHADER_COMPILER=1)
    target_link_libraries(${target} PRIVATE
      glslang
      glslang-default-resource-limits
      SPIRV
      spirv-cross-core
      spirv-cross-glsl
      spirv-cross-msl
    )
  endforeach()
else()
  message(STATUS "AppGL: APPGL_VENDOR_THIRD_PARTY is OFF: glslang and SPIRV-Cross are not "
                 "built, and their pins are not checked")
endif()
