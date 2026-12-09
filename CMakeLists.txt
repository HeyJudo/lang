cmake_minimum_required(VERSION 3.16)

# Workaround for WinLibs/MinGW GCC installed under a Windows path containing spaces
# (e.g. C:/Users/First Last/.../mingw64), where ld splits default-manifest.o on whitespace.
if(WIN32 AND NOT DEFINED CMAKE_EXE_LINKER_FLAGS_INIT)
    find_program(_epsilon_gcc NAMES gcc)
    if(_epsilon_gcc AND _epsilon_gcc MATCHES " ")
        get_filename_component(_epsilon_gcc_bin "${_epsilon_gcc}" DIRECTORY)
        get_filename_component(_epsilon_mingw_root "${_epsilon_gcc_bin}" DIRECTORY)
        if(EXISTS "${_epsilon_mingw_root}/x86_64-w64-mingw32/lib")
            execute_process(
                COMMAND powershell -NoProfile -Command
                    "(New-Object -ComObject Scripting.FileSystemObject).GetFolder('${_epsilon_mingw_root}').ShortPath"
                OUTPUT_VARIABLE _epsilon_mingw_short
                OUTPUT_STRIP_TRAILING_WHITESPACE
            )
            if(_epsilon_mingw_short AND NOT _epsilon_mingw_short MATCHES " ")
                file(TO_CMAKE_PATH "${_epsilon_mingw_short}" _epsilon_mingw_short)
                set(CMAKE_EXE_LINKER_FLAGS_INIT "-B${_epsilon_mingw_short}/x86_64-w64-mingw32/lib/")
            endif()
        endif()
    endif()
endif()

project(epsilon VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_library(epsilon_core STATIC
    src/common/token.c
    src/common/console.c
    src/lexer/lexer.c
    src/parser/parser.c
    src/semantic/semantic.c
    src/interpreter/interpreter.c
)
target_include_directories(epsilon_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
if(UNIX)
    # the interpreter uses floor(), fmod() and pow() from the math library
    target_link_libraries(epsilon_core PUBLIC m)
endif()
if(MSVC)
    target_compile_options(epsilon_core PRIVATE /W4)
else()
    target_compile_options(epsilon_core PRIVATE -Wall -Wextra)
endif()

add_executable(epsilon-lexer src/lexer/lexer_main.c)
target_link_libraries(epsilon-lexer PRIVATE epsilon_core)

add_executable(epsilon-parser src/parser/parser_main.c)
target_link_libraries(epsilon-parser PRIVATE epsilon_core)

add_executable(epsilon-semantic src/semantic/semantic_main.c)
target_link_libraries(epsilon-semantic PRIVATE epsilon_core)

add_executable(epsilon src/cli/main.c)
target_link_libraries(epsilon PRIVATE epsilon_core)

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(
        NAME lexer
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_tests.py
                --suite lexer --build-dir $<TARGET_FILE_DIR:epsilon>
    )
    add_test(
        NAME parser
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_tests.py
                --suite parser --build-dir $<TARGET_FILE_DIR:epsilon>
    )
    add_test(
        NAME semantic
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_tests.py
                --suite semantic --build-dir $<TARGET_FILE_DIR:epsilon>
    )
    add_test(
        NAME interpreter
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_tests.py
                --suite interpreter --build-dir $<TARGET_FILE_DIR:epsilon>
    )
    add_test(
        NAME cli
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_tests.py
                --suite cli --build-dir $<TARGET_FILE_DIR:epsilon>
    )
    if(WIN32)
        find_program(GDB_EXECUTABLE gdb)
        if(GDB_EXECUTABLE)
            add_test(
                NAME ide_trace
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_trace.py
            )
        endif()
    endif()
endif()
