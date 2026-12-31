cmake_minimum_required(VERSION 3.16)
project(samp_net CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# The SA-MP wire protocol (copied from SampSourceClone src/protocol).
add_library(samp_proto STATIC
    protocol/sha1.cpp
    protocol/samp_key.cpp
    protocol/remote_sync.cpp
    protocol/reliability_frame.cpp
)
target_include_directories(samp_proto PUBLIC protocol/include)
target_compile_features(samp_proto PUBLIC cxx_std_20)

# RakNet 3.x client transport (copied from SampSourceClone src/raknet).
set(RAKNET_SOURCES
    raknet/Source/BitStream.cpp
    raknet/Source/CheckSum.cpp
    raknet/Source/DS_ByteQueue.cpp
    raknet/Source/DS_HuffmanEncodingTree.cpp
    raknet/Source/DataBlockEncryptor.cpp
    raknet/Source/DatagramEncoder.cpp
    raknet/Source/EncodeClassName.cpp
    raknet/Source/GetTime.cpp
    raknet/Source/InternalPacketPool.cpp
    raknet/Source/LinuxStrings.cpp
    raknet/Source/NetworkIDGenerator.cpp
    raknet/Source/NetworkTypes.cpp
    raknet/Source/PacketLogger.cpp
    raknet/Source/PluginInterface.cpp
    raknet/Source/RPCMap.cpp
    raknet/Source/RakClient.cpp
    raknet/Source/RakNetStatistics.cpp
    raknet/Source/RakPeer.cpp
    raknet/Source/RakSleep.cpp
    raknet/Source/Rand.cpp
    raknet/Source/ReliabilityLayer.cpp
    raknet/Source/SHA1.cpp
    raknet/Source/SimpleMutex.cpp
    raknet/Source/SocketLayer.cpp
    raknet/Source/StringCompressor.cpp
    raknet/Source/StringTable.cpp
    raknet/Source/TEABlockEncryptor.cpp
    raknet/Source/_findfirst.cpp
    raknet/Source/rijndael.cpp
)

add_library(samp_raknet_client STATIC ${RAKNET_SOURCES})
target_include_directories(samp_raknet_client PUBLIC
    compat
    raknet/Include
    raknet/Source
)
target_include_directories(samp_raknet_client PRIVATE protocol/include)
target_compile_definitions(samp_raknet_client PUBLIC SAMP_RAKNET_CLIENT SAMP_RAKNET_PACKED_STATISTICS)
target_compile_options(samp_raknet_client PRIVATE
    -include ${CMAKE_CURRENT_SOURCE_DIR}/compat/net_compat.h
    -Wno-write-strings -Wno-narrowing -Wno-cast-qual -Wno-unused-value
    -Wno-format -Wno-deprecated-declarations -Wno-register
)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
    target_compile_options(samp_raknet_client PRIVATE -fpermissive)
endif()
# RakNet 3.x predates C++17; keep its dialect at C++17.
set_target_properties(samp_raknet_client PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

add_library(samp_net INTERFACE)
target_link_libraries(samp_net INTERFACE samp_proto samp_raknet_client)

# App-layer network wrapper: one SampNetwork class for Android and headless Linux.
add_library(samp_network STATIC app/SampNetwork.cpp)
target_include_directories(samp_network PUBLIC app)
target_link_libraries(samp_network PUBLIC samp_net)
target_compile_options(samp_network PRIVATE
    -include ${CMAKE_CURRENT_SOURCE_DIR}/compat/net_compat.h
    -Wno-write-strings -Wno-narrowing -Wno-cast-qual -Wno-unused-value
    -Wno-format -Wno-deprecated-declarations -Wno-register
)

if(NOT ANDROID)
    option(SAMP_NET_BUILD_TOOLS "Build the headless Linux network tools" ON)
    if(SAMP_NET_BUILD_TOOLS)
        add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../tools/nettest ${CMAKE_CURRENT_BINARY_DIR}/nettest)
        add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../tools/sampjoin ${CMAKE_CURRENT_BINARY_DIR}/sampjoin)
    endif()
endif()
