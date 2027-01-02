# Phase 8 (CLAUDE.md, 11A): the game as ordinary C++. DownpourNative must not depend on the recompiled code, the
# kernel shims or the guest memory; only the parity test links both sides.
add_library(DownpourNative STATIC
    core/array_growth.cpp
    core/light_waves.cpp
    core/scalar_math.cpp
    core/sha1.cpp core/text.cpp
    core/vector_math.cpp
    engine/actor_collision.cpp
    engine/actor_physics.cpp
    engine/collision_tree.cpp
    engine/actor_moves.cpp
    engine/actor_tick.cpp
    engine/special_ticks.cpp
    engine/water.cpp
    engine/meetings.cpp
    engine/menu_water.cpp
    engine/police_cars.cpp
    engine/begin_play.cpp
    engine/level_streaming.cpp engine/level_files.cpp engine/object_files.cpp engine/map_address.cpp engine/data_stores.cpp engine/subsystems.cpp engine/world_loading.cpp engine/map_changes.cpp engine/engine_turn.cpp engine/clearing.cpp engine/game_begins.cpp engine/fragments.cpp engine/forces.cpp
    engine/films.cpp
    engine/input_rules.cpp
    engine/input_sets.cpp engine/key_settings.cpp
    engine/player_commands.cpp
    engine/player_keys.cpp
    engine/sounds.cpp
    engine/heard_sounds.cpp
    engine/sound_functions.cpp engine/sound_modes.cpp
    engine/aims.cpp
    engine/animation_keys.cpp
    engine/animation_poses.cpp
    engine/animation_stages.cpp
    engine/animation_trees.cpp engine/animation_turns.cpp
    engine/ik_skeletons.cpp
    engine/tree_copies.cpp
    engine/bone_meshes.cpp engine/faces.cpp engine/face_meshes.cpp
    engine/animations.cpp engine/animation_notes.cpp engine/character_notes.cpp engine/hands.cpp engine/lamps.cpp engine/recorders.cpp engine/blows.cpp engine/blow_hits.cpp engine/weapon_breaks.cpp engine/surfaces.cpp engine/hand_attacks.cpp engine/shots.cpp engine/marks.cpp engine/pickups.cpp engine/pickup_places.cpp engine/player_animations.cpp
    engine/particle_numbers.cpp engine/particle_rules.cpp engine/particle_emitters.cpp engine/particle_systems.cpp engine/particle_beams.cpp engine/particle_trails.cpp
    engine/sequences.cpp
    engine/sequence_steps.cpp
    engine/ai_orders.cpp
    engine/speech.cpp
    engine/entities.cpp
    engine/level_steps.cpp
    engine/game_steps.cpp
    engine/scene_steps.cpp
    engine/map_marks.cpp engine/static_cameras.cpp engine/doors.cpp
    engine/camera_turns.cpp engine/character_acts.cpp engine/character_hands.cpp
    engine/character_attack.cpp engine/character_contests.cpp engine/character_deaths.cpp engine/character_doors.cpp engine/character_fire.cpp engine/character_harm.cpp engine/character_items.cpp engine/character_paths.cpp engine/character_points.cpp engine/character_pushes.cpp engine/character_slides.cpp engine/character_rides.cpp engine/character_states.cpp engine/character_stays.cpp engine/character_walks.cpp engine/character_dodges.cpp engine/character_enemies.cpp engine/character_miners.cpp engine/character_monsters.cpp engine/shadow_people.cpp engine/ultraviolet.cpp
    engine/camera_frame.cpp
    engine/camera_views.cpp
    engine/player_camera.cpp
    engine/teleport.cpp
    engine/material_values.cpp
    engine/value_steps.cpp
    engine/components.cpp engine/light_environments.cpp engine/frame.cpp engine/world_frame.cpp engine/game_turn.cpp engine/thinking.cpp engine/crowds.cpp engine/player_turn.cpp engine/pawn_moves.cpp engine/reach.cpp engine/input_hints.cpp engine/interface_films.cpp engine/film_steps.cpp engine/screen_texts.cpp engine/screen_steps.cpp engine/sign_in.cpp engine/level_areas.cpp engine/volumes.cpp engine/walls.cpp engine/interface_screens.cpp engine/interface_clients.cpp engine/book_clients.cpp engine/book_contents.cpp engine/books.cpp engine/puzzles.cpp engine/scenery.cpp engine/film_keys.cpp engine/film_values.cpp engine/offers.cpp engine/statistics.cpp engine/weapon_animations.cpp engine/weather.cpp engine/lightning.cpp engine/lethal_lightning.cpp engine/wheelman.cpp engine/graded_sounds.cpp engine/radios.cpp engine/rain.cpp engine/rain_turn.cpp engine/weather_steps.cpp engine/notices.cpp engine/diary.cpp engine/player_settings.cpp engine/collectibles.cpp engine/achievements.cpp engine/small_steps.cpp engine/newcomers.cpp engine/minds.cpp engine/mind_services.cpp engine/path_following.cpp engine/mind_body.cpp engine/aiming.cpp engine/mind_actions.cpp engine/mind_deeds.cpp engine/mind_deeds_others.cpp engine/mind_deeds_monsters.cpp engine/death_screen.cpp engine/monsters.cpp engine/mind_ends.cpp engine/screen_clouds.cpp engine/socket_effects.cpp engine/crosshair.cpp engine/ai_commands.cpp engine/conditions.cpp engine/behaviours.cpp engine/contests.cpp engine/player_buttons.cpp engine/scripted_input.cpp engine/mind_troubles.cpp engine/saved_games.cpp engine/saving.cpp engine/loading.cpp engine/loaded_things.cpp engine/loading_game.cpp engine/game_settings.cpp engine/wounds.cpp engine/loading_screens.cpp engine/loading_hints.cpp engine/full_screen_films.cpp engine/video_words.cpp engine/chapters.cpp engine/front_end.cpp engine/main_menu.cpp engine/main_menu_lists.cpp engine/main_menu_games.cpp engine/dialogs.cpp engine/player_change.cpp engine/player_pictures.cpp
    engine/engine_start.cpp engine/game_window.cpp engine/window_keys.cpp engine/platform.cpp engine/notices_film.cpp engine/actions.cpp engine/sight.cpp engine/controller_turn.cpp engine/player_figure.cpp
    engine/walkable.cpp engine/enemy_behaviours.cpp engine/ordered_commands.cpp engine/ways.cpp engine/things_used.cpp engine/foot_steps.cpp
    engine/smashed_things.cpp
    engine/solid_bodies.cpp engine/solid_joints.cpp engine/cloths.cpp engine/ragdolls.cpp engine/body_moves.cpp engine/pushed_things.cpp engine/slides.cpp engine/screen_pictures.cpp engine/root_motion.cpp engine/mesh_places.cpp engine/solid_steps.cpp
    engine/poses.cpp
    engine/bone_controls.cpp
    engine/engine_functions.cpp
    engine/level_start.cpp engine/things_loaded.cpp
    engine/mesh_checks.cpp
    engine/world_checks.cpp
    engine/placing.cpp
    flash/drawing.cpp flash/movie_reader.cpp flash/playback.cpp flash/playback_classes.cpp flash/script.cpp flash/script_language.cpp flash/text_fields.cpp flash/triangles.cpp
    game/content.cpp game/saved_files.cpp game/game.cpp
    package/package.cpp
    package/pictures.cpp package/shader_code.cpp package/shader_files.cpp package/shader_parameters.cpp
    package/settings_files.cpp package/sound_files.cpp
    sound/mixer.cpp sound/sound_effects.cpp sound/sound_record.cpp
    scene/drawn_beams.cpp scene/drawn_copies.cpp scene/drawn_flares.cpp scene/haze.cpp scene/mirrors.cpp scene/drawn_ground.cpp scene/drawn_marks.cpp scene/drawn_meshes.cpp scene/drawn_particles.cpp scene/drawn_water.cpp scene/falling_light.cpp scene/light_shafts.cpp scene/finish.cpp scene/fog.cpp scene/materials.cpp scene/ripple_steps.cpp scene/thrown_shadow.cpp
    script/definitions.cpp
    script/machine.cpp
    script/object_functions.cpp
    script/objects.cpp
    script/script_code.cpp
    script/script_program.cpp
    script/settings_functions.cpp
    script/states.cpp
    script/value_text.cpp
    "${PROJECT_SOURCE_DIR}/runtime/kernel/lzx_decoder.cpp" # host code without guest dependencies
)
target_include_directories(DownpourNative PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/core" "${CMAKE_CURRENT_SOURCE_DIR}/engine" "${CMAKE_CURRENT_SOURCE_DIR}/flash" "${CMAKE_CURRENT_SOURCE_DIR}/game"
                                                 "${CMAKE_CURRENT_SOURCE_DIR}/package" "${CMAKE_CURRENT_SOURCE_DIR}/scene" "${CMAKE_CURRENT_SOURCE_DIR}/sound"
                                                 "${CMAKE_CURRENT_SOURCE_DIR}/script")
