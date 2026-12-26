add_executable(simple_terminal simple_terminal.c)
target_link_libraries(simple_terminal PRIVATE escapade)
set_target_properties(simple_terminal PROPERTIES
    C_STANDARD          11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS        OFF
)
target_compile_options(simple_terminal PRIVATE
    $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic>
    $<$<C_COMPILER_ID:MSVC>:/W4>
)
install(TARGETS simple_terminal RUNTIME DESTINATION bin)

add_executable(cpp_terminal cpp_terminal.cpp)
target_link_libraries(cpp_terminal PRIVATE escapade)
set_target_properties(cpp_terminal PROPERTIES
    CXX_STANDARD          17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS        OFF
)
target_compile_options(cpp_terminal PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic -fno-exceptions -fno-rtti>
    $<$<CXX_COMPILER_ID:MSVC>:/W4>
)
install(TARGETS cpp_terminal RUNTIME DESTINATION bin)

add_executable(demo_reel demo_reel.c)
target_link_libraries(demo_reel PRIVATE escapade)
if(UNIX)
    target_link_libraries(demo_reel PRIVATE m)
endif()
set_target_properties(demo_reel PROPERTIES
    C_STANDARD          11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS        OFF
)
target_compile_options(demo_reel PRIVATE
    $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic>
    $<$<C_COMPILER_ID:MSVC>:/W4>
)
install(TARGETS demo_reel RUNTIME DESTINATION bin)

add_executable(graphics_demo graphics_demo.c)
target_link_libraries(graphics_demo PRIVATE escapade)
set_target_properties(graphics_demo PROPERTIES
    C_STANDARD          11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS        OFF
)
target_compile_options(graphics_demo PRIVATE
    $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic>
    $<$<C_COMPILER_ID:MSVC>:/W4>
)
install(TARGETS graphics_demo RUNTIME DESTINATION bin)

if(ESC_BUILD_TELNET)
    add_executable(telnet_client telnet_client.c)
    target_link_libraries(telnet_client PRIVATE ESCapade::telnet)
    set_target_properties(telnet_client PROPERTIES
        C_STANDARD          11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS        OFF
    )
    target_compile_options(telnet_client PRIVATE
        $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic>
        $<$<C_COMPILER_ID:MSVC>:/W4>
    )
    install(TARGETS telnet_client RUNTIME DESTINATION bin)
endif()

if(ESC_BUILD_GL_RENDERER AND ESC_BUILD_FONTS AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(OpenGL)
    find_library(ESC_EGL_LIBRARY EGL)
    if(OpenGL_FOUND AND ESC_EGL_LIBRARY)
        add_executable(gl_terminal gl_terminal.c)
        target_compile_definitions(gl_terminal PRIVATE ESC_HAVE_GL=1 ESC_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
        target_link_libraries(gl_terminal PRIVATE escapade ${ESC_EGL_LIBRARY} OpenGL::GL)
        set_target_properties(gl_terminal PROPERTIES
            C_STANDARD          11
            C_STANDARD_REQUIRED ON
            C_EXTENSIONS        OFF
        )
        target_compile_options(gl_terminal PRIVATE
            $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic>
        )
        install(TARGETS gl_terminal RUNTIME DESTINATION bin)
    endif()
endif()
