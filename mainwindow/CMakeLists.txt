cmake_minimum_required(VERSION 3.21)
project(linuxscp-mainwindow LANGUAGES CXX)
# Wersja do dziennika sesji: skrót commita z gita (przy konfiguracji)
execute_process(COMMAND git describe --always --dirty WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                OUTPUT_VARIABLE LINUXSCP_GIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
add_compile_definitions(LINUXSCP_VERSION="0.1-${LINUXSCP_GIT}")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBSSH REQUIRED IMPORTED_TARGET libssh>=0.10)
pkg_check_modules(OPENSSL REQUIRED IMPORTED_TARGET openssl>=3.2)   # klucze .ppk (AES, Argon2)
# FTP/FTPS przez libcurl (pakiet libcurl-devel); bez niego FTP jest niedostępne
pkg_check_modules(LIBCURL IMPORTED_TARGET libcurl)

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

# Tłumaczenia z upstream/translations (słownik angielski -> polski)
add_custom_command(
  OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/res/i18n/pl.json
  COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/../tools/gen_translation.py
          ${CMAKE_CURRENT_SOURCE_DIR}/../upstream PL ${CMAKE_CURRENT_SOURCE_DIR}/res/i18n/pl.json
          ${CMAKE_CURRENT_SOURCE_DIR}/res/i18n/pl_extra.json
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../tools/gen_translation.py ${CMAKE_CURRENT_SOURCE_DIR}/../tools/dfm.py
          ${CMAKE_CURRENT_SOURCE_DIR}/../upstream/translations/PL.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/res/i18n/pl_extra.json
  COMMENT "Generowanie słownika tłumaczeń")

# Okna budowane w całości z .dfm przez DfmForm (tools/gen_form.py)
set(DFM_FORMS Preferences FullSynchronize SynchronizeChecklist Synchronize SiteAdvanced ImportSessions CopyParams CopyParamCustom CopyParamPreset OpenDirectory LocationProfiles FileFind EditMask CustomCommand Console)
set(DFM_FORM_JSON)
foreach(form ${DFM_FORMS})
  list(APPEND DFM_FORM_JSON res/forms/${form}.json)
