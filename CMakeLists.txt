cmake_minimum_required(VERSION 3.20)
project(dark_messiah_vr VERSION 0.1.0 LANGUAGES C CXX RC)

# ---- Win32 / x86 obligatoire (mm.exe est 32-bit) ----
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "Ce projet doit etre compile en Win32/x86 (32-bit). Utiliser build.ps1 (vcvars32) ou le preset 'x86'.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")  # CRT statique

set(DM_GAME_DIR   "C:/Program Files (x86)/Steam/steamapps/common/Dark Messiah Might and Magic Single Player" CACHE PATH "Game folder (override with -DDM_GAME_DIR or build.ps1 -GameDir)")
set(DM_DEPLOY_DIR "${DM_GAME_DIR}/_mods/dark_messiah_vr" CACHE PATH "Dossier de deploiement du mod")

# ---- MinHook (compile depuis les sources, variante x86 = hde32) ----
add_library(minhook STATIC
  deps/minhook/src/buffer.c deps/minhook/src/hook.c
  deps/minhook/src/trampoline.c deps/minhook/src/hde/hde32.c)
target_include_directories(minhook PUBLIC deps/minhook/include)

# ---- OpenXR : loader statique compile depuis les sources ----
set(DYNAMIC_LOADER OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_API_LAYERS OFF CACHE BOOL "" FORCE)
set(BUILD_CONFORMANCE_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(deps/OpenXR-SDK EXCLUDE_FROM_ALL)
# Le loader force /MD en statique : on le remet en /MT comme le reste du mod.
set_target_properties(openxr_loader PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_library(openxr_headers INTERFACE)
target_include_directories(openxr_headers INTERFACE deps/OpenXR-SDK/include)
target_link_libraries(openxr_headers INTERFACE openxr_loader)

# ---- Le mod ----
add_library(dark_messiah_vr SHARED src/dllmain.cpp src/log.cpp src/log.h src/bridge.cpp src/bridge.h src/xr.cpp src/xr.h src/itemicons.cpp src/itemicons.h src/icons.cpp src/icons.h src/hudback.h src/invgrid.h src/stealthring.h src/vitals.h src/view.cpp src/view.h src/input.cpp src/input.h src/ui.cpp src/ui.h src/texpack.cpp src/texpack.h src/logo.cpp src/logo.h src/trace.cpp src/trace.h src/rec.cpp src/rec.h src/lens.h res/mod.rc)
target_compile_definitions(dark_messiah_vr PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_compile_options(dark_messiah_vr PRIVATE /W4 /utf-8)
target_link_libraries(dark_messiah_vr PRIVATE minhook openxr_headers d3d11 dxgi d3dcompiler gdi32 advapi32 shell32 user32 ole32 windowscodecs)
set_target_properties(dark_messiah_vr PROPERTIES PREFIX "")

# ---- Deploiement POST_BUILD (avec verification de mm.exe) ----
add_custom_command(TARGET dark_messiah_vr POST_BUILD
  COMMAND ${CMAKE_COMMAND}
    -DDLL=$<TARGET_FILE:dark_messiah_vr>
    -DINFO=${CMAKE_SOURCE_DIR}/info.json
    -DDEPLOY_DIR=${DM_DEPLOY_DIR}
    -P ${CMAKE_SOURCE_DIR}/cmake/deploy.cmake
  COMMENT "Deploiement vers ${DM_DEPLOY_DIR}"
  VERBATIM)

# ---- Lanceur en un clic (DarkMessiahVR.exe) : tache planifiee + clic auto sur "Launch with Mods" ----
add_executable(dmvr_launcher WIN32 src/launcher/launcher.cpp res/launcher.rc)
target_compile_definitions(dmvr_launcher PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_compile_options(dmvr_launcher PRIVATE /W4 /utf-8)
target_link_libraries(dmvr_launcher PRIVATE shell32 ole32 user32 advapi32 uuid)
set_target_properties(dmvr_launcher PROPERTIES OUTPUT_NAME "DarkMessiahVR")
add_custom_command(TARGET dmvr_launcher POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:dmvr_launcher> ${DM_DEPLOY_DIR}/DarkMessiahVR.exe
  COMMENT "Lanceur deploye -> ${DM_DEPLOY_DIR}/DarkMessiahVR.exe"
  VERBATIM)
