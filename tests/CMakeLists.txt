enable_testing()

add_executable(test_event_bus test_event_bus.cc)
add_executable(test_event_store test_event_store.cc)
add_executable(test_desktop test_desktop.cc)

target_link_libraries(test_event_bus PRIVATE loom-platform)
target_link_libraries(test_event_store PRIVATE loom-platform)
target_link_libraries(test_desktop PRIVATE loom-desktop-core)

add_executable(test_graphics test_graphics.cc)
add_executable(test_brain test_brain.cc)
add_executable(test_interaction test_interaction.cc)
add_executable(test_object test_object.cc)

target_link_libraries(test_graphics PRIVATE loom-graphics)
target_link_libraries(test_brain PRIVATE loom-brain-core)
target_link_libraries(test_interaction PRIVATE loom-interaction)
target_link_libraries(test_object PRIVATE loom-object)

add_test(NAME event_bus COMMAND test_event_bus)
add_test(NAME event_store COMMAND test_event_store)
add_test(NAME desktop COMMAND test_desktop)
add_test(NAME graphics COMMAND test_graphics)
add_test(NAME task_state_machine COMMAND test_brain)
add_test(NAME interaction COMMAND test_interaction)
add_test(NAME object COMMAND test_object)
