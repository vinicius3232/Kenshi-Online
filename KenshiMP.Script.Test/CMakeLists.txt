add_executable(KenshiMP.Script.Test
    main.cpp
)

target_link_libraries(KenshiMP.Script.Test PRIVATE
    KenshiMP.Script
    spdlog::spdlog
)
