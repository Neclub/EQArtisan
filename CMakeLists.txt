cmake_minimum_required(VERSION 3.21)

project(EQArtisansPrizeTracker VERSION 0.3.9 LANGUAGES CXX)

if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(glfw3 CONFIG REQUIRED)
find_package(OpenGL REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(unofficial-sqlite3 CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

function(eq_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# Core library: parsing, database and planning logic. No UI dependencies,
# so it can be shared by the app and the verification tool.
add_library(eq_core STATIC
    src/parsers/EQFileParser.cpp
    src/db/DatabaseManager.cpp
    src/logic/RecipeEngine.cpp
    src/core/UpdateChecker.cpp
)
target_include_directories(eq_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(eq_core PUBLIC unofficial::sqlite3::sqlite3 nlohmann_json::nlohmann_json)
if(WIN32)
    target_link_libraries(eq_core PUBLIC winhttp bcrypt shell32)
endif()
eq_set_warnings(eq_core)

add_executable(EQArtisansPrizeTracker
    src/main.cpp
    src/ui/MainWindow.cpp
    src/ui/MainWindowBooks.cpp
    src/ui/MainWindowDashboard.cpp
    src/ui/MainWindowGuide.cpp
    src/ui/MainWindowQueue.cpp
    src/ui/MainWindowRecipes.cpp
    src/ui/MainWindowSettings.cpp
    src/ui/MainWindowShopping.cpp
    src/ui/Theme.cpp
)
target_link_libraries(EQArtisansPrizeTracker PRIVATE eq_core imgui::imgui glfw OpenGL::GL)
# Compared against the GitHub release tag to find updates.
target_compile_definitions(EQArtisansPrizeTracker PRIVATE EQ_APP_VERSION="${PROJECT_VERSION}")
eq_set_warnings(EQArtisansPrizeTracker)
if(WIN32)
    # Embed the app icon (assets/icon.ico) into the exe.
    target_sources(EQArtisansPrizeTracker PRIVATE src/app.rc)
    set_source_files_properties(src/app.rc PROPERTIES OBJECT_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.ico)
    set_target_properties(EQArtisansPrizeTracker PROPERTIES WIN32_EXECUTABLE ON)
    if(MSVC)
        target_link_options(EQArtisansPrizeTracker PRIVATE /ENTRY:mainCRTStartup)
    endif()
    target_link_libraries(EQArtisansPrizeTracker PRIVATE shell32 ole32)
endif()

# Copy the database and seed JSON next to the executable on every build, so a
# rebuilt database is picked up even when no source file changed.
add_custom_target(copy_data ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:EQArtisansPrizeTracker>/data
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_CURRENT_SOURCE_DIR}/data/eq_tradeskills.db
            ${CMAKE_CURRENT_SOURCE_DIR}/data/seed_sample.json
            $<TARGET_FILE_DIR:EQArtisansPrizeTracker>/data/
)

# Command-line verification tool that checks parsing and planning against
# sample character dumps.
add_executable(eq_verify tests/verify_sample.cpp)
target_link_libraries(eq_verify PRIVATE eq_core)
eq_set_warnings(eq_verify)

add_executable(eq_verify_update tests/verify_update.cpp)
target_link_libraries(eq_verify_update PRIVATE eq_core)
eq_set_warnings(eq_verify_update)

enable_testing()
add_test(NAME verify_update COMMAND eq_verify_update)
add_test(NAME verify_sample
    COMMAND eq_verify
            --db ${CMAKE_CURRENT_SOURCE_DIR}/data/eq_tradeskills.db
            --dir ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures
            --character Sample_test
)
