# Minimal embeddable build of QuickJS-ng, vendored for KenshiMP.Script.
#
# This is NOT the upstream quickjs-ng CMakeLists.txt. The upstream build
# script produces a `qjs` CLI, `qjsc` compiler, test binaries, and libc
# bindings that KenshiMP.Server has no use for. Only the four core
# interpreter sources are needed to embed a JS engine, so this file
# builds just that as a single static library, matching how the sibling
# lib/enet, lib/minhook, lib/spdlog folders are vendored in this repo.
#
# Source: https://github.com/quickjs-ng/quickjs (v0.10.1), trimmed to
# quickjs.c/h, cutils.c/h, libregexp.c/h(+opcode), libunicode.c/h(+table),
# xsum.c/h, list.h, quickjs-atom.h, quickjs-opcode.h, quickjs-c-atomics.h,
# builtin-array-fromasync.h, LICENSE, README.md.

add_library(quickjs STATIC
    quickjs.c
    cutils.c
    libregexp.c
    libunicode.c
    xsum.c
)

target_include_directories(quickjs PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_compile_definitions(quickjs PRIVATE
    _CRT_SECURE_NO_WARNINGS
)

if(MSVC)
    # QuickJS relies on GCC/Clang statement-expression and computed-goto
    # extensions being absent under MSVC; it already guards those internally.
    # Silence unavoidable upstream warnings instead of fighting them via /W4.
    target_compile_options(quickjs PRIVATE /wd4244 /wd4267 /wd4996 /wd4018 /wd4146 /wd4310)
else()
    target_compile_options(quickjs PRIVATE -Wno-array-bounds -Wno-format-truncation)
endif()
