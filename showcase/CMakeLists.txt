# Platform- and renderer-agnostic showcase library shared by desktop (strata_sandbox) and browser (strata_web_demo).

add_library(strata_showcase STATIC
    app.cpp
    app.hpp
)

target_include_directories(strata_showcase PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/.."
)

target_link_libraries(strata_showcase PUBLIC
    strata::strata
)

target_link_libraries(strata_showcase PRIVATE
    $<BUILD_INTERFACE:strata_options>
)

if(STRATA_PCH)
    target_precompile_headers(strata_showcase PRIVATE <strata/strata.hpp>)
endif()
