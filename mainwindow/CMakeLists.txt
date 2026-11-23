cmake_minimum_required(VERSION 3.21)
project(linuxscp-mainwindow LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBSSH REQUIRED IMPORTED_TARGET libssh>=0.10)

# res/mainwindow.json generujemy z plików .dfm WinSCP
set(FORMS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../upstream/source/forms)
add_custom_command(
  OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/res/mainwindow.json
  COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/../tools/gen_mainwindow.py
          ${FORMS_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/res/mainwindow.json
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../tools/gen_mainwindow.py
          ${CMAKE_CURRENT_SOURCE_DIR}/../tools/dfm.py
          ${FORMS_DIR}/ScpCommander.dfm ${FORMS_DIR}/CustomScpExplorer.dfm ${FORMS_DIR}/NonVisual.dfm
  COMMENT "Generowanie mainwindow.json z plików .dfm")

qt_add_executable(linuxscp
  src/main.cpp
  src/mainwindow.cpp src/mainwindow.h
  src/filepanel.cpp src/filepanel.h
  src/dirmodel.cpp src/dirmodel.h
  src/uidef.cpp src/uidef.h
  src/filesystem.cpp src/filesystem.h
  src/sftpfilesystem.cpp src/sftpfilesystem.h
  src/sessiondata.cpp src/sessiondata.h
  src/logindialog.cpp src/logindialog.h
  src/transferqueue.cpp src/transferqueue.h
  src/copydialog.cpp src/copydialog.h
  src/opdialogs.cpp src/opdialogs.h
  src/editor.cpp src/editor.h
  src/anchors.h
  src/winlook.h
)
qt_add_resources(linuxscp ui_data
  PREFIX "/"
  BASE res
  FILES res/mainwindow.json)
target_link_libraries(linuxscp PRIVATE Qt6::Widgets PkgConfig::LIBSSH)

# Test integracyjny przesyłania (wymaga serwera testowego, zob. testenv/vm-setup.sh)
qt_add_executable(transfer_test
  tests/transfer_test.cpp
  src/transferqueue.cpp src/sftpfilesystem.cpp src/filesystem.cpp src/dirmodel.cpp src/sessiondata.cpp)
target_include_directories(transfer_test PRIVATE src)
target_link_libraries(transfer_test PRIVATE Qt6::Widgets PkgConfig::LIBSSH)