# The decoder's header alone, not the folder with the kernel shims.
configure_file("${PROJECT_SOURCE_DIR}/runtime/kernel/lzx_decoder.h" "${CMAKE_CURRENT_BINARY_DIR}/include/lzx_decoder.h" COPYONLY)
target_include_directories(DownpourNative PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/include")
# Jolt Physics, which solid_world.cpp alone uses. Without its source (tools/fetch_sdks.py) a world of solid bodies cannot be made, and says so.
if(EXISTS "${PROJECT_SOURCE_DIR}/runtime/thirdparty/jolt/Build/CMakeLists.txt")
    # Only what every x86-64 processor has, so that results are the same on all of them.
    foreach(option GENERATE_DEBUG_SYMBOLS OVERRIDE_CXX_FLAGS INTERPROCEDURAL_OPTIMIZATION FLOATING_POINT_EXCEPTIONS_ENABLED USE_AVX USE_AVX2 USE_LZCNT USE_TZCNT USE_F16C USE_FMADD
            ENABLE_ALL_WARNINGS DEBUG_RENDERER_IN_DEBUG_AND_RELEASE PROFILER_IN_DEBUG_AND_RELEASE ENABLE_OBJECT_STREAM ENABLE_INSTALL USE_STATIC_MSVC_RUNTIME_LIBRARY JPH_USE_DX12 JPH_USE_VK JPH_USE_MTL
            JPH_USE_CPU_COMPUTE)
        set(${option} OFF CACHE BOOL "Jolt Physics" FORCE)
    endforeach()
    # Off Windows a class derived from one of Jolt's (solid_world.cpp) needs that one's type information, which Jolt leaves out by default.
    set(CPP_RTTI_ENABLED ON CACHE BOOL "Jolt Physics" FORCE)
    add_subdirectory("${PROJECT_SOURCE_DIR}/runtime/thirdparty/jolt/Build" "${CMAKE_CURRENT_BINARY_DIR}/jolt" EXCLUDE_FROM_ALL SYSTEM)
    target_link_libraries(DownpourNative PRIVATE Jolt)
    target_sources(DownpourNative PRIVATE engine/solid_world.cpp)
else()
    target_sources(DownpourNative PRIVATE engine/solid_world_missing.cpp)
    message(STATUS "Jolt Physics is not there: the native code has no solid bodies")
endif()
# Results must not depend on the compiler joining a multiplication and an addition.
if(MSVC) # clang-cl
    target_compile_options(DownpourNative PRIVATE /W4 /clang:-ffp-contract=off)
    # Scripts may call themselves 255 deep before they are stopped. That needs more than the one megabyte that Windows gives; elsewhere it is eight.
    target_link_options(DownpourNative INTERFACE LINKER:/STACK:16777216)
else()
    target_compile_options(DownpourNative PRIVATE -Wall -Wextra -ffp-contract=off)
endif()

# Checks that need no game data.
add_executable(NativeCoreTest core/core_test.cpp)
target_link_libraries(NativeCoreTest PRIVATE DownpourNative)
add_test(NAME native_core COMMAND NativeCoreTest)
add_executable(NativePackageTest package/package_test.cpp)
target_link_libraries(NativePackageTest PRIVATE DownpourNative)
add_test(NAME native_package COMMAND NativePackageTest)
add_executable(NativeMachineTest script/machine_test.cpp)
target_link_libraries(NativeMachineTest PRIVATE DownpourNative)
add_test(NAME native_machine COMMAND NativeMachineTest)
add_executable(NativeLanguageTest script/language_test.cpp)
target_link_libraries(NativeLanguageTest PRIVATE DownpourNative)
add_test(NAME native_language COMMAND NativeLanguageTest)
add_executable(NativeLibraryTest script/library_test.cpp)
target_link_libraries(NativeLibraryTest PRIVATE DownpourNative)
add_test(NAME native_library COMMAND NativeLibraryTest)
add_executable(NativeEngineTest engine/engine_test.cpp)
target_link_libraries(NativeEngineTest PRIVATE DownpourNative)
add_test(NAME native_engine COMMAND NativeEngineTest)
add_executable(NativeSettingsTest script/settings_test.cpp)
target_link_libraries(NativeSettingsTest PRIVATE DownpourNative)
add_test(NAME native_settings COMMAND NativeSettingsTest)
add_executable(NativeLevelStartTest engine/level_start_test.cpp)
target_link_libraries(NativeLevelStartTest PRIVATE DownpourNative)
add_test(NAME native_level_start COMMAND NativeLevelStartTest)
add_executable(NativeLevelThingsTest engine/level_things_test.cpp)
target_link_libraries(NativeLevelThingsTest PRIVATE DownpourNative)
add_test(NAME native_level_things COMMAND NativeLevelThingsTest)
add_executable(NativeSequencesTest engine/sequences_test.cpp)
target_link_libraries(NativeSequencesTest PRIVATE DownpourNative)
add_test(NAME native_sequences COMMAND NativeSequencesTest)
add_executable(NativePlaybackTest flash/playback_test.cpp)
target_link_libraries(NativePlaybackTest PRIVATE DownpourNative)
add_test(NAME native_playback COMMAND NativePlaybackTest)
add_executable(NativeFilmLanguageTest flash/language_test.cpp)
target_link_libraries(NativeFilmLanguageTest PRIVATE DownpourNative)
add_test(NAME native_film_language COMMAND NativeFilmLanguageTest)
add_executable(NativeDrawingTest flash/drawing_test.cpp)
target_link_libraries(NativeDrawingTest PRIVATE DownpourNative)
add_test(NAME native_drawing COMMAND NativeDrawingTest)
add_executable(NativePicturesTest package/pictures_test.cpp)
target_link_libraries(NativePicturesTest PRIVATE DownpourNative)
add_test(NAME native_pictures COMMAND NativePicturesTest)
add_executable(NativeShaderFilesTest package/shader_files_test.cpp)
target_link_libraries(NativeShaderFilesTest PRIVATE DownpourNative)
add_test(NAME native_shader_files COMMAND NativeShaderFilesTest)
add_executable(NativeSavedFilesTest game/saved_files_test.cpp)
target_link_libraries(NativeSavedFilesTest PRIVATE DownpourNative)
add_test(NAME native_saved_files COMMAND NativeSavedFilesTest)
add_executable(NativeSceneTest scene/scene_test.cpp)
target_link_libraries(NativeSceneTest PRIVATE DownpourNative)
add_test(NAME native_scene COMMAND NativeSceneTest)
add_executable(NativeEffectsTest scene/effects_test.cpp)
target_link_libraries(NativeEffectsTest PRIVATE DownpourNative)
add_test(NAME native_effects COMMAND NativeEffectsTest)
add_executable(NativeFilmPartsTest flash/film_parts_test.cpp)
target_link_libraries(NativeFilmPartsTest PRIVATE DownpourNative)
add_test(NAME native_film_parts COMMAND NativeFilmPartsTest)
add_executable(NativeFilmsTest engine/films_test.cpp)
target_link_libraries(NativeFilmsTest PRIVATE DownpourNative)
add_test(NAME native_films COMMAND NativeFilmsTest)
add_executable(NativeInputSetsTest engine/input_sets_test.cpp)
target_link_libraries(NativeInputSetsTest PRIVATE DownpourNative)
add_test(NAME native_input_sets COMMAND NativeInputSetsTest)
add_executable(NativeOrdersTest engine/orders_test.cpp)
target_link_libraries(NativeOrdersTest PRIVATE DownpourNative)
add_test(NAME native_orders COMMAND NativeOrdersTest)
add_executable(NativeStepsTest engine/steps_test.cpp)
target_link_libraries(NativeStepsTest PRIVATE DownpourNative)
add_test(NAME native_steps COMMAND NativeStepsTest)
add_executable(NativePlayerCameraTest engine/player_camera_test.cpp)
target_link_libraries(NativePlayerCameraTest PRIVATE DownpourNative)
add_test(NAME native_player_camera COMMAND NativePlayerCameraTest)
add_executable(NativeCameraViewsTest engine/camera_views_test.cpp)
target_link_libraries(NativeCameraViewsTest PRIVATE DownpourNative)
add_test(NAME native_camera_views COMMAND NativeCameraViewsTest)
add_executable(NativeTeleportTest engine/teleport_test.cpp)
target_link_libraries(NativeTeleportTest PRIVATE DownpourNative)
add_test(NAME native_teleport COMMAND NativeTeleportTest)
add_executable(NativeDoorsTest engine/doors_test.cpp)
target_link_libraries(NativeDoorsTest PRIVATE DownpourNative)
add_test(NAME native_doors COMMAND NativeDoorsTest)
add_executable(NativeTurnsTest engine/turns_test.cpp)
target_link_libraries(NativeTurnsTest PRIVATE DownpourNative)
add_test(NAME native_turns COMMAND NativeTurnsTest)

foreach(NAME MindServices Wheelman MindBody MindAim MindDeeds MindKinds MindActions MindBehaviours MindContests MindKeys MindEnemies MindQuestions MindPaths MindWays MindWalking MindActs MindUses MindTold MindSight MindSteps MindFigure MindTracks MindStart MindEngine)
    string(REGEX REPLACE "([a-z])([A-Z])" "\\1_\\2" FILE ${NAME})
    string(TOLOWER ${FILE} FILE)
    add_executable(Native${NAME}Test engine/${FILE}_test.cpp)
    target_link_libraries(Native${NAME}Test PRIVATE DownpourNative)
    add_test(NAME native_${FILE} COMMAND Native${NAME}Test)
endforeach()
add_executable(NativeThinkingTest engine/thinking_test.cpp)
target_link_libraries(NativeThinkingTest PRIVATE DownpourNative)
add_test(NAME native_thinking COMMAND NativeThinkingTest)
add_executable(NativePlayerTurnTest engine/player_turn_test.cpp)
target_link_libraries(NativePlayerTurnTest PRIVATE DownpourNative)
add_test(NAME native_player_turn COMMAND NativePlayerTurnTest)
add_executable(NativeReachTest engine/reach_test.cpp)
target_link_libraries(NativeReachTest PRIVATE DownpourNative)
add_test(NAME native_reach COMMAND NativeReachTest)
add_executable(NativePawnMovesTest engine/pawn_moves_test.cpp)
target_link_libraries(NativePawnMovesTest PRIVATE DownpourNative)
add_test(NAME native_pawn_moves COMMAND NativePawnMovesTest)
add_executable(NativeClothsTest engine/cloths_test.cpp)
target_link_libraries(NativeClothsTest PRIVATE DownpourNative)
add_test(NAME native_cloths COMMAND NativeClothsTest)
add_executable(NativeSolidWorldTest engine/solid_world_test.cpp)
target_link_libraries(NativeSolidWorldTest PRIVATE DownpourNative)
add_test(NAME native_solid_world COMMAND NativeSolidWorldTest)
add_executable(NativeCrowdsTest engine/crowds_test.cpp)
target_link_libraries(NativeCrowdsTest PRIVATE DownpourNative)
add_test(NAME native_crowds COMMAND NativeCrowdsTest)

add_executable(NativeLoadingHintsTest engine/loading_hints_test.cpp)
target_link_libraries(NativeLoadingHintsTest PRIVATE DownpourNative)
add_test(NAME native_loading_hints COMMAND NativeLoadingHintsTest)
add_executable(NativeRadiosTest engine/radios_test.cpp)
target_link_libraries(NativeRadiosTest PRIVATE DownpourNative)
add_test(NAME native_radios COMMAND NativeRadiosTest)

add_executable(NativeForcesTest engine/forces_test.cpp)
target_link_libraries(NativeForcesTest PRIVATE DownpourNative)
add_test(NAME native_forces COMMAND NativeForcesTest)
add_executable(NativeFragmentsTest engine/fragments_test.cpp)
target_link_libraries(NativeFragmentsTest PRIVATE DownpourNative)
add_test(NAME native_fragments COMMAND NativeFragmentsTest)

add_executable(NativeWallsTest engine/walls_test.cpp)
target_link_libraries(NativeWallsTest PRIVATE DownpourNative)
add_test(NAME native_walls COMMAND NativeWallsTest)
add_executable(NativeMonstersTest engine/monsters_test.cpp)
target_link_libraries(NativeMonstersTest PRIVATE DownpourNative)
add_test(NAME native_monsters COMMAND NativeMonstersTest)

add_executable(NativeSolidBodiesTest engine/solid_bodies_test.cpp)
target_link_libraries(NativeSolidBodiesTest PRIVATE DownpourNative)
add_test(NAME native_solid_bodies COMMAND NativeSolidBodiesTest)
set_tests_properties(native_solid_world native_solid_bodies PROPERTIES SKIP_RETURN_CODE 77)

add_executable(NativeScenesTest engine/scenes_test.cpp)
target_link_libraries(NativeScenesTest PRIVATE DownpourNative)
add_test(NAME native_scenes COMMAND NativeScenesTest)
add_executable(NativeMapTest engine/map_test.cpp)
target_link_libraries(NativeMapTest PRIVATE DownpourNative)
add_test(NAME native_map COMMAND NativeMapTest)
add_executable(NativeDiaryTest engine/diary_test.cpp)
target_link_libraries(NativeDiaryTest PRIVATE DownpourNative)
add_test(NAME native_diary COMMAND NativeDiaryTest)
add_executable(NativeSmallStepsTest engine/small_steps_test.cpp)
target_link_libraries(NativeSmallStepsTest PRIVATE DownpourNative)
add_test(NAME native_small_steps COMMAND NativeSmallStepsTest)
add_executable(NativeServicesTest engine/services_test.cpp)
target_link_libraries(NativeServicesTest PRIVATE DownpourNative)
add_test(NAME native_services COMMAND NativeServicesTest)
add_executable(NativeConditionsTest engine/conditions_test.cpp)
target_link_libraries(NativeConditionsTest PRIVATE DownpourNative)
add_test(NAME native_conditions COMMAND NativeConditionsTest)

add_executable(NativeNewcomersTest engine/newcomers_test.cpp)
target_link_libraries(NativeNewcomersTest PRIVATE DownpourNative)
add_test(NAME native_newcomers COMMAND NativeNewcomersTest)

add_executable(NativeMindsTest engine/minds_test.cpp)
target_link_libraries(NativeMindsTest PRIVATE DownpourNative)
add_test(NAME native_minds COMMAND NativeMindsTest)

add_executable(NativeMindEndsTest engine/mind_ends_test.cpp)
target_link_libraries(NativeMindEndsTest PRIVATE DownpourNative)
add_test(NAME native_mind_ends COMMAND NativeMindEndsTest)

add_executable(NativeScreenCloudsTest engine/screen_clouds_test.cpp)
target_link_libraries(NativeScreenCloudsTest PRIVATE DownpourNative)
add_test(NAME native_screen_clouds COMMAND NativeScreenCloudsTest)
add_executable(NativeHeardSoundsTest engine/heard_sounds_test.cpp)
target_link_libraries(NativeHeardSoundsTest PRIVATE DownpourNative)
add_test(NAME native_heard_sounds COMMAND NativeHeardSoundsTest)
add_executable(NativeSoundTest sound/sound_test.cpp)
target_link_libraries(NativeSoundTest PRIVATE DownpourNative)
add_test(NAME native_sound COMMAND NativeSoundTest)
add_executable(NativeInterfaceFilmsTest engine/interface_films_test.cpp)
target_link_libraries(NativeInterfaceFilmsTest PRIVATE DownpourNative)
add_test(NAME native_interface_films COMMAND NativeInterfaceFilmsTest)
add_executable(NativeInterfaceScreensTest engine/interface_screens_test.cpp)
target_link_libraries(NativeInterfaceScreensTest PRIVATE DownpourNative)
add_test(NAME native_interface_screens COMMAND NativeInterfaceScreensTest)

add_executable(NativeMainMenuTest engine/main_menu_test.cpp)
target_link_libraries(NativeMainMenuTest PRIVATE DownpourNative)
add_test(NAME native_main_menu COMMAND NativeMainMenuTest)
add_executable(NativeBooksTest engine/books_test.cpp)
target_link_libraries(NativeBooksTest PRIVATE DownpourNative)
add_test(NAME native_books COMMAND NativeBooksTest)
add_executable(NativeFoundThingsTest engine/found_things_test.cpp)
target_link_libraries(NativeFoundThingsTest PRIVATE DownpourNative)
add_test(NAME native_found_things COMMAND NativeFoundThingsTest)
add_executable(NativePuzzlesTest engine/puzzles_test.cpp)
target_link_libraries(NativePuzzlesTest PRIVATE DownpourNative)
add_test(NAME native_puzzles COMMAND NativePuzzlesTest)

add_executable(NativeLevelFilmsTest engine/level_films_test.cpp)
target_link_libraries(NativeLevelFilmsTest PRIVATE DownpourNative)
add_test(NAME native_level_films COMMAND NativeLevelFilmsTest)
add_executable(NativeFilmKeysTest engine/film_keys_test.cpp)
target_link_libraries(NativeFilmKeysTest PRIVATE DownpourNative)
add_test(NAME native_film_keys COMMAND NativeFilmKeysTest)
add_executable(NativeFilmValuesTest engine/film_values_test.cpp)
target_link_libraries(NativeFilmValuesTest PRIVATE DownpourNative)
add_test(NAME native_film_values COMMAND NativeFilmValuesTest)
add_executable(NativePlayerCommandsTest engine/player_commands_test.cpp)
target_link_libraries(NativePlayerCommandsTest PRIVATE DownpourNative)
add_test(NAME native_player_commands COMMAND NativePlayerCommandsTest)
add_executable(NativePlayerKeysTest engine/player_keys_test.cpp)
target_link_libraries(NativePlayerKeysTest PRIVATE DownpourNative)
add_test(NAME native_player_keys COMMAND NativePlayerKeysTest)

add_executable(NativeSavedGamesTest engine/saved_games_test.cpp)
target_link_libraries(NativeSavedGamesTest PRIVATE DownpourNative)
add_test(NAME native_saved_games COMMAND NativeSavedGamesTest)
add_executable(NativeSavingTest engine/saving_test.cpp)
target_link_libraries(NativeSavingTest PRIVATE DownpourNative)
add_test(NAME native_saving COMMAND NativeSavingTest)
add_executable(NativeLoadingTest engine/loading_test.cpp)
target_link_libraries(NativeLoadingTest PRIVATE DownpourNative)
add_test(NAME native_loading COMMAND NativeLoadingTest)
add_executable(NativeWoundsTest engine/wounds_test.cpp)
target_link_libraries(NativeWoundsTest PRIVATE DownpourNative)
add_test(NAME native_wounds COMMAND NativeWoundsTest)
add_executable(NativeChaptersTest engine/chapters_test.cpp)
target_link_libraries(NativeChaptersTest PRIVATE DownpourNative)
add_test(NAME native_chapters COMMAND NativeChaptersTest)
add_executable(NativeThingsLoadedTest engine/things_loaded_test.cpp)
target_link_libraries(NativeThingsLoadedTest PRIVATE DownpourNative)
add_test(NAME native_things_loaded COMMAND NativeThingsLoadedTest)
add_executable(NativePlayerChangeTest engine/player_change_test.cpp)
target_link_libraries(NativePlayerChangeTest PRIVATE DownpourNative)
add_test(NAME native_player_change COMMAND NativePlayerChangeTest)
add_executable(NativeLoadingScreensTest engine/loading_screens_test.cpp)
target_link_libraries(NativeLoadingScreensTest PRIVATE DownpourNative)
add_test(NAME native_loading_screens COMMAND NativeLoadingScreensTest)
add_executable(NativeMeshChecksTest engine/mesh_checks_test.cpp)
target_link_libraries(NativeMeshChecksTest PRIVATE DownpourNative)
add_test(NAME native_mesh_checks COMMAND NativeMeshChecksTest)
add_executable(NativeLightEnvironmentsTest engine/light_environments_test.cpp)
target_link_libraries(NativeLightEnvironmentsTest PRIVATE DownpourNative)
add_test(NAME native_light_environments COMMAND NativeLightEnvironmentsTest)
add_executable(NativeMovesTest engine/moves_test.cpp)
target_link_libraries(NativeMovesTest PRIVATE DownpourNative)
add_test(NAME native_moves COMMAND NativeMovesTest)
add_executable(NativeComponentsTest engine/components_test.cpp)
target_link_libraries(NativeComponentsTest PRIVATE DownpourNative)
add_test(NAME native_components COMMAND NativeComponentsTest)
add_executable(NativeWorldFrameTest engine/world_frame_test.cpp)
target_link_libraries(NativeWorldFrameTest PRIVATE DownpourNative)
add_test(NAME native_world_frame COMMAND NativeWorldFrameTest)
add_executable(NativePosesTest engine/poses_test.cpp)
target_link_libraries(NativePosesTest PRIVATE DownpourNative)
add_test(NAME native_poses COMMAND NativePosesTest)
add_executable(NativeBoneControlsTest engine/bone_controls_test.cpp)
target_link_libraries(NativeBoneControlsTest PRIVATE DownpourNative)
add_test(NAME native_bone_controls COMMAND NativeBoneControlsTest)
add_executable(NativeWaterTest engine/water_test.cpp)
target_link_libraries(NativeWaterTest PRIVATE DownpourNative)
add_test(NAME native_water COMMAND NativeWaterTest)
add_executable(NativeAnimationTreesTest engine/animation_trees_test.cpp)
target_link_libraries(NativeAnimationTreesTest PRIVATE DownpourNative)
add_test(NAME native_animation_trees COMMAND NativeAnimationTreesTest)
add_executable(NativeAnimationTurnsTest engine/animation_turns_test.cpp)
target_link_libraries(NativeAnimationTurnsTest PRIVATE DownpourNative)
add_test(NAME native_animation_turns COMMAND NativeAnimationTurnsTest)
add_executable(NativeCharacterStatesTest engine/character_states_test.cpp)
target_link_libraries(NativeCharacterStatesTest PRIVATE DownpourNative)
add_test(NAME native_character_states COMMAND NativeCharacterStatesTest)
add_executable(NativeCharacterFightsTest engine/character_fights_test.cpp)
target_link_libraries(NativeCharacterFightsTest PRIVATE DownpourNative)
add_test(NAME native_character_fights COMMAND NativeCharacterFightsTest)
add_executable(NativeCharacterMonstersTest engine/character_monsters_test.cpp)
target_link_libraries(NativeCharacterMonstersTest PRIVATE DownpourNative)
add_test(NAME native_character_monsters COMMAND NativeCharacterMonstersTest)
set_tests_properties(native_character_fights PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativeCharacterPathsTest engine/character_paths_test.cpp)
target_link_libraries(NativeCharacterPathsTest PRIVATE DownpourNative)
add_test(NAME native_character_paths COMMAND NativeCharacterPathsTest)
add_executable(NativeCharacterRidesTest engine/character_rides_test.cpp)
target_link_libraries(NativeCharacterRidesTest PRIVATE DownpourNative)
add_test(NAME native_character_rides COMMAND NativeCharacterRidesTest)
add_executable(NativePushesTest engine/pushes_test.cpp)
target_link_libraries(NativePushesTest PRIVATE DownpourNative)
add_test(NAME native_pushes COMMAND NativePushesTest)
set_tests_properties(native_pushes PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativeRootMotionTest engine/root_motion_test.cpp)
target_link_libraries(NativeRootMotionTest PRIVATE DownpourNative)
add_test(NAME native_root_motion COMMAND NativeRootMotionTest)
add_executable(NativeMeshPlacesTest engine/mesh_places_test.cpp)
target_link_libraries(NativeMeshPlacesTest PRIVATE DownpourNative)
add_test(NAME native_mesh_places COMMAND NativeMeshPlacesTest)
add_executable(NativeMeshFramesTest engine/mesh_frames_test.cpp)
target_link_libraries(NativeMeshFramesTest PRIVATE DownpourNative)
add_test(NAME native_mesh_frames COMMAND NativeMeshFramesTest)
add_executable(NativeFacesTest engine/faces_test.cpp)
target_link_libraries(NativeFacesTest PRIVATE DownpourNative)
add_test(NAME native_faces COMMAND NativeFacesTest)
add_executable(NativeFaceMeshesTest engine/face_meshes_test.cpp)
target_link_libraries(NativeFaceMeshesTest PRIVATE DownpourNative)
add_test(NAME native_face_meshes COMMAND NativeFaceMeshesTest)
add_executable(NativeMenuWaterTest engine/menu_water_test.cpp)
target_link_libraries(NativeMenuWaterTest PRIVATE DownpourNative)
add_test(NAME native_menu_water COMMAND NativeMenuWaterTest)
set_tests_properties(native_menu_water PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativePoliceCarsTest engine/police_cars_test.cpp)
target_link_libraries(NativePoliceCarsTest PRIVATE DownpourNative)
add_test(NAME native_police_cars COMMAND NativePoliceCarsTest)
set_tests_properties(native_police_cars PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativeStreamingTest engine/streaming_test.cpp)
target_link_libraries(NativeStreamingTest PRIVATE DownpourNative)
add_test(NAME native_streaming COMMAND NativeStreamingTest)
set_tests_properties(native_streaming PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativeWorldLoadingTest engine/world_loading_test.cpp)
target_link_libraries(NativeWorldLoadingTest PRIVATE DownpourNative)
add_test(NAME native_world_loading COMMAND NativeWorldLoadingTest)
set_tests_properties(native_world_loading PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativeWorldBeginsTest engine/world_begins_test.cpp)
target_link_libraries(NativeWorldBeginsTest PRIVATE DownpourNative)
add_test(NAME native_world_begins COMMAND NativeWorldBeginsTest)
set_tests_properties(native_world_begins PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativeMapChangesTest engine/map_changes_test.cpp)
target_link_libraries(NativeMapChangesTest PRIVATE DownpourNative)
add_test(NAME native_map_changes COMMAND NativeMapChangesTest)
set_tests_properties(native_map_changes PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativeEngineTurnTest engine/engine_turn_test.cpp)
target_link_libraries(NativeEngineTurnTest PRIVATE DownpourNative)
add_test(NAME native_engine_turn COMMAND NativeEngineTurnTest)
set_tests_properties(native_engine_turn PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativeClearingTest engine/clearing_test.cpp)
target_link_libraries(NativeClearingTest PRIVATE DownpourNative)
add_test(NAME native_clearing COMMAND NativeClearingTest)
set_tests_properties(native_clearing PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativeLevelFilesTest engine/level_files_test.cpp)
target_link_libraries(NativeLevelFilesTest PRIVATE DownpourNative)
add_test(NAME native_level_files COMMAND NativeLevelFilesTest)
add_executable(NativeObjectFilesTest engine/object_files_test.cpp)
target_link_libraries(NativeObjectFilesTest PRIVATE DownpourNative)
add_test(NAME native_object_files COMMAND NativeObjectFilesTest)
add_executable(NativeMapAddressTest engine/map_address_test.cpp)
target_link_libraries(NativeMapAddressTest PRIVATE DownpourNative)
add_test(NAME native_map_address COMMAND NativeMapAddressTest)
add_executable(NativeSlidesTest engine/slides_test.cpp)
target_link_libraries(NativeSlidesTest PRIVATE DownpourNative)
add_test(NAME native_slides COMMAND NativeSlidesTest)
set_tests_properties(native_slides PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativeDollsTest engine/dolls_test.cpp)
target_link_libraries(NativeDollsTest PRIVATE DownpourNative)
add_test(NAME native_dolls COMMAND NativeDollsTest)
set_tests_properties(native_dolls PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativeAnimationNotesTest engine/animation_notes_test.cpp)
target_link_libraries(NativeAnimationNotesTest PRIVATE DownpourNative)
add_test(NAME native_animation_notes COMMAND NativeAnimationNotesTest)
add_executable(NativeHandsTest engine/hands_test.cpp)
target_link_libraries(NativeHandsTest PRIVATE DownpourNative)
add_test(NAME native_hands COMMAND NativeHandsTest)
add_executable(NativeHandAttacksTest engine/hand_attacks_test.cpp)
target_link_libraries(NativeHandAttacksTest PRIVATE DownpourNative)
add_test(NAME native_hand_attacks COMMAND NativeHandAttacksTest)
add_executable(NativeGameStepsTest engine/game_steps_test.cpp)
target_link_libraries(NativeGameStepsTest PRIVATE DownpourNative)
add_test(NAME native_game_steps COMMAND NativeGameStepsTest)
add_executable(NativePickupsTest engine/pickups_test.cpp)
target_link_libraries(NativePickupsTest PRIVATE DownpourNative)
add_test(NAME native_pickups COMMAND NativePickupsTest)
add_executable(NativeMeetingsTest engine/meetings_test.cpp)
target_link_libraries(NativeMeetingsTest PRIVATE DownpourNative)
add_test(NAME native_meetings COMMAND NativeMeetingsTest)
set_tests_properties(native_meetings PROPERTIES SKIP_RETURN_CODE 77)
add_executable(NativePickupPlacesTest engine/pickup_places_test.cpp)
target_link_libraries(NativePickupPlacesTest PRIVATE DownpourNative)
add_test(NAME native_pickup_places COMMAND NativePickupPlacesTest)
add_executable(NativeGadgetsTest engine/gadgets_test.cpp)
target_link_libraries(NativeGadgetsTest PRIVATE DownpourNative)
add_test(NAME native_gadgets COMMAND NativeGadgetsTest)
add_executable(NativeLightningTest engine/lightning_test.cpp)
target_link_libraries(NativeLightningTest PRIVATE DownpourNative)
add_test(NAME native_lightning COMMAND NativeLightningTest)
add_executable(NativeWeaponBreaksTest engine/weapon_breaks_test.cpp)
target_link_libraries(NativeWeaponBreaksTest PRIVATE DownpourNative)
add_test(NAME native_weapon_breaks COMMAND NativeWeaponBreaksTest)
add_executable(NativeMarksTest engine/marks_test.cpp)
target_link_libraries(NativeMarksTest PRIVATE DownpourNative)
add_test(NAME native_marks COMMAND NativeMarksTest)
add_executable(NativeShotsTest engine/shots_test.cpp)
target_link_libraries(NativeShotsTest PRIVATE DownpourNative)
add_test(NAME native_shots COMMAND NativeShotsTest)
add_executable(NativeParticlesTest engine/particles_test.cpp)
target_link_libraries(NativeParticlesTest PRIVATE DownpourNative)
add_test(NAME native_particles COMMAND NativeParticlesTest)
add_executable(NativeCharacterPointsTest engine/character_points_test.cpp)
target_link_libraries(NativeCharacterPointsTest PRIVATE DownpourNative)
add_test(NAME native_character_points COMMAND NativeCharacterPointsTest)
add_executable(NativeBoneMeshesTest engine/bone_meshes_test.cpp)
target_link_libraries(NativeBoneMeshesTest PRIVATE DownpourNative)
add_test(NAME native_bone_meshes COMMAND NativeBoneMeshesTest)
add_executable(NativeTreeTest engine/collision_tree_test.cpp)
target_link_libraries(NativeTreeTest PRIVATE DownpourNative)
add_test(NAME native_collision_tree COMMAND NativeTreeTest)

# What is seen of it, through the port's own graphics layer (runtime/gpu/rhi.h), which the rest does not know.
if(TARGET DOWNPOURGpu)
    set(NATIVE_GPU DOWNPOURGpu)
    set(NATIVE_INPUT DOWNPOURInput)
    set(NATIVE_AUDIO DOWNPOURAudio) # of a build without the game's code (runtime/CMakeLists.txt)
elseif(TARGET DownpourGpu)
    set(NATIVE_GPU DownpourGpu)
    set(NATIVE_INPUT DownpourInput)
    set(NATIVE_AUDIO DownpourAudio)
endif()
if(NATIVE_GPU)
    add_library(DownpourNativeShow STATIC scene/box_counter.cpp scene/drawn_films.cpp scene/fine_ripples.cpp scene/scene_renderer.cpp scene/scene_shaders.cpp scene/screen_steps.cpp show/film_renderer.cpp show/loading_picture.cpp)
    target_include_directories(DownpourNativeShow PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/show" "${PROJECT_SOURCE_DIR}/runtime/gpu")
    target_link_libraries(DownpourNativeShow PUBLIC DownpourNative PRIVATE DOWNPOURXenosRecomp) # what xenos_shader.h speaks of
    if(MSVC) # clang-cl
        target_compile_options(DownpourNativeShow PRIVATE /W4)
    else()
        target_compile_options(DownpourNativeShow PRIVATE -Wall -Wextra)
    endif()
    # It needs a graphics card, and leaves without one (77). It stands beside the programs of runtime/, where the libraries are that it loads.
    add_executable(NativeFilmRendererTest show/film_renderer_test.cpp)
    target_link_libraries(NativeFilmRendererTest PRIVATE DownpourNativeShow ${NATIVE_GPU} SDL3::SDL3-static)
    set_target_properties(NativeFilmRendererTest PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/runtime")
    get_directory_property(NATIVE_DXC_FILES DIRECTORY "${PROJECT_SOURCE_DIR}/runtime" DEFINITION DOWNPOUR_DXC_FILES)
    if(NATIVE_DXC_FILES)
        add_custom_command(TARGET NativeFilmRendererTest POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${NATIVE_DXC_FILES} "$<TARGET_FILE_DIR:NativeFilmRendererTest>")
    endif()
    if(WIN32)
        add_test(NAME native_film_renderer_d3d12 COMMAND NativeFilmRendererTest d3d12)
        set_tests_properties(native_film_renderer_d3d12 PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    # A level as the native program would show it, with the game's own shaders. Without the game's files it leaves (77), too.
    add_executable(NativeScene scene/look.cpp)
    target_link_libraries(NativeScene PRIVATE DownpourNativeShow ${NATIVE_GPU} SDL3::SDL3-static)
    set_target_properties(NativeScene PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/runtime")
    foreach(backend IN ITEMS d3d12 vulkan)
        if(WIN32 OR backend STREQUAL "vulkan")
            add_test(NAME native_scene_${backend} COMMAND NativeScene "${DOWNPOUR_SOURCE_ROOT}/downpour/game/SHGame/CookedXenon" --map 00_pe_monastery --turns 60 --from -11134.3,41981.4,1885.85,352,-16872,75 --health 20:20
                     --lamp SHGame.Default__SHInventory_WeaponFlashlight.FlashlightLight,-11150,41750,1765,300,-2000 --lamp SHGame.Default__SHInventory_GadgetLighter.LighterLight,-11080,41750,1765,0,0 --parts 1000 --colors 3000 --${backend})
            # Beams and a ribbon of particles, in the last fight
            add_test(NAME native_scene_lightning_${backend} COMMAND NativeScene "${DOWNPOUR_SOURCE_ROOT}/downpour/game/SHGame/CookedXenon" --map 14_prn_otw_boss_wheelman_cs --turns 30 --draws 6 --from -900,0,200,0,0,75
                     --effect Par_Enviroment.emiters.lightning.wheelman_light_attack_supp03_ak,0,0,0,0,0 --effect char_wheelman_boss.emiters.wheelman_telekinetic_blast_ak,0,0,0,0,0 --parts 60 --colors 2000 --${backend})
            # Ground with several coverings, blood on it, and trees that take no light
            add_test(NAME native_scene_ground_${backend} COMMAND NativeScene "${DOWNPOUR_SOURCE_ROOT}/downpour/game/SHGame/CookedXenon" --map 01_din_bus --turns 3 --from 4539,-2500,5500,-3600,16384,80
                     --parts 410 --colors 10000 --${backend})
            # A pond with leaves on it that something falls into, so that it has still strips and waves
            add_test(NAME native_scene_water_${backend} COMMAND NativeScene "${DOWNPOUR_SOURCE_ROOT}/downpour/game/SHGame/CookedXenon" --map 01_din_bus --turns 40 --splash 15,60
                     --from 5667,4300,1500,-12000,16384,80 --tones 0.2,1.6,0 --parts 417 --colors 50000 --${backend})
            # Rain: its curtains, the splashes, and the picture from above of what keeps it off. The drops on the lens are not written yet
            add_test(NAME native_scene_rain_${backend} COMMAND NativeScene "${DOWNPOUR_SOURCE_ROOT}/downpour/game/SHGame/CookedXenon" --map SHMenu --turns 300 --step 30:SeqAct_ToggleWeatherSystem_3
                     --known OurEngine.WetLensPostProcessEffect --known "drops on the lens" --parts 197 --colors 12000 --${backend})
            set_tests_properties(native_scene_${backend} native_scene_lightning_${backend} native_scene_ground_${backend} native_scene_water_${backend} native_scene_rain_${backend} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
        endif()
    endforeach()
    add_test(NAME native_film_renderer_vulkan COMMAND NativeFilmRendererTest vulkan)
    set_tests_properties(native_film_renderer_vulkan PROPERTIES SKIP_RETURN_CODE 77)

    # The game itself, in its window
    add_executable(NativePlay show/play.cpp show/kept_achievements.cpp show/film_pointer.cpp show/port_pages.cpp show/sound_output.cpp show/video_player.cpp show/window_input.cpp)
    target_link_libraries(NativePlay PRIVATE DownpourNativeShow ${NATIVE_GPU} ${NATIVE_INPUT} ${NATIVE_AUDIO} SDL3::SDL3-static)
    target_compile_definitions(NativePlay PRIVATE NATIVE_WINDOW_ICON="window_icon_downpour.inc")
    set_target_properties(NativePlay PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/runtime")
    if(WIN32)
        file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/native_icon.rc.in" "1 ICON \"${PROJECT_SOURCE_DIR}/tools/icon/downpour.ico\"\n")
        configure_file("${CMAKE_CURRENT_BINARY_DIR}/native_icon.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/native_icon.rc" COPYONLY)
        target_sources(NativePlay PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/native_icon.rc")
    endif()
    add_executable(NativeHelperTest show/helper_test.cpp)
    target_link_libraries(NativeHelperTest PRIVATE DownpourNativeShow ${NATIVE_GPU})
    add_test(NAME native_helper COMMAND NativeHelperTest)
    add_executable(NativeVideoPlayerTest show/video_player_test.cpp show/video_player.cpp)
    target_link_libraries(NativeVideoPlayerTest PRIVATE DownpourNativeShow ${NATIVE_AUDIO})
    add_test(NAME native_video_player COMMAND NativeVideoPlayerTest)
    add_executable(NativeWindowInputTest show/window_input_test.cpp show/window_input.cpp)
    target_link_libraries(NativeWindowInputTest PRIVATE DownpourNativeShow ${NATIVE_INPUT} SDL3::SDL3-static)
    add_test(NAME native_window_input COMMAND NativeWindowInputTest)
    add_executable(NativePortPagesTest show/port_pages_test.cpp show/film_pointer.cpp show/port_pages.cpp show/window_input.cpp)
    target_link_libraries(NativePortPagesTest PRIVATE DownpourNativeShow ${NATIVE_GPU} ${NATIVE_INPUT} SDL3::SDL3-static)
    add_test(NAME native_port_pages COMMAND NativePortPagesTest)
    foreach(backend IN ITEMS d3d12 vulkan)
        if(WIN32 OR backend STREQUAL "vulkan")
            file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/play_${backend}") # the settings of the game in the test
            # From the logos past Start and New Game into the first prison, some steps along its corridor
            add_test(NAME native_play_${backend} COMMAND NativePlay "${DOWNPOUR_SOURCE_ROOT}/downpour/game/SHGame/CookedXenon" --hidden --validation --config "${CMAKE_CURRENT_BINARY_DIR}/play_${backend}" --turns 3900 --earn 3000:1 --key 1050:67 --key 1060:78 --key 1070:41 --press 800:16 --click 1100:0.72:0.54 --press 1400:4096
                     --press 1700:4096 --press 2000:4096 --press 2300:4096 --press 2600:4096 --stick 3700:3900:0:1:0:0 --look 3800:3830:1:0 --size 640x360 --colors 3000 --loud 0.02 --${backend})
            # The video of the prison corridor over the main menu, on a wide screen
            add_test(NAME native_video_${backend} COMMAND NativePlay "${DOWNPOUR_SOURCE_ROOT}/downpour/game/SHGame/CookedXenon" --hidden --validation --turns 1500 --press 800:16 --film 900:cs06 --size 840x360 --colors 5000 --loud 0.1 --${backend})
            set_tests_properties(native_play_${backend} native_video_${backend} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
        endif()
    endforeach()
endif()

# Lists packages; tools/check_packages.py compares it with tools/upk.py.
add_executable(NativePackageList package/package_list.cpp)
target_link_libraries(NativePackageList PRIVATE DownpourNative)

# Reads every shader of the game; each byte must have a meaning.
add_executable(NativeShaderList package/shader_list.cpp)
target_link_libraries(NativeShaderList PRIVATE DownpourNative)
add_test(NAME native_shaders COMMAND NativeShaderList "${DOWNPOUR_SOURCE_ROOT}/downpour/game/SHGame/CookedXenon")
set_tests_properties(native_shaders PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)

# The game itself without the recompiled code, a picture or sound: it reads the title's packages and goes on by turns of 1/30 s.
add_executable(NativeHeadless game/headless.cpp)
target_link_libraries(NativeHeadless PRIVATE DownpourNative)
add_test(NAME native_game COMMAND NativeHeadless "${DOWNPOUR_SOURCE_ROOT}/downpour/game/SHGame/CookedXenon" --turns 3000 --press 900:start --press 1100:a --press 1200:a --press 1300:a --press 1400:a --press 1500:a --press 1600:a --press 1700:a --reach SHSuper)
set_tests_properties(native_game PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)

# The original functions against the native ones, on the same inputs.
if(NOT DOWNPOUR_HOST_ONLY AND TARGET DownpourRecompLib)
    add_executable(NativeParityTest parity/parity_test.cpp)
    target_link_libraries(NativeParityTest PRIVATE DownpourNative DownpourKernel)
    add_test(NAME native_parity COMMAND NativeParityTest "${DOWNPOUR_SOURCE_ROOT}/downpour/default_unpacked.xex")
    set_tests_properties(native_parity PROPERTIES SKIP_RETURN_CODE 77)

    # The script machine against the original one, on a snapshot of the running game (tools/check_layouts.py runs it).
    if(WIN32)
        add_executable(NativeScriptTest parity/script_test.cpp)
        target_link_libraries(NativeScriptTest PRIVATE DownpourNative DownpourKernel)
    endif()

    # Where the variables sit, against the running original.
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND AND TARGET DownpourHeadless)
        add_test(NAME native_layouts COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/check_layouts.py" $<TARGET_FILE:NativePackageList>
            "${DOWNPOUR_SOURCE_ROOT}/downpour/game" "${CMAKE_CURRENT_BINARY_DIR}/layouts.mem" $<TARGET_FILE:DownpourHeadless>
            "${DOWNPOUR_SOURCE_ROOT}/downpour/default_unpacked.xex" $<$<TARGET_EXISTS:NativeScriptTest>:$<TARGET_FILE:NativeScriptTest>>)
        set_tests_properties(native_layouts PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1500 PROCESSORS 8) # 344 to 578 s measured while the PC was busy
    endif()
endif()
