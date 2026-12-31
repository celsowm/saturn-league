cmake_minimum_required(VERSION 3.21)
project(SaturnLeague LANGUAGES C CXX ASM)
find_package(LibSaturn 0.2 CONFIG REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(importer "${CMAKE_CURRENT_SOURCE_DIR}/../lib-saturn/tools/import_model.py")
set(generated "${CMAKE_CURRENT_BINARY_DIR}/models")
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

add_executable(league src/main.c src/drive.c src/bot.c src/background.c src/field_lines.c src/palette.c)
add_custom_command(OUTPUT "${generated}/arena_art.h"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/arena_background.py"
            "${generated}/arena_art.h"
    DEPENDS tools/arena_background.py assets/stadium/future.png assets/stadium/robots.png
    VERBATIM)
target_sources(league PRIVATE "${generated}/arena_art.h")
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
libsaturn_add_disc(league)
