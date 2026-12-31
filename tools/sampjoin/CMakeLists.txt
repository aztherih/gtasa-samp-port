add_executable(sampjoin main.cpp)
target_link_libraries(sampjoin PRIVATE samp_network pthread)
target_compile_options(sampjoin PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/../../net/compat/net_compat.h -Wno-write-strings)
