add_executable(nettest main.cpp)
target_link_libraries(nettest PRIVATE samp_net pthread)
target_compile_options(nettest PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/../../net/compat/net_compat.h -Wno-write-strings)
