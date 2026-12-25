# Lua has no CMake build of its own, so we describe one here.
#
# Only the core and the libraries a script node is allowed to see are compiled. `io`,
# `os`, `package` and `debug` are left out entirely rather than opened and then hidden:
# a sandbox that is missing from the binary cannot be talked back into existence. That
# also means linit.c is not built -- the node opens the libraries it wants by hand.

set(MOPS_LUA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/lua")

if(NOT EXISTS "${MOPS_LUA_DIR}/lua.h")
    message(FATAL_ERROR "Lua submodule missing. Run: git submodule update --init --recursive")
endif()

set(MOPS_LUA_CORE
    lapi.c lcode.c lctype.c ldebug.c ldo.c ldump.c lfunc.c lgc.c llex.c lmem.c
    lobject.c lopcodes.c lparser.c lstate.c lstring.c ltable.c ltm.c lundump.c
    lvm.c lzio.c lauxlib.c)

set(MOPS_LUA_LIBS
    lbaselib.c lcorolib.c lmathlib.c lstrlib.c ltablib.c lutf8lib.c)

list(TRANSFORM MOPS_LUA_CORE PREPEND "${MOPS_LUA_DIR}/")
list(TRANSFORM MOPS_LUA_LIBS PREPEND "${MOPS_LUA_DIR}/")

add_library(lua STATIC ${MOPS_LUA_CORE} ${MOPS_LUA_LIBS})

target_include_directories(lua SYSTEM PUBLIC "${MOPS_LUA_DIR}")
set_target_properties(lua PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)

# Left as plain ISO C on purpose: LUA_USE_POSIX only buys features that live in the
# libraries we do not build. Compiled as C, Lua signals errors with longjmp, which is
# why everything the audio thread asks of it goes through lua_pcall (see ScriptNode.cpp).

if(NOT MSVC)
    target_compile_options(lua PRIVATE -w)
endif()
