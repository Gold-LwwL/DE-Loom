find_package(PkgConfig REQUIRED)

add_executable(x11-basic-window x11_basic_window.cc)
add_executable(reparent-test reparent_test.cc)
add_executable(xintest xintest.cc)
add_executable(brain-prototype brain_prototype.cc)
add_executable(loom-desktop loom_desktop.cc)
add_executable(loom-render loom_render.cc)

target_include_directories(x11-basic-window PRIVATE loom-x11)
target_include_directories(reparent-test PRIVATE loom-x11)
target_include_directories(xintest PRIVATE loom-x11)

target_link_libraries(x11-basic-window PRIVATE loom-x11)
target_link_libraries(reparent-test PRIVATE loom-x11)
target_link_libraries(xintest PRIVATE loom-x11 Xtst)
target_link_libraries(brain-prototype PRIVATE loom-platform)
target_link_libraries(loom-desktop PRIVATE loom-desktop-core)
target_link_libraries(loom-render PRIVATE loom-desktop-core)
