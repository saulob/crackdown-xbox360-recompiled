set(CRACKDOWN_ONLINE_TEST_SOURCES
    ../src/netplay/guest_sockets.cpp
    ../src/netplay/lan_session.cpp
    ../src/netplay/lobby_mux.cpp
    ../src/netplay/online_game_socket.cpp
    ../src/netplay/reliable_stream.cpp
    ../src/netplay/relay_frame.cpp
    ../src/netplay/udp_transport.cpp
    ../src/online/connection_test.cpp
    ../src/online/friend_view.cpp
    ../src/online/identity.cpp
    ../src/online/instance.cpp
    ../src/online/lobby_link.cpp
    ../src/online/local_addresses.cpp
    ../src/online/match_session.cpp
    ../src/online/net_addr.cpp
    ../src/online/online_service.cpp
    ../src/online/peer_ping.cpp
    ../src/online/protocol.cpp
    ../src/online/random.cpp
    ../src/online/rendezvous.cpp
    ../src/online/stun.cpp
    ../src/online/telemetry.cpp
    ../src/online/upnp.cpp
    ../src/online/websocket.cpp
    ../src/online/websocket_frame.cpp
    ../src/updater/json.cpp
    ../src/updater/sha256.cpp
)
if(WIN32)
    list(APPEND CRACKDOWN_ONLINE_TEST_SOURCES ../src/online/websocket_win.cpp)
    set(CRACKDOWN_ONLINE_TEST_LIBS winhttp ws2_32 bcrypt iphlpapi)
else()
    find_package(Threads REQUIRED)
    list(APPEND CRACKDOWN_ONLINE_TEST_SOURCES ../src/online/websocket_posix.cpp)
    set(CRACKDOWN_ONLINE_TEST_LIBS Threads::Threads ${CMAKE_DL_LIBS})
endif()

