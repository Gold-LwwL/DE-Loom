# P1.4: true 3D graphics layer over X11 + GLX (OpenGL core, minimal).
# The 3D scene/scene-graph/camera math is pure C++ and unit-tested without a
# display; the GLX context and spatial render loop run against a real X11 +
# GLX session when available.

find_package(Threads REQUIRED)

add_library(loom-graphics3d STATIC
  src/gl_context.cc
  src/camera.cc
  src/scene.cc
  src/renderer.cc
)

target_include_directories(loom-graphics3d PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(loom-graphics3d PUBLIC
  X11::X11
  loom-x11
  Threads::Threads
  GL::GL
  GL::GLX
)
