cmake_minimum_required(VERSION 3.21)
project(SaturnLeague LANGUAGES C CXX ASM)
find_package(LibSaturn 0.2 CONFIG REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(importer "${CMAKE_CURRENT_SOURCE_DIR}/../lib-saturn/tools/import_model.py")
set(generated "${CMAKE_CURRENT_BINARY_DIR}/models")
set(font_bank "${CMAKE_CURRENT_BINARY_DIR}/root/FONTS.BIN")
set(backdrop "${CMAKE_CURRENT_BINARY_DIR}/root/BACKDROP.BIN")
file(MAKE_DIRECTORY "${generated}")

function(import_car_or_arena name folder bank)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/assets/${folder}/${name}")
    add_custom_command(OUTPUT "${generated}/${name}.c" "${generated}/${name}.h"
        COMMAND "${Python3_EXECUTABLE}" "${importer}" --input "${source}.obj"
            --out-prefix "${generated}/${name}" --flip-z --palette-index "${bank}"
            --max-texture-width 192 --max-texture-height 192 --sampling nearest
        DEPENDS "${source}.obj" "${importer}" ${ARGN}
        VERBATIM)
    target_sources(league PRIVATE "${generated}/${name}.c" "${generated}/${name}.h")
endfunction()

add_executable(league src/main.c src/drive.c src/bot.c src/match.c src/sway.c src/background.c src/field_lines.c src/palette.c src/text.c src/disc.c src/music.c)
add_custom_command(OUTPUT "${generated}/arena_art.h" "${backdrop}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/root"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/arena_background.py"
            "${generated}/arena_art.h" "${backdrop}"
    DEPENDS tools/arena_background.py tools/pitch.py assets/stadium/future.png assets/stadium/robots.png
    VERBATIM)
add_custom_command(OUTPUT "${font_bank}" "${generated}/game_fonts.h"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/root"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/game_fonts.py"
            "${generated}/game_fonts.h" "${font_bank}"
    DEPENDS tools/game_fonts.py assets/fonts/Bungee-Regular.ttf assets/fonts/PressStart2P-Regular.ttf
    VERBATIM)
target_sources(league PRIVATE "${generated}/arena_art.h" "${generated}/game_fonts.h")
target_include_directories(league PRIVATE "${generated}")
target_link_libraries(league PRIVATE LibSaturn::Saturn)
file(GLOB arena_textures CONFIGURE_DEPENDS assets/stadium/*.png)
import_car_or_arena(stadium stadium 2 assets/stadium/stadium.mtl ${arena_textures})
import_car_or_arena(floor stadium 3 assets/stadium/floor.mtl assets/stadium/floor_blue.png assets/stadium/floor_orange.png)
import_car_or_arena(raio cars 5 assets/cars/paint.mtl assets/cars/paint.png)
import_car_or_arena(brasa cars 6 assets/cars/paint.mtl assets/cars/paint.png)
import_car_or_arena(raio_lod cars 7 assets/cars/paint.mtl assets/cars/paint.png)
import_car_or_arena(brasa_lod cars 4 assets/cars/paint.mtl assets/cars/paint.png)
libsaturn_configure_executable(league)
libsaturn_add_binary(league)

# The disc boots the intro (movie and title screen), which then runs the game.
add_executable(league_intro src/intro.c src/music.c)
add_custom_command(OUTPUT "${generated}/title_art.h"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/title_screen.py"
            "${generated}/title_art.h"
    DEPENDS tools/title_screen.py tools/game_fonts.py assets/title/title.png assets/fonts/PressStart2P-Regular.ttf
    VERBATIM)
target_sources(league_intro PRIVATE "${generated}/title_art.h")
target_include_directories(league_intro PRIVATE "${generated}")
target_link_libraries(league_intro PRIVATE LibSaturn::Saturn)
libsaturn_configure_executable(league_intro)
libsaturn_add_binary(league_intro)

find_file(LIBSATURN_INTRO_MOVIE libsaturn_intro.mov NO_DEFAULT_PATH REQUIRED
    HINTS "${LibSaturn_DIR}/../../../share/libsaturn/assets/movies")
set(sound_bank "${CMAKE_CURRENT_BINARY_DIR}/root/SOUNDS.BIN")
file(GLOB_RECURSE sound_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/audio/*.wav")
add_custom_command(OUTPUT "${sound_bank}" "${generated}/sound_bank.h"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/root" "${generated}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_sounds.py"
            "${sound_bank}" "${generated}/sound_bank.h"
    DEPENDS tools/make_sounds.py ${sound_sources}
    VERBATIM)
target_sources(league PRIVATE src/audio.c "${generated}/sound_bank.h")

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/root/GAME.BIN" "${CMAKE_CURRENT_BINARY_DIR}/root/LSINTRO.MOV"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/root"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_BINARY_DIR}/league.app.bin" "${CMAKE_CURRENT_BINARY_DIR}/root/GAME.BIN"
    COMMAND "${CMAKE_COMMAND}" -E copy "${LIBSATURN_INTRO_MOVIE}" "${CMAKE_CURRENT_BINARY_DIR}/root/LSINTRO.MOV"
    DEPENDS league "${LIBSATURN_INTRO_MOVIE}"
    VERBATIM)
libsaturn_add_disc(league_intro NAME league
    ROOT_FILES "${CMAKE_CURRENT_BINARY_DIR}/root/GAME.BIN" "${CMAKE_CURRENT_BINARY_DIR}/root/LSINTRO.MOV"
               "${sound_bank}" "${font_bank}" "${backdrop}")
# The music goes after the data as CD audio: the menu theme on track 2, then
# the match songs.
set(tracks)
foreach(song menu match1 match2 match3)
    set(track "${CMAKE_CURRENT_BINARY_DIR}/music/${song}.pcm")
    add_custom_command(OUTPUT "${track}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../lib-saturn/tools/convert_cd_audio.py"
                --input "${CMAKE_CURRENT_SOURCE_DIR}/assets/music/${song}.mp3" --output "${track}"
        DEPENDS "assets/music/${song}.mp3"
        VERBATIM)
    list(APPEND tracks "${track}")
endforeach()
set(disc "${CMAKE_CURRENT_BINARY_DIR}/disc/league")
add_custom_target(league_disc
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_disc.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/../lib-saturn/tools" "${disc}.iso" "${disc}.bin" "${disc}.cue" ${tracks}
    DEPENDS ${tracks}
    VERBATIM)
add_dependencies(league_disc league_intro_disc)
