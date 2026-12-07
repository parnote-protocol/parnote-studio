# Separate-TU ImPlot dependency (MIT license, SHA256 verified), compiled into
# static library parnote_plot and linked ONLY into the GUI binary.

include(FetchContent)
include(FetchContentBundled)
set(FETCHCONTENT_QUIET ON)

fetch_content_bundled(implot implot)
FetchContent_Declare(implot
  URL https://github.com/epezent/implot/archive/refs/tags/v1.1.tar.gz
  URL_HASH SHA256=f13e1e111db2df1687e1568644429c2184eb5115867dc76bb0a8bd17a2e72ae8
  SYSTEM
)
FetchContent_MakeAvailable(implot)

add_library(parnote_plot STATIC
  ${implot_SOURCE_DIR}/implot.cpp
  ${implot_SOURCE_DIR}/implot_items.cpp
  ${PROJECT_SOURCE_DIR}/src/parnote_plot_edge.cpp
)
target_include_directories(parnote_plot SYSTEM PRIVATE ${implot_SOURCE_DIR})
target_include_directories(parnote_plot PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(parnote_plot PRIVATE imgui)
target_compile_options(parnote_plot PRIVATE
  $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions;-fno-rtti;-fno-threadsafe-statics>
)
