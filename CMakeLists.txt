cmake_minimum_required(VERSION 3.10)
project (cshell LANGUAGES C) 

set(TARGET cshell)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(INCLUDE_DIR "./include")
set(SRC_DIR "./src")

file(GLOB SOURCES ${SRC_DIR}/*.c)
file(GLOB HEADERS ${INCLUDE_DIR}/*.h)

add_executable(${TARGET} ${SOURCES} ${HEADERS})
target_include_directories(${TARGET} PRIVATE ${INCLUDE_DIR})

find_library(READLINE_LIB readline)
if(NOT READLINE_LIB)
		message(FATAL_ERROR "libreadline not found.")
endif()
target_link_libraries(${TARGET} PRIVATE ${READLINE_LIB})

enable_testing()

add_executable(tokenizer_parser_tests
    test/tokenizer_parser_tests.c
    src/tokenizer.c
    src/parser.c)
target_include_directories(tokenizer_parser_tests PRIVATE ${INCLUDE_DIR})
add_test(NAME tokenizer_parser_tests COMMAND tokenizer_parser_tests)

add_executable(exec_tests
    test/exec_tests.c
    src/tokenizer.c
    src/parser.c
    src/exec.c
    src/builtins.c)
target_include_directories(exec_tests PRIVATE ${INCLUDE_DIR})
target_link_libraries(exec_tests PRIVATE ${READLINE_LIB})
add_test(NAME exec_tests COMMAND exec_tests)
