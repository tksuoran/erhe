set(_target "erhe_net")
add_library(${_target})
add_library(erhe::net ALIAS ${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_net/client.cpp
    erhe_net/client.hpp
    erhe_net/connection.cpp
    erhe_net/connection.hpp
    erhe_net/datagram_socket.cpp
    erhe_net/datagram_socket.hpp
    erhe_net/local_address.cpp
    erhe_net/local_address.hpp
    erhe_net/net_log.cpp
    erhe_net/net_log.hpp
    erhe_net/net_common.cpp
    erhe_net/net_os.hpp
    erhe_net/poll_sockets.cpp
    erhe_net/poll_sockets.hpp
    erhe_net/port_mapping.hpp
    erhe_net/port_mapping_status.cpp
    erhe_net/ring_buffer.cpp
    erhe_net/ring_buffer.hpp
    erhe_net/server.cpp
    erhe_net/server.hpp
    erhe_net/shared_key.cpp
    erhe_net/shared_key.hpp
    erhe_net/socket.cpp
    erhe_net/socket.hpp
    erhe_net/tls.hpp
    erhe_net/tls_connection.cpp
    erhe_net/tls_connection.hpp
)

if (ERHE_TARGET_OS_WINDOWS)
    target_link_libraries(${_target} PUBLIC ws2_32.lib iphlpapi.lib)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_net/net_windows.cpp
    )
endif ()

if (ERHE_TARGET_OS_LINUX OR ERHE_TARGET_OS_OSX OR ERHE_TARGET_OS_ANDROID)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_net/net_unix.cpp
    )
endif ()

# Opens a port in the router; the packages are not built for Android
if (NOT ERHE_TARGET_OS_ANDROID)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_net/http_exchange.cpp
        erhe_net/http_exchange.hpp
        erhe_net/nat_pmp.cpp
        erhe_net/nat_pmp.hpp
        erhe_net/port_mapping.cpp
        erhe_net/request_limit.cpp
        erhe_net/request_limit.hpp
        erhe_net/udp_exchange.cpp
        erhe_net/udp_exchange.hpp
        erhe_net/upnp_router.cpp
        erhe_net/upnp_router.hpp
    )
    target_link_libraries(${_target} PRIVATE libnatpmp::natpmp miniupnpc::miniupnpc)
else ()
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_net/port_mapping_unavailable.cpp
    )
endif ()

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_target}
    PUBLIC
        erhe::log
        erhe::time
        erhe::verify
        fmt::fmt
    PRIVATE
        OpenSSL::SSL
)

erhe_target_settings(${_target} "erhe")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
