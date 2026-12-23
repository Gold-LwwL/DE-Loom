enable_testing()

# Tests use plain assert() as their assertion mechanism. Release builds define
# NDEBUG, which would compile every assertion out and make the suite vacuous.
# Applies to all test targets defined in this directory.
add_compile_options(-UNDEBUG)

add_executable(test_event_bus test_event_bus.cc)
add_executable(test_event_store test_event_store.cc)
add_executable(test_task_store test_task_store.cc)
target_link_libraries(test_task_store PRIVATE loom-task)
add_executable(test_desktop test_desktop.cc)

target_link_libraries(test_event_bus PRIVATE loom-platform)
target_link_libraries(test_event_store PRIVATE loom-platform)
target_link_libraries(test_desktop PRIVATE loom-desktop-core)
add_executable(test_desktop_layout test_desktop_layout.cc)
target_link_libraries(test_desktop_layout PRIVATE loom-graphics)
add_executable(test_desktop_bootstrap test_desktop_bootstrap.cc)
target_link_libraries(test_desktop_bootstrap PRIVATE loom-desktop-core)
add_executable(test_desktop_integration test_desktop_integration.cc)
target_link_libraries(test_desktop_integration PRIVATE loom-desktop-core)

add_executable(test_graphics test_graphics.cc)
add_executable(test_brain test_brain.cc)
add_executable(test_interaction test_interaction.cc)
add_executable(test_object test_object.cc)
add_executable(test_scheduler test_scheduler.cc)
add_executable(test_editor test_editor.cc)
add_executable(test_manual test_manual.cc)
target_link_libraries(test_manual PRIVATE loom-manual)
add_executable(test_integration test_integration.cc)
add_executable(test_schema_migration test_schema_migration.cc)
add_executable(test_runtime test_runtime.cc)
add_executable(test_session_runtime test_session_runtime.cc)
target_link_libraries(test_session_runtime PRIVATE loom-desktop-core)
add_executable(test_desktop_e2e test_desktop_e2e.cc)
target_link_libraries(test_desktop_e2e PRIVATE loom-desktop-core)
add_executable(test_app_lifecycle test_app_lifecycle.cc)
target_link_libraries(test_app_lifecycle PRIVATE loom-desktop-core)
add_executable(test_persist test_persist.cc)
target_link_libraries(test_persist PRIVATE loom-desktop-core)
add_executable(multiwin_tool multiwin.cc)
target_link_libraries(multiwin_tool PRIVATE X11::X11)
add_executable(test_multiwin test_multiwin.cc)
target_link_libraries(test_multiwin PRIVATE loom-desktop-core)
add_executable(test_timeline test_timeline.cc)
target_link_libraries(test_timeline PRIVATE loom-desktop-core)
add_executable(test_crash test_crash.cc)
target_link_libraries(test_crash PRIVATE loom-desktop-core)
add_executable(test_recovery test_recovery.cc)
target_link_libraries(test_recovery PRIVATE loom-desktop-core)
add_executable(test_p0_runtime test_p0_runtime.cc)
target_link_libraries(test_p0_runtime PRIVATE loom-desktop-core)

target_link_libraries(test_graphics PRIVATE loom-graphics)

add_executable(test_graphics3d test_graphics3d.cc)
target_link_libraries(test_brain PRIVATE loom-brain-core)
target_link_libraries(test_interaction PRIVATE loom-interaction)
target_link_libraries(test_object PRIVATE loom-object)
target_link_libraries(test_scheduler PRIVATE loom-schedule)
target_link_libraries(test_editor PUBLIC loom-editor)

target_link_libraries(test_graphics3d PRIVATE loom-graphics3d)
target_link_libraries(test_integration PRIVATE loom-integration)
target_link_libraries(test_schema_migration PRIVATE loom-platform)
target_link_libraries(test_runtime PRIVATE loom-runtime)

add_test(NAME event_bus COMMAND test_event_bus)
add_test(NAME event_store COMMAND test_event_store)
add_test(NAME task_store COMMAND test_task_store)
add_test(NAME desktop COMMAND test_desktop)
add_test(NAME desktop_layout COMMAND test_desktop_layout)
add_test(NAME desktop_bootstrap COMMAND test_desktop_bootstrap)
add_test(NAME desktop_integration COMMAND test_desktop_integration)
add_test(NAME graphics COMMAND test_graphics)

add_test(NAME graphics3d COMMAND test_graphics3d)
add_test(NAME task_state_machine COMMAND test_brain)
add_test(NAME interaction COMMAND test_interaction)
add_test(NAME object COMMAND test_object)
add_test(NAME scheduler COMMAND test_scheduler)
add_test(NAME editor COMMAND test_editor)
add_test(NAME manual COMMAND test_manual)
add_test(NAME integration COMMAND test_integration)
add_test(NAME schema_migration COMMAND test_schema_migration)
add_test(NAME runtime COMMAND test_runtime)
add_test(NAME session_runtime COMMAND test_session_runtime)
add_test(NAME desktop_e2e COMMAND test_desktop_e2e)
add_test(NAME app_lifecycle COMMAND test_app_lifecycle)
add_test(NAME persist COMMAND test_persist)
add_test(NAME multiwin COMMAND test_multiwin)
add_test(NAME timeline COMMAND test_timeline)
add_test(NAME crash COMMAND test_crash)
add_test(NAME recovery COMMAND test_recovery)
add_test(NAME p0_runtime COMMAND test_p0_runtime)

# X11 integration wrappers (P0-F): run the X11 tooling only when a DISPLAY
# is available and the tool exists; otherwise SKIP so the suite remains
# meaningful in headless build environments while keeping P0-A/P0-C coverage
# reproducible in real X11 sessions.
set(LOOM_TOOLS_DIR "${CMAKE_CURRENT_BINARY_DIR}/../tools")
add_test(NAME x11_basic_window
  COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/x11_wrapper.sh"
           "${LOOM_TOOLS_DIR}/x11-basic-window" --width 400 --height 300 --selftest)
add_test(NAME x11_reparent
  COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/x11_wrapper.sh" "${LOOM_TOOLS_DIR}/reparent-test"
           --launch xterm)
add_test(NAME x11_input_focus
  COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/x11_wrapper.sh" "${LOOM_TOOLS_DIR}/xintest")