endforeach()
add_custom_command(
  OUTPUT ${DFM_FORM_JSON}
  COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/../tools/gen_form.py
          ${FORMS_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/res/forms ${DFM_FORMS}
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../tools/gen_form.py ${CMAKE_CURRENT_SOURCE_DIR}/../tools/dfm.py
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  COMMENT "Generowanie okien z plików .dfm")

qt_add_executable(linuxscp
  src/main.cpp
  src/mainwindow.cpp src/mainwindow.h
  src/filepanel.cpp src/filepanel.h
  src/dirmodel.cpp src/dirmodel.h
  src/uidef.cpp src/uidef.h
  src/filesystem.cpp src/filesystem.h
  src/remotefilesystem.cpp src/remotefilesystem.h src/backend.h
  src/sshconnection.cpp src/sshconnection.h
  src/ppkkey.cpp src/ppkkey.h src/netconnect.cpp src/netconnect.h
  src/sftpbackend.cpp src/scpbackend.cpp src/ftpbackend.cpp
  src/httpsession.cpp src/httpsession.h src/tlscert.cpp src/tlscert.h src/webdavbackend.cpp src/s3backend.cpp
  src/sessiondata.cpp src/sessiondata.h src/passwords.cpp src/passwords.h src/passworddialogs.cpp src/passworddialogs.h src/customdialog.h
  src/bookmarks.cpp src/bookmarks.h src/bookmarkdialogs.cpp src/bookmarkdialogs.h
  src/findfiles.cpp src/findfiles.h src/editmask.cpp src/editmask.h
  src/customcommand.cpp src/customcommand.h src/customcommanddialogs.cpp src/customcommanddialogs.h
  src/sessioncolor.cpp src/sessioncolor.h
  src/script.cpp src/script.h
  src/logindialog.cpp src/logindialog.h
  src/siteadvanced.cpp src/siteadvanced.h
  src/importsessions.cpp src/importsessions.h
  src/transferqueue.cpp src/transferqueue.h
  src/copydialog.cpp src/copydialog.h
  src/copyparamsframe.cpp src/copyparamsframe.h
  src/opdialogs.cpp src/opdialogs.h
  src/editor.cpp src/editor.h
  src/sessionlog.cpp src/sessionlog.h
  src/config.cpp src/config.h src/copyparam.cpp src/copyparam.h src/filemasks.cpp src/filemasks.h
  src/dfmform.cpp src/dfmform.h
  src/preferences.cpp src/preferences.h
  src/translator.cpp src/translator.h
  src/xdgapps.cpp src/xdgapps.h
  src/sync.cpp src/sync.h
  src/syncdialogs.cpp src/syncdialogs.h
  src/keepuptodate.cpp src/keepuptodate.h
  src/anchors.h
  src/winlook.h
)
qt_add_resources(linuxscp ui_data
  PREFIX "/"
  BASE res
  FILES res/mainwindow.json ${DFM_FORM_JSON} res/i18n/pl.json res/script_help.json)
target_link_libraries(linuxscp PRIVATE Qt6::Widgets PkgConfig::LIBSSH PkgConfig::OPENSSL)
if(LIBCURL_FOUND)
  target_link_libraries(linuxscp PRIVATE PkgConfig::LIBCURL)
  target_compile_definitions(linuxscp PRIVATE HAVE_LIBCURL)
endif()

# Test integracyjny przesyłania (wymaga serwera testowego, zob. testenv/vm-setup.sh)
qt_add_executable(transfer_test
  tests/transfer_test.cpp
  src/transferqueue.cpp src/remotefilesystem.cpp src/sshconnection.cpp src/ppkkey.cpp src/netconnect.cpp src/sftpbackend.cpp src/scpbackend.cpp src/ftpbackend.cpp src/httpsession.cpp src/tlscert.cpp src/webdavbackend.cpp src/s3backend.cpp src/customcommand.cpp src/filesystem.cpp src/dirmodel.cpp src/sessiondata.cpp src/passwords.cpp
  src/config.cpp src/sessionlog.cpp src/copyparam.cpp src/filemasks.cpp src/translator.cpp src/sync.cpp)
target_include_directories(transfer_test PRIVATE src)
target_link_libraries(transfer_test PRIVATE Qt6::Widgets PkgConfig::LIBSSH PkgConfig::OPENSSL)
if(LIBCURL_FOUND)
  target_link_libraries(transfer_test PRIVATE PkgConfig::LIBCURL)
  target_compile_definitions(transfer_test PRIVATE HAVE_LIBCURL)
endif()

# Test konfiguracji (bez serwera): XDG_CONFIG_HOME=<tmp> ./config_test
qt_add_executable(config_test tests/config_test.cpp src/bookmarks.cpp src/customcommand.cpp src/sessionlog.cpp src/config.cpp src/copyparam.cpp src/filemasks.cpp src/sessiondata.cpp src/passwords.cpp)
target_include_directories(config_test PRIVATE src)
target_link_libraries(config_test PRIVATE Qt6::Gui PkgConfig::OPENSSL)

# Klucze PuTTY (.ppk) – logowanie na serwer testowy (klucze z puttygen, zob. README)
qt_add_executable(ppk_test tests/ppk_test.cpp src/customcommand.cpp src/ppkkey.cpp src/netconnect.cpp src/sshconnection.cpp src/sessiondata.cpp src/passwords.cpp src/config.cpp src/sessionlog.cpp src/copyparam.cpp src/filemasks.cpp)
target_include_directories(ppk_test PRIVATE src)
target_link_libraries(ppk_test PRIVATE Qt6::Gui PkgConfig::LIBSSH PkgConfig::OPENSSL)

# Import stron (bez serwera): ./import_test ../tests/import
qt_add_executable(import_test tests/import_test.cpp src/customcommand.cpp src/importsessions.cpp src/sessiondata.cpp src/passwords.cpp src/config.cpp src/copyparam.cpp src/filemasks.cpp src/dfmform.cpp src/translator.cpp)
target_include_directories(import_test PRIVATE src)
target_link_libraries(import_test PRIVATE Qt6::Widgets PkgConfig::OPENSSL)
