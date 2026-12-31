# Remaster view for sfa-game (build option SFA_REMASTER): reads the port libraries, the port does not know it.
add_library(sfa_remaster STATIC display.cpp alert_light.cpp backlight.cpp settings.cpp gl.cpp screen2d.cpp scene_target.cpp space_renderer.cpp star_sky.cpp body_spheres.cpp effects.cpp texture_enhance.cpp
    text_renderer.cpp vector_graphics.cpp symbol_renderer.cpp wire_renderer.cpp plan_renderer.cpp globe_renderer.cpp mission_title.cpp passage.cpp chase_camera.cpp camera_shots.cpp hud_glitch.cpp frame_bench.cpp console_view.cpp foreign_model.cpp model_library.cpp nif.cpp tga.cpp zip.cpp weapon_sounds.cpp wreckage.cpp ship_lights.cpp warp_streaks.cpp lens_flare.cpp planet_surface.cpp asteroid.cpp deep_sky.cpp ../mesh_upscale.cpp)
add_subdirectory(../weaponfx weaponfx)
target_include_directories(sfa_remaster PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_BINARY_DIR})
target_include_directories(sfa_remaster SYSTEM PRIVATE ${imgui_SOURCE_DIR})   # stb_truetype
target_link_libraries(sfa_remaster PUBLIC sfa_engine SDL3::SDL3 weaponfx PRIVATE sfa_warnings)

target_compile_definitions(sfa_remaster PRIVATE SFA_VERSION="${sfa_VERSION}")   # version line of the main menu

# embed the fonts into the program, so that they do not depend on the working folder
foreach(SFA_FONT sfa-michroma/sfa-michroma-bold.ttf montalban/montalban-bold.otf)
    set(SFA_FONT_FILE ${CMAKE_CURRENT_SOURCE_DIR}/../fonts/${SFA_FONT})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SFA_FONT_FILE})
    file(READ ${SFA_FONT_FILE} SFA_FONT_HEX HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," SFA_FONT_BYTES "${SFA_FONT_HEX}")
    get_filename_component(SFA_FONT_NAME ${SFA_FONT} NAME_WE)
    string(REPLACE "-" "_" SFA_FONT_NAME ${SFA_FONT_NAME})
    file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${SFA_FONT_NAME}.inc CONTENT "${SFA_FONT_BYTES}\n")
endforeach()
