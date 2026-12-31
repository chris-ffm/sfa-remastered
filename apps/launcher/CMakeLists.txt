# launcher of sfa-game: set up game data, basic settings, info and licences
include(FetchContent)
FetchContent_Declare(Freetype
  URL https://github.com/freetype/freetype/archive/refs/tags/VER-2-13-3.tar.gz
  URL_HASH SHA256=bc5c898e4756d373e0d991bab053036c5eb2aa7c0d5c67e8662ddc6da40c4103
  OVERRIDE_FIND_PACKAGE)
FetchContent_Declare(RmlUi
  URL https://github.com/mikke89/RmlUi/archive/refs/tags/6.3.tar.gz
  URL_HASH SHA256=d977298bb6147610e5984d5db85ddf284020d655a8713913f6982074f1dbdede)
set(BUILD_SHARED_LIBS OFF)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
foreach(SFA_PART ZLIB BZIP2 PNG HARFBUZZ BROTLI)
  set(FT_DISABLE_${SFA_PART} ON)
endforeach()
set(RMLUI_PRECOMPILED_HEADERS OFF)
FetchContent_MakeAvailable(Freetype)
if(NOT TARGET Freetype::Freetype)
  add_library(Freetype::Freetype ALIAS freetype)
endif()
FetchContent_MakeAvailable(RmlUi)
set_property(DIRECTORY ${freetype_SOURCE_DIR} PROPERTY EXCLUDE_FROM_ALL ON)
set_property(DIRECTORY ${rmlui_SOURCE_DIR} PROPERTY EXCLUDE_FROM_ALL ON)

get_target_property(SFA_RMLUI_INCLUDES rmlui_core INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(rmlui_core PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${SFA_RMLUI_INCLUDES}")   # warnings of third party headers

# window and OpenGL binding from the RmlUi source tree (third party code, without our warning level)
add_library(sfa_rmlui_backend STATIC ${rmlui_SOURCE_DIR}/Backends/RmlUi_Platform_SDL.cpp ${rmlui_SOURCE_DIR}/Backends/RmlUi_Renderer_GL3.cpp)
target_include_directories(sfa_rmlui_backend SYSTEM PUBLIC ${rmlui_SOURCE_DIR}/Backends)
target_compile_definitions(sfa_rmlui_backend PUBLIC RMLUI_SDL_VERSION_MAJOR=3)
target_link_libraries(sfa_rmlui_backend PUBLIC RmlUi::Core SDL3::SDL3 PRIVATE ${CMAKE_DL_LIBS})

add_library(sfa_launcher STATIC launcher.cpp)
target_include_directories(sfa_launcher PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_compile_definitions(sfa_launcher PRIVATE SFA_VERSION="${sfa_VERSION}")
target_link_libraries(sfa_launcher PUBLIC sfa_engine sfa_setup PRIVATE sfa_rmlui_backend sfa_warnings)

# embed the files into the program
foreach(SFA_FILE launcher.rml launcher.rcss stars.png fonts/inter-regular.ttf fonts/inter-semibold.ttf ../../packaging/icon/plain-256.png ../../packaging/icon/sfa-128.png ../../packaging/third_party.tsv ship_models.tsv)
  set(SFA_PATH ${CMAKE_CURRENT_SOURCE_DIR}/${SFA_FILE})
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SFA_PATH})
  file(READ ${SFA_PATH} SFA_HEX HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," SFA_BYTES "${SFA_HEX}")
  get_filename_component(SFA_NAME ${SFA_FILE} NAME)
  string(REGEX REPLACE "[-.]" "_" SFA_NAME ${SFA_NAME})
  file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${SFA_NAME}.inc CONTENT "${SFA_BYTES}\n")
endforeach()
