enable_testing()

add_executable(test_event_bus test_event_bus.cc)
add_executable(test_event_store test_event_store.cc)
add_executable(test_desktop test_desktop.cc)

target_link_libraries(test_event_bus PRIVATE loom-platform)
target_link_libraries(test_event_store PRIVATE loom-platform)
target_link_libraries(test_desktop PRIVATE loom-desktop-core)

add_test(NAME event_bus COMMAND test_event_bus)
add_test(NAME event_store COMMAND test_event_store)
add_test(NAME desktop COMMAND test_desktop)
