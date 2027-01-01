cmake_minimum_required(VERSION 3.21)
project(duxpad VERSION 0.1.2 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
option(DUXPAD_SANITIZE "Build with address and undefined-behaviour sanitisers" OFF)
option(DUXPAD_TESTS "Build the tests" ON)
set(DUXPAD_MD4C_SOURCE "" CACHE PATH "md4c source folder to build in, instead of using the installed library")
# Needed for Google Drive backup. Never put these in the repository: Google forbids it.
set(DUXPAD_GOOGLE_CLIENT_ID "$ENV{DUXPAD_GOOGLE_CLIENT_ID}" CACHE STRING "Google OAuth client, of type Desktop app")
set(DUXPAD_GOOGLE_CLIENT_SECRET "$ENV{DUXPAD_GOOGLE_CLIENT_SECRET}" CACHE STRING "The secret that belongs to it")
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
find_package(Qt6 6.8 REQUIRED COMPONENTS Quick Network)
# Older md4c versions read some notes differently, so saving would change them.
if(DUXPAD_MD4C_SOURCE)
  enable_language(C)
  add_library(md4c STATIC ${DUXPAD_MD4C_SOURCE}/src/md4c.c)
  target_include_directories(md4c PUBLIC ${DUXPAD_MD4C_SOURCE}/src)
  target_compile_definitions(md4c PRIVATE MD4C_USE_UTF8)
  add_link_options(-Wl,--exclude-libs,ALL) # keep our copy from mixing with one the shell has loaded
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(MD4C REQUIRED IMPORTED_TARGET md4c>=0.6)
  add_library(md4c ALIAS PkgConfig::MD4C)
endif()
add_compile_options(-Wall -Wextra)
if(DUXPAD_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

add_library(duxcore STATIC src/model.h src/mdread.cpp src/mdwrite.cpp
  src/docio.h src/docio.cpp src/styler.h src/styler.cpp src/controller.h src/controller.cpp src/files.h src/files.cpp src/safety.h src/safety.cpp
  src/drive.h src/drive.cpp)
target_link_libraries(duxcore PUBLIC Qt6::Quick Qt6::Network md4c ${CMAKE_DL_LIBS})

if(DUXPAD_GOOGLE_CLIENT_ID)
  target_compile_definitions(duxcore PRIVATE DUXPAD_GOOGLE_CLIENT_ID="${DUXPAD_GOOGLE_CLIENT_ID}" DUXPAD_GOOGLE_CLIENT_SECRET="${DUXPAD_GOOGLE_CLIENT_SECRET}")
endif()

add_library(duxpadnative MODULE src/plugin.cpp src/remote.qrc)
set_target_properties(duxpadnative PROPERTIES AUTORCC ON)
target_link_libraries(duxpadnative PRIVATE duxcore)
set_target_properties(duxpadnative PROPERTIES PREFIX "lib")

# A runnable copy of the plugin, used by the tests and by install.sh.
set(STAGE ${CMAKE_BINARY_DIR}/stage)
add_custom_command(TARGET duxpadnative POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory ${STAGE}/native
  COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/native/qmldir $<TARGET_FILE:duxpadnative> ${STAGE}/native
  COMMAND ${CMAKE_COMMAND} -E create_symlink ${CMAKE_SOURCE_DIR}/core ${STAGE}/core
  COMMAND ${CMAKE_COMMAND} -E create_symlink ${CMAKE_SOURCE_DIR}/tests/ScrollView.qml ${STAGE}/ScrollView.qml
  COMMAND ${CMAKE_COMMAND} -E create_symlink ${CMAKE_SOURCE_DIR}/tests/tst_store.qml ${STAGE}/tst_store.qml)

if(DUXPAD_TESTS)
  enable_testing()
  find_package(Qt6 REQUIRED COMPONENTS Test)
  add_executable(tst_markdown tests/tst_markdown.cpp)
  target_link_libraries(tst_markdown PRIVATE duxcore Qt6::Test)
  add_test(NAME markdown COMMAND tst_markdown)
  add_executable(tst_editor tests/tst_editor.cpp)
  target_compile_definitions(tst_editor PRIVATE STAGE="${STAGE}")
  target_link_libraries(tst_editor PRIVATE duxcore Qt6::Test)
  add_dependencies(tst_editor duxpadnative)
  add_test(NAME editor COMMAND tst_editor)
  add_executable(tst_drive tests/tst_drive.cpp)
  target_link_libraries(tst_drive PRIVATE duxcore Qt6::Test)
  add_test(NAME drive COMMAND tst_drive)
  add_test(NAME store COMMAND ${CMAKE_SOURCE_DIR}/tests/store.sh ${STAGE}/tst_store.qml)
  set_tests_properties(editor PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
