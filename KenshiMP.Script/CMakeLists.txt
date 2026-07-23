add_library(KenshiMP.Script STATIC
    src/script_engine.cpp
    src/script_bindings.cpp
)

target_include_directories(KenshiMP.Script PUBLIC include)
target_link_libraries(KenshiMP.Script PUBLIC quickjs spdlog::spdlog)
