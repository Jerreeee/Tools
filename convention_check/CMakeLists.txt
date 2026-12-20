cmake_minimum_required(VERSION 3.25)
project(ConventionCheck LANGUAGES CXX)

# convention_check: the coding conventions that clang-format cannot check, for any C++ project. Every rule is off
# until the project's .convention-check.yaml turns it on (`convention_check --list-rules` lists them). Built on its
# own (the tests too) or inside a project's build (add_subdirectory: the tool only, unless CONVENTION_CHECK_BUILD_TESTS).
option(CONVENTION_CHECK_BUILD_TESTS "Build and register convention_check's own tests" ${PROJECT_IS_TOP_LEVEL})

if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_executable(convention_check
  src/Main.cpp
  src/Config.cpp
  src/Yaml.cpp
  src/Patterns.cpp
  src/Tokens.cpp
  src/Statements.cpp
  src/Edits.cpp
  src/BraceRules.cpp
  src/TokenRules.cpp
  src/DeclarationRules.cpp
  src/Structure.cpp
  src/TypeFacts.cpp
  src/FunctionRules.cpp
  src/ClassRules.cpp
  src/FileRules.cpp
  src/SizeRules.cpp)
target_compile_features(convention_check PRIVATE cxx_std_23)

if(CONVENTION_CHECK_BUILD_TESTS)
  enable_testing()
  set(CONVENTION_FIXTURES ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  # The tool's tests are self-contained: the fixtures play files of small fixture projects with configurations of their
  # own (project/: the ECS repository's rules with other names; other/: another style), not of a real project.
  set(CONVENTION_CONFIG --config ${CONVENTION_FIXTURES}/project/.convention-check.yaml)
  set(CONVENTION_OTHER --config ${CONVENTION_FIXTURES}/other/.convention-check.yaml)
  set(CONVENTION_CONFIGURED ${CONVENTION_FIXTURES}/configured)
  add_test(NAME convention_check_braces
    COMMAND convention_check ${CONVENTION_CONFIG} --test-expect ${CONVENTION_FIXTURES}/Braces.cpp.txt)
  add_test(NAME convention_check_fix
    COMMAND convention_check ${CONVENTION_CONFIG} --test-fix ${CONVENTION_FIXTURES}/FixInput.cpp.txt
            ${CONVENTION_FIXTURES}/FixExpected.cpp.txt)
  add_test(NAME convention_check_rules
    COMMAND convention_check ${CONVENTION_CONFIG} --test-expect --area engine ${CONVENTION_FIXTURES}/Rules.cpp.txt)
  add_test(NAME convention_check_rules_tests
    COMMAND convention_check ${CONVENTION_CONFIG} --test-expect --area tests ${CONVENTION_FIXTURES}/RulesInTests.cpp.txt)
  add_test(NAME convention_check_functions
    COMMAND convention_check ${CONVENTION_CONFIG} --test-expect ${CONVENTION_FIXTURES}/Functions.cpp.txt)
  add_test(NAME convention_check_classes
    COMMAND convention_check ${CONVENTION_CONFIG} --test-expect ${CONVENTION_FIXTURES}/Classes.cpp.txt)
  add_test(NAME convention_check_declarations
    COMMAND convention_check ${CONVENTION_CONFIG} --test-expect ${CONVENTION_FIXTURES}/Declarations.cpp.txt)
  add_test(NAME convention_check_pointer_names
    COMMAND convention_check ${CONVENTION_CONFIG} --test-expect ${CONVENTION_FIXTURES}/PointerNames.cpp.txt)
  add_test(NAME convention_check_declarations_fix
    COMMAND convention_check ${CONVENTION_CONFIG} --test-fix ${CONVENTION_FIXTURES}/DeclFixInput.cpp.txt
            ${CONVENTION_FIXTURES}/DeclFixExpected.cpp.txt)
  add_test(NAME convention_check_crlf
    COMMAND convention_check ${CONVENTION_CONFIG} --test-expect ${CONVENTION_CONFIGURED}/Crlf.cpp.txt)
  # The file rules look at the fixture project's files (which header belongs to a source, which are public).
  foreach(played game/src/Units.cpp:FilesGame.cpp app/src/bad_name.h:FilesHeader.h lab/include/lab/Public.h:FilesPublic.h
                 tests/LinkTests.cpp:FilesTests.cpp game/src/ai/Planner.cpp:FilesNested.cpp
                 libs/net/src/Socket.cpp:FilesNetModule.cpp)
    string(REPLACE ":" ";" parts ${played})
    list(GET parts 0 played_path)
    list(GET parts 1 fixture)
    add_test(NAME convention_check_files_${fixture}
      COMMAND convention_check ${CONVENTION_CONFIG} --test-expect --path ${played_path}
              ${CONVENTION_FIXTURES}/${fixture}.txt)
  endforeach()
  foreach(played libs/net/source/Socket.cc:Socket.cc libs/net/source/sub/Codec.cc:Codec.cc
                 libs/net/inc/net/Buffer.hpp:Buffer.hpp libs/net/tests/SocketTests.cc:SocketTests.cc
                 libs/net/source/main.cc:main.cc libs/net/source/socket_pool.cc:socket_pool.cc)
    string(REPLACE ":" ";" parts ${played})
    list(GET parts 0 played_path)
    list(GET parts 1 fixture)
    add_test(NAME convention_check_other_${fixture}
      COMMAND convention_check ${CONVENTION_OTHER} --test-expect --path ${played_path}
              ${CONVENTION_FIXTURES}/other/${fixture}.txt)
  endforeach()
  # Options, areas and rules left off, with configurations of their own (configured/).
  add_test(NAME convention_check_configured
    COMMAND convention_check --config ${CONVENTION_CONFIGURED}/convention-check.yaml --test-expect --area lib
            ${CONVENTION_CONFIGURED}/Configured.cpp.txt)
  add_test(NAME convention_check_configured_off
    COMMAND convention_check --config ${CONVENTION_CONFIGURED}/nothing-on.yaml --test-expect
            ${CONVENTION_CONFIGURED}/NothingOn.cpp.txt)
  add_test(NAME convention_check_fix_tab
    COMMAND convention_check --config ${CONVENTION_CONFIGURED}/fix-tab.yaml --test-fix
            ${CONVENTION_CONFIGURED}/FixTabInput.cpp.txt ${CONVENTION_CONFIGURED}/FixTabExpected.cpp.txt)
  # The size rules: small limits, and allowances for the files the fixtures play (sized/).
  set(CONVENTION_SIZED ${CONVENTION_FIXTURES}/sized)
  add_test(NAME convention_check_sizes
    COMMAND convention_check --config ${CONVENTION_SIZED}/.convention-check.yaml --test-expect --path game/src/Sized.cpp
            ${CONVENTION_SIZED}/Sizes.cpp.txt)
  add_test(NAME convention_check_sizes_header
    COMMAND convention_check --config ${CONVENTION_SIZED}/.convention-check.yaml --test-expect
            --path game/include/game/Big.h ${CONVENTION_SIZED}/BigHeader.h.txt)
  # Allowed code is not reported and leaves the exit code 0; an error makes it 1 (the fixture over its limit).
  add_test(NAME convention_check_sizes_allowed_pass
    COMMAND convention_check --config ${CONVENTION_SIZED}/.convention-check.yaml ${CONVENTION_SIZED}/game)
  set_tests_properties(convention_check_sizes_allowed_pass PROPERTIES FAIL_REGULAR_EXPRESSION "Listed")
  add_test(NAME convention_check_sizes_errors_fail
    COMMAND convention_check --config ${CONVENTION_SIZED}/.convention-check.yaml ${CONVENTION_SIZED}/game_errors)
  set_tests_properties(convention_check_sizes_errors_fail PROPERTIES WILL_FAIL TRUE)
  add_test(NAME convention_check_sizes_baseline
    COMMAND convention_check --config ${CONVENTION_SIZED}/.convention-check.yaml --size-baseline
            ${CONVENTION_SIZED}/game_errors)
  set_tests_properties(convention_check_sizes_baseline PROPERTIES PASS_REGULAR_EXPRESSION
    "- {path: game_errors/src/Long.cpp, function: \"Long\", allow: \\[lines\\], reason: \"existing. not yet reviewed\"}")
  # A function allowed its lines and not its nesting: the nesting alone is an error.
  add_test(NAME convention_check_sizes_unallowed_measure
    COMMAND convention_check --config ${CONVENTION_SIZED}/.convention-check.yaml
            ${CONVENTION_SIZED}/game_errors/src/Nested.cpp)
  set_tests_properties(convention_check_sizes_unallowed_measure PROPERTIES
    PASS_REGULAR_EXPRESSION "function ListedNested has nesting 3 deep; the limit is 2"
    FAIL_REGULAR_EXPRESSION "ListedNested has [0-9]+ lines")
  add_test(NAME convention_check_bad_allowance
    COMMAND convention_check --config ${CONVENTION_SIZED}/bad-allowance.yaml --test-expect
            ${CONVENTION_CONFIGURED}/NothingOn.cpp.txt)
  set_tests_properties(convention_check_bad_allowance PROPERTIES
    PASS_REGULAR_EXPRESSION "line 4: an allowance for a class has no measure 'lines'")
  add_test(NAME convention_check_unknown_measure
    COMMAND convention_check --config ${CONVENTION_SIZED}/unknown-measure.yaml --test-expect
            ${CONVENTION_CONFIGURED}/NothingOn.cpp.txt)
  set_tests_properties(convention_check_unknown_measure PROPERTIES
    PASS_REGULAR_EXPRESSION "line 3: an allowance for a function has no measure 'width'")
  # An allowance in the old form (sizes, approved) is refused, and the message names the new form.
  add_test(NAME convention_check_old_allowance
    COMMAND convention_check --config ${CONVENTION_SIZED}/old-allowance.yaml --test-expect
            ${CONVENTION_CONFIGURED}/NothingOn.cpp.txt)
  set_tests_properties(convention_check_old_allowance PROPERTIES
    PASS_REGULAR_EXPRESSION "line 4: an allowance has no sizes or approved any more \\(the old form\\).*allow: \\[")
  # A configuration with a mistake is refused, with the line.
  add_test(NAME convention_check_bad_rule
    COMMAND convention_check --config ${CONVENTION_CONFIGURED}/bad-rule.yaml --test-expect
            ${CONVENTION_CONFIGURED}/NothingOn.cpp.txt)
  set_tests_properties(convention_check_bad_rule PROPERTIES
    PASS_REGULAR_EXPRESSION "line 4: unknown rule 'enums.enum-klass'")
  add_test(NAME convention_check_bad_value
    COMMAND convention_check --config ${CONVENTION_CONFIGURED}/bad-value.yaml --test-expect
            ${CONVENTION_CONFIGURED}/NothingOn.cpp.txt)
  set_tests_properties(convention_check_bad_value PROPERTIES
    PASS_REGULAR_EXPRESSION "line 3: braces.if.style is one of as-needed\\|always")
endif()
