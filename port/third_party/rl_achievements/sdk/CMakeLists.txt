cmake_minimum_required(VERSION 3.16)
project(rl_achievements C)

# RetroAchievements (casual) inside the game, next to Recomp Achievements. Off unless you turn it on.
option(RL_ACH_RETROACHIEVEMENTS "Build the RetroAchievements part (rl_retroachievements.h)" OFF)

set(RC third_party/rcheevos/src)
file(GLOB RC_SRC ${RC}/runtime/*.c ${RC}/util/*.c)

add_library(rl_achievements STATIC src/rl_achievements.c src/rl_ra.c src/rl_ra_http.c third_party/cjson/cJSON.c ${RC_SRC})
target_include_directories(rl_achievements
  PUBLIC include
  PRIVATE third_party/rcheevos/include third_party/rcheevos/src third_party/cjson)
target_compile_definitions(rl_achievements PRIVATE RC_DISABLE_LUA)
if(NOT WIN32)
  find_package(Threads REQUIRED)
  target_link_libraries(rl_achievements PUBLIC Threads::Threads m)
endif()

if(RL_ACH_RETROACHIEVEMENTS)
  file(GLOB RC_CLIENT_SRC ${RC}/client/*.c ${RC}/api/*.c)
  target_sources(rl_achievements PRIVATE ${RC_CLIENT_SRC}
    ${RC}/hash/rc_hash.c ${RC}/hash/rc_hash_rom.c ${RC}/hash/rc_hash_disc.c ${RC}/hash/rc_cdreader.c)
  # Hashing for ROMs and discs; no 3DS decryption or zipped-file hashing.
  target_compile_definitions(rl_achievements PRIVATE RL_ACH_WITH_RA RC_CLIENT_SUPPORTS_HASH RC_HASH_NO_ENCRYPTED RC_HASH_NO_ZIP)
  if(WIN32)
    target_link_libraries(rl_achievements PUBLIC winhttp)
    if(MINGW)
      # rcheevos uses clock_gettime when MinGW's headers offer it; it lives in winpthread.
      target_link_libraries(rl_achievements PUBLIC pthread)
    endif()
  else()
    target_link_libraries(rl_achievements PUBLIC ${CMAKE_DL_LIBS})
  endif()
endif()

# What a game's build needs: the library, its two headers and the license.
install(TARGETS rl_achievements ARCHIVE DESTINATION lib)
install(FILES include/rl_achievements.h include/rl_retroachievements.h DESTINATION include)
install(FILES ../LICENSE ../README.md DESTINATION .)

option(RL_ACH_SAMPLES "Build the samples in samples/" OFF)
if(RL_ACH_SAMPLES)
  add_executable(sample_events_port ../samples/events_port.c)
  target_link_libraries(sample_events_port rl_achievements)
  add_executable(sample_memory_recomp ../samples/memory_recomp.c)
  target_link_libraries(sample_memory_recomp rl_achievements)
endif()

option(RL_ACH_TESTS "Build the tests" OFF)
if(RL_ACH_TESTS)
  add_executable(test_rules tests/test_rules.c)
  target_link_libraries(test_rules rl_achievements)
  if(WIN32)
    add_executable(test_reconnect_win tests/test_reconnect_win.c)
    target_link_libraries(test_reconnect_win rl_achievements)
  else()
    # Talk to fake_launcher.py over a Unix socket or TCP.
    add_executable(test_channel tests/test_channel.c)
    target_link_libraries(test_channel rl_achievements)
    add_executable(test_reconnect tests/test_reconnect.c)
    target_link_libraries(test_reconnect rl_achievements)
    add_executable(test_testmode tests/test_testmode.c)
    target_link_libraries(test_testmode rl_achievements)
  endif()
  add_executable(test_ra tests/test_ra.c)
  target_link_libraries(test_ra rl_achievements)
  if(RL_ACH_RETROACHIEVEMENTS)
    add_executable(ra_check tests/ra_check.c)
    target_link_libraries(ra_check rl_achievements)
  endif()
endif()
