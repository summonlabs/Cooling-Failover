# One program for each promise of the README. Every case makes its files in a
# folder nobody else uses (scratch.hpp). No case has a time limit.
foreach(subject IN ITEMS eligibility evidence transition recovery retention store damage
                         commit paths tool)
  set(contract_target test_contract_${subject})
  if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${contract_target}.cpp")
    continue()
  endif()
  if(subject STREQUAL "tool" AND NOT COOLING_FAILOVER_BUILD_TOOLS)
    continue()
  endif()
  add_executable(${contract_target} ${contract_target}.cpp contract_main.cpp end_children.cpp)
  target_link_libraries(${contract_target} PRIVATE cf_test_support)
  target_include_directories(${contract_target} PRIVATE "${PROJECT_SOURCE_DIR}/tests")
  if(subject STREQUAL "tool")
    add_dependencies(${contract_target} cfctl)
    target_compile_definitions(${contract_target} PRIVATE
                               PROGRAM_CFCTL="$<TARGET_FILE:cfctl>")
  endif()
  cf_apply_warnings(${contract_target})
  add_test(NAME ${contract_target} COMMAND ${contract_target})
  set_tests_properties(${contract_target} PROPERTIES TIMEOUT 0)
endforeach()
