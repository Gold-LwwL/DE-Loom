enable_testing()

add_executable(test_event_bus test_event_bus.cc)
add_executable(test_event_store test_event_store.cc)

target_link_libraries(test_event_bus PRIVATE loom-platform)
target_link_libraries(test_event_store PRIVATE loom-platform)

add_test(NAME event_bus COMMAND test_event_bus)
add_test(NAME event_store COMMAND test_event_store)