crackdown_add_test(online_protocol_tests SOURCES online_protocol_tests.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
crackdown_add_test(online_identity_tests SOURCES online_identity_tests.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
crackdown_add_test(online_service_tests SOURCES online_service_tests.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
crackdown_add_test(online_rendezvous_tests SOURCES online_rendezvous_tests.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
crackdown_add_test(online_connection_tests SOURCES online_connection_tests.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
crackdown_add_test(online_integration_tests SOURCES online_integration_tests.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
crackdown_add_test(online_peer_ping_tests SOURCES online_peer_ping_tests.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
crackdown_add_test(online_telemetry_tests SOURCES online_telemetry_tests.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
crackdown_add_test(online_match_session_tests SOURCES online_match_session_tests.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
foreach(_online_test protocol identity service rendezvous connection integration peer_ping telemetry match_session)
    target_link_libraries(online_${_online_test}_tests PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})
    target_compile_definitions(online_${_online_test}_tests PRIVATE CRACKDOWN_REPO_ROOT="${CRACKDOWN_REPO_ROOT}")
endforeach()

crackdown_add_test(online_player_match_tests SOURCES online_player_match_tests.cpp ../src/player_match.cpp
    ../src/player_match_net.cpp ../src/launcher_l10n.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
target_link_libraries(online_player_match_tests PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})

crackdown_add_test(online_content_match_tests SOURCES online_content_match_tests.cpp ../src/online_refusal_text.cpp
    ../src/launcher_l10n.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
target_link_libraries(online_content_match_tests PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})

crackdown_add_test(online_log_tests SOURCES online_log_tests.cpp ../src/online_log.cpp)
crackdown_add_test(online_title_storage_tests SOURCES online_title_storage_tests.cpp ../src/title_storage.cpp SDK_HEADERS)

crackdown_add_test(online_wire_parity_tests SOURCES online_wire_parity_tests.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
target_link_libraries(online_wire_parity_tests PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})
target_compile_definitions(online_wire_parity_tests PRIVATE CRACKDOWN_REPO_ROOT="${CRACKDOWN_REPO_ROOT}")

crackdown_add_test(netplay_online_game_socket_tests SOURCES netplay_online_game_socket_tests.cpp
    ../src/netplay/lobby_mux.cpp ../src/netplay/online_game_socket.cpp ../src/netplay/relay_frame.cpp
    ../src/netplay/udp_transport.cpp)
if(WIN32)
    target_link_libraries(netplay_online_game_socket_tests PRIVATE ws2_32)
endif()

crackdown_add_test(netplay_lan_session_tests SOURCES netplay_lan_session_tests.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
target_link_libraries(netplay_lan_session_tests PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})

crackdown_add_test(netplay_guest_sockets_tests SOURCES netplay_guest_sockets_tests.cpp
    ../src/netplay/guest_sockets.cpp ../src/netplay/lobby_mux.cpp ../src/netplay/reliable_stream.cpp
    ../src/netplay/relay_frame.cpp ../src/netplay/udp_transport.cpp)
if(WIN32)
    target_link_libraries(netplay_guest_sockets_tests PRIVATE ws2_32)
endif()

# Alone they have no server to talk to and answer 77; the runs below start one on loopback.
set_tests_properties(online_integration_tests PROPERTIES SKIP_RETURN_CODE 77)
if(NOT WIN32)
    crackdown_add_test(online_websocket_tls_tests SOURCES online_websocket_tls_tests.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES})
    target_link_libraries(online_websocket_tls_tests PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})
    set_tests_properties(online_websocket_tls_tests PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME online_websocket_tls_front
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/online_websocket_tls_run.sh" $<TARGET_FILE:online_websocket_tls_tests>)
    add_test(NAME online_integration_loopback
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/online_integration_loopback.sh" $<TARGET_FILE:online_integration_tests>)
    set_tests_properties(online_websocket_tls_front online_integration_loopback PROPERTIES SKIP_RETURN_CODE 77)
endif()

# The guest's own functions, copied from the local codegen output; the targets are skipped without it.
add_executable(crackdown_guest_extract guest/guest_extract.cpp)
function(crackdown_use_guest target spec generated)
    set(_spec "${CMAKE_CURRENT_SOURCE_DIR}/guest/${spec}.guest")
    set(_copy "${CMAKE_CURRENT_BINARY_DIR}/guest_${spec}")
    file(MAKE_DIRECTORY "${_copy}")
    add_custom_command(
        OUTPUT "${_copy}/guest_functions.cpp" "${_copy}/guest_functions.h"
        COMMAND crackdown_guest_extract "${generated}" "${_spec}" "${_copy}/guest_functions.h"
            "${_copy}/guest_functions.cpp"
        DEPENDS crackdown_guest_extract "${_spec}" "${generated}/codegen.stamp"
        VERBATIM)
    target_sources(${target} PRIVATE "${_copy}/guest_functions.cpp")
    target_include_directories(${target} PRIVATE "${_copy}")
    target_include_directories(${target} SYSTEM PRIVATE "${generated}")
    target_compile_definitions(${target} PRIVATE REX_PHYSICAL_OFFSET_IN_CODE=0)
endfunction()
if(EXISTS "${CRACKDOWN_REPO_ROOT}/generated/default/crackdown_pch.h")
    crackdown_add_test(startup_guest_base_tests SOURCES startup_guest_tests.cpp ../src/live_calls.cpp SDK_HEADERS)
    crackdown_use_guest(startup_guest_base_tests startup_base "${CRACKDOWN_REPO_ROOT}/generated/default")
    crackdown_add_test(coop_guest_base_tests SOURCES coop_guest_tests.cpp ../src/live_calls.cpp ../src/player_match.cpp
        ../src/player_match_net.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES} SDK_HEADERS)
    target_link_libraries(coop_guest_base_tests PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})
    crackdown_use_guest(coop_guest_base_tests coop_base "${CRACKDOWN_REPO_ROOT}/generated/default")
    crackdown_add_test(join_guest_base_tests SOURCES join_guest_tests.cpp ../src/player_match.cpp
        ../src/player_match_net.cpp ../src/cheat_menu_input.cpp ../src/overlay_keystroke.cpp
        ${CRACKDOWN_ONLINE_TEST_SOURCES} SDK_HEADERS)
    target_link_libraries(join_guest_base_tests PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})
    crackdown_use_guest(join_guest_base_tests join_base "${CRACKDOWN_REPO_ROOT}/generated/default")
    crackdown_add_test(invite_guest_base_tests SOURCES invite_guest_tests.cpp ../src/player_match.cpp
        ../src/player_match_net.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES} SDK_HEADERS)
    target_link_libraries(invite_guest_base_tests PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})
    crackdown_use_guest(invite_guest_base_tests invite_base "${CRACKDOWN_REPO_ROOT}/generated/default")
    crackdown_add_test(friend_refresh_guest_base_tests SOURCES friend_refresh_guest_tests.cpp ../src/live_calls.cpp SDK_HEADERS)
    crackdown_use_guest(friend_refresh_guest_base_tests friends_base "${CRACKDOWN_REPO_ROOT}/generated/default")
    crackdown_add_test(sync_guest_base_tests SOURCES sync_guest_tests.cpp SDK_HEADERS)
    crackdown_use_guest(sync_guest_base_tests sync_base "${CRACKDOWN_REPO_ROOT}/generated/default")
endif()
if(EXISTS "${CRACKDOWN_REPO_ROOT}/generated/tu6/crackdown_pch.h")
    crackdown_add_test(startup_guest_tu6_tests SOURCES startup_guest_tests.cpp ../src/live_calls.cpp SDK_HEADERS)
    crackdown_use_guest(startup_guest_tu6_tests startup_tu6 "${CRACKDOWN_REPO_ROOT}/generated/tu6")
    crackdown_add_test(coop_guest_tu6_tests SOURCES coop_guest_tests.cpp ../src/live_calls.cpp ../src/player_match.cpp
        ../src/player_match_net.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES} SDK_HEADERS)
    target_link_libraries(coop_guest_tu6_tests PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})
    crackdown_use_guest(coop_guest_tu6_tests coop_tu6 "${CRACKDOWN_REPO_ROOT}/generated/tu6")
    crackdown_add_test(join_guest_tu6_tests SOURCES join_guest_tests.cpp ../src/player_match.cpp
        ../src/player_match_net.cpp ../src/cheat_menu_input.cpp ../src/overlay_keystroke.cpp
        ${CRACKDOWN_ONLINE_TEST_SOURCES} SDK_HEADERS)
    target_link_libraries(join_guest_tu6_tests PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})
    crackdown_use_guest(join_guest_tu6_tests join_tu6 "${CRACKDOWN_REPO_ROOT}/generated/tu6")
    crackdown_add_test(invite_guest_tu6_tests SOURCES invite_guest_tests.cpp ../src/player_match.cpp
        ../src/player_match_net.cpp ${CRACKDOWN_ONLINE_TEST_SOURCES} SDK_HEADERS)
    target_link_libraries(invite_guest_tu6_tests PRIVATE ${CRACKDOWN_ONLINE_TEST_LIBS})
    crackdown_use_guest(invite_guest_tu6_tests invite_tu6 "${CRACKDOWN_REPO_ROOT}/generated/tu6")
    crackdown_add_test(friend_refresh_guest_tu6_tests SOURCES friend_refresh_guest_tests.cpp ../src/live_calls.cpp SDK_HEADERS)
    crackdown_use_guest(friend_refresh_guest_tu6_tests friends_tu6 "${CRACKDOWN_REPO_ROOT}/generated/tu6")
    crackdown_add_test(sync_guest_tu6_tests SOURCES sync_guest_tests.cpp SDK_HEADERS)
    crackdown_use_guest(sync_guest_tu6_tests sync_tu6 "${CRACKDOWN_REPO_ROOT}/generated/tu6")
endif()
crackdown_add_test(online_live_calls_tests SOURCES online_live_calls_tests.cpp ../src/live_calls.cpp SDK_HEADERS)
crackdown_add_test(connection_persistence_tests SOURCES connection_persistence_tests.cpp ../src/settings_file.cpp
    ../third_party/trg-launcher/src/settings.cpp SDK_HEADERS)
target_compile_definitions(connection_persistence_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
target_include_directories(connection_persistence_tests PRIVATE "${CRACKDOWN_REPO_ROOT}/third_party/trg-launcher/include")
