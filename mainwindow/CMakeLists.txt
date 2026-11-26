cmake_minimum_required(VERSION 3.21)
project(tuxscp VERSION 0.1.1 LANGUAGES CXX)
# Wersja do dziennika sesji: skrót commita z gita (przy konfiguracji)
execute_process(COMMAND git describe --always --dirty WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                OUTPUT_VARIABLE TUXSCP_GIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
add_compile_definitions(TUXSCP_VERSION="${PROJECT_VERSION}-${TUXSCP_GIT}")
# Strona projektu w oknie "O programie" (pusta – bez odnośnika)
set(TUXSCP_HOMEPAGE_URL "https://github.com/Lujek69/tuxscp" CACHE STRING "Adres strony projektu TuxSCP")
set(TUXSCP_HOMEPAGE "${TUXSCP_HOMEPAGE_URL}")
add_compile_definitions(TUXSCP_HOMEPAGE="${TUXSCP_HOMEPAGE}")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Typ kompilacji" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets DBus Network)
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
          ${FORMS_DIR}/ScpCommander.dfm ${FORMS_DIR}/ScpExplorer.dfm ${FORMS_DIR}/CustomScpExplorer.dfm ${FORMS_DIR}/NonVisual.dfm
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

# Pozostałe języki WinSCP (upstream/translations/XX.ini, bez pustych HI, HY, SQ): słowniki
# budowane przy kompilacji; napisy dodane w porcie (pl_extra.json) mają tylko polskie tłumaczenie
set(TUXSCP_LANGUAGES AF AR BE BG BN CA CH CHS CS DA DE EL ES ET FA FI FP FR GL HE HR HU IN IS IT JP KA KO LT LV MK
    MS MYA NL NO PA PT PTG RO RU SK SL SRL SV TA TH TR UK VI XXE XXK)
set(TUXSCP_LANGUAGE_JSON)
foreach(code IN LISTS TUXSCP_LANGUAGES)
  string(TOLOWER ${code} lower)
  set(out ${CMAKE_CURRENT_BINARY_DIR}/i18n/${lower}.json)
  set(extra ${CMAKE_CURRENT_SOURCE_DIR}/res/i18n/${lower}_extra.json)
  add_custom_command(
    OUTPUT ${out}
    COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/../tools/gen_translation.py
            ${CMAKE_CURRENT_SOURCE_DIR}/../upstream ${code} ${out} ${extra}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../tools/gen_translation.py ${CMAKE_CURRENT_SOURCE_DIR}/../tools/dfm.py
            ${CMAKE_CURRENT_SOURCE_DIR}/../upstream/translations/${code}.ini
    COMMENT "Słownik tłumaczeń ${code}")
  list(APPEND TUXSCP_LANGUAGE_JSON ${out})
endforeach()

# Okna budowane w całości z .dfm przez DfmForm (tools/gen_form.py)
set(DFM_FORMS Preferences FullSynchronize SynchronizeChecklist Synchronize SiteAdvanced ImportSessions CopyParams CopyParamCustom CopyParamPreset OpenDirectory LocationProfiles FileFind EditMask CustomCommand Console EditorPreferences SelectMask FileSystemInfo About License GenerateUrl Symlink CopyLocal RemoteTransfer Cleanup)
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

qt_add_executable(tuxscp
  src/main.cpp
  src/mainwindow.cpp src/mainwindow.h
  src/filepanel.cpp src/filepanel.h
  src/dirmodel.cpp src/dirmodel.h
  src/uidef.cpp src/uidef.h
  src/filesystem.cpp src/filesystem.h
  src/remotefilesystem.cpp src/remotefilesystem.h src/backend.h
  src/authenticate.cpp src/authenticate.h
  src/publickey.cpp src/publickey.h
  src/dirtree.cpp src/dirtree.h
  src/configtools.cpp src/configtools.h
  src/integration.cpp src/integration.h
  src/sshconnection.cpp src/sshconnection.h
  src/ppkkey.cpp src/ppkkey.h src/netconnect.cpp src/netconnect.h
  src/sftpbackend.cpp src/scpbackend.cpp src/ftpbackend.cpp
  src/httpsession.cpp src/httpsession.h src/tlscert.cpp src/tlscert.h src/webdavbackend.cpp src/s3backend.cpp
  src/sessiondata.cpp src/sessiondata.h src/passwords.cpp src/passwords.h src/passworddialogs.cpp src/passworddialogs.h src/customdialog.h
  src/bookmarks.cpp src/bookmarks.h src/bookmarkdialogs.cpp src/bookmarkdialogs.h
  src/findfiles.cpp src/findfiles.h src/editmask.cpp src/editmask.h src/selectmask.cpp src/selectmask.h src/infodialogs.cpp src/infodialogs.h src/generateurl.cpp src/generateurl.h src/localcopy.cpp src/localcopy.h src/remotetransfer.cpp src/remotetransfer.h src/msgdlg.cpp src/msgdlg.h
  src/customcommand.cpp src/customcommand.h src/customcommanddialogs.cpp src/customcommanddialogs.h
  src/sessioncolor.cpp src/sessioncolor.h
  src/script.cpp src/script.h
  src/editorprefsdialog.cpp src/editorprefsdialog.h
  src/logindialog.cpp src/logindialog.h
  src/siteadvanced.cpp src/siteadvanced.h
  src/importsessions.cpp src/importsessions.h
  src/transferqueue.cpp src/transferqueue.h
  src/copydialog.cpp src/copydialog.h
  src/copyparamsframe.cpp src/copyparamsframe.h
  src/opdialogs.cpp src/opdialogs.h
  src/editor.cpp src/editor.h
  src/sessionlog.cpp src/sessionlog.h
  src/extensions.cpp src/extensions.h src/extensiondialog.cpp src/extensiondialog.h
  src/config.cpp src/config.h src/copyparam.cpp src/copyparam.h src/filemasks.cpp src/filemasks.h
  src/dfmform.cpp src/dfmform.h
  src/preferences.cpp src/preferences.h
  src/translator.cpp src/translator.h
  src/xdgapps.cpp src/xdgapps.h
  src/sync.cpp src/sync.h
  src/syncdialogs.cpp src/syncdialogs.h
  src/keepuptodate.cpp src/keepuptodate.h
  src/anchors.h
  src/winlook.h src/systemtheme.cpp src/systemtheme.h
)
qt_add_resources(tuxscp ui_data
  PREFIX "/"
  BASE res
  FILES res/mainwindow.json ${DFM_FORM_JSON} res/i18n/pl.json res/script_help.json)
qt_add_resources(tuxscp languages
  PREFIX "/i18n"
  BASE ${CMAKE_CURRENT_BINARY_DIR}/i18n
  FILES ${TUXSCP_LANGUAGE_JSON})
# Tekst licencji (okno "O programie" > "Licencja...")
qt_add_resources(tuxscp license_text
  PREFIX "/"
  BASE ${CMAKE_CURRENT_SOURCE_DIR}/..
  FILES ${CMAKE_CURRENT_SOURCE_DIR}/../LICENSE)
# Ikona programu (logo z art/icons/atlas/logo.png, rozmiary w packaging/) – także jako ikona okien
qt_add_resources(tuxscp app_icons
  PREFIX "/icons"
  BASE packaging
  FILES packaging/tuxscp-16.png packaging/tuxscp-32.png packaging/tuxscp-48.png
        packaging/tuxscp-64.png packaging/tuxscp-128.png packaging/tuxscp-256.png)
# Motyw ikon TuxSCP (art/icons/slice.py z atlasów art/icons/atlas): :/icons/TuxSCP/...
file(GLOB_RECURSE ICON_THEME_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS res/icons/TuxSCP/*)
qt_add_resources(tuxscp icon_theme
  PREFIX "/icons"
  BASE res/icons
  FILES ${ICON_THEME_FILES})
target_link_libraries(tuxscp PRIVATE Qt6::Widgets Qt6::DBus Qt6::Network PkgConfig::LIBSSH PkgConfig::OPENSSL)
if(LIBCURL_FOUND)
  target_link_libraries(tuxscp PRIVATE PkgConfig::LIBCURL)
  target_compile_definitions(tuxscp PRIVATE HAVE_LIBCURL)
endif()

# Test integracyjny przesyłania (wymaga serwera testowego, zob. testenv/vm-setup.sh)
qt_add_executable(transfer_test
  tests/transfer_test.cpp
  src/transferqueue.cpp src/remotefilesystem.cpp src/msgdlg.cpp src/sshconnection.cpp src/ppkkey.cpp src/netconnect.cpp src/sftpbackend.cpp src/scpbackend.cpp src/ftpbackend.cpp src/httpsession.cpp src/tlscert.cpp src/webdavbackend.cpp src/s3backend.cpp src/customcommand.cpp src/filesystem.cpp src/dirmodel.cpp src/sessiondata.cpp src/passwords.cpp
  src/config.cpp src/extensions.cpp src/sessionlog.cpp src/copyparam.cpp src/filemasks.cpp src/translator.cpp src/sync.cpp)
target_include_directories(transfer_test PRIVATE src)
target_link_libraries(transfer_test PRIVATE Qt6::Widgets PkgConfig::LIBSSH PkgConfig::OPENSSL)
if(LIBCURL_FOUND)
  target_link_libraries(transfer_test PRIVATE PkgConfig::LIBCURL)
  target_compile_definitions(transfer_test PRIVATE HAVE_LIBCURL)
endif()

# Test konfiguracji (bez serwera): XDG_CONFIG_HOME=<tmp> ./config_test
qt_add_executable(config_test tests/config_test.cpp src/bookmarks.cpp src/customcommand.cpp src/sessionlog.cpp src/config.cpp src/extensions.cpp src/copyparam.cpp src/filemasks.cpp src/sessiondata.cpp src/passwords.cpp)
target_include_directories(config_test PRIVATE src)
target_link_libraries(config_test PRIVATE Qt6::Gui PkgConfig::OPENSSL)

# Klucze PuTTY (.ppk) – logowanie na serwer testowy (klucze z puttygen, zob. README)
qt_add_executable(ppk_test tests/ppk_test.cpp src/customcommand.cpp src/ppkkey.cpp src/netconnect.cpp src/sshconnection.cpp src/sessiondata.cpp src/passwords.cpp src/config.cpp src/extensions.cpp src/sessionlog.cpp src/copyparam.cpp src/filemasks.cpp)
target_include_directories(ppk_test PRIVATE src)
target_link_libraries(ppk_test PRIVATE Qt6::Gui PkgConfig::LIBSSH PkgConfig::OPENSSL)

# Import stron (bez serwera): ./import_test ../tests/import
qt_add_executable(import_test tests/import_test.cpp src/customcommand.cpp src/importsessions.cpp src/sessiondata.cpp src/passwords.cpp src/config.cpp src/extensions.cpp src/copyparam.cpp src/filemasks.cpp src/dfmform.cpp src/translator.cpp)
target_include_directories(import_test PRIVATE src)
target_link_libraries(import_test PRIVATE Qt6::Widgets PkgConfig::OPENSSL)

# ---------------------------------------------------------------------------
# Instalacja: cmake --install build [--prefix ~/.local]; paczki: cpack (RPM i tar.gz)
include(GNUInstallDirs)
install(TARGETS tuxscp RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/tuxscp.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES packaging/tuxscp.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
foreach(size 16 22 24 32 48 64 128 256 512)
  install(FILES packaging/tuxscp-${size}.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps
          RENAME tuxscp.png)
endforeach()
install(FILES ../README.md ../LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR})
# Przykładowe rozszerzenia (rozszerzenia wspólne "commonext": <prefix>/share/tuxscp/extensions)
install(DIRECTORY extensions/ DESTINATION ${CMAKE_INSTALL_DATADIR}/tuxscp/extensions
        FILES_MATCHING PATTERN "*.WinSCPextension*"
        PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)

set(CPACK_PACKAGE_NAME tuxscp)
set(CPACK_PACKAGE_VENDOR "TuxSCP")
set(CPACK_PACKAGE_CONTACT "TuxSCP")
set(CPACK_RPM_PACKAGE_URL "${TUXSCP_HOMEPAGE}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "SFTP, SCP, FTP, WebDAV and S3 client (Linux port of WinSCP)")
set(CPACK_PACKAGE_DESCRIPTION "Native Linux port of WinSCP: two-panel Commander interface, sites stored in WinSCP.ini, transfer queue, synchronization, custom commands and scripting.")
set(CPACK_RESOURCE_FILE_LICENSE ${CMAKE_CURRENT_SOURCE_DIR}/../LICENSE)
set(CPACK_GENERATOR "RPM;TGZ")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-or-later")
set(CPACK_RPM_PACKAGE_GROUP "Applications/Internet")
set(CPACK_RPM_PACKAGE_RELEASE 1)
set(CPACK_RPM_PACKAGE_RELEASE_DIST ON)
set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
# Biblioteki (Qt, libssh, libcurl, OpenSSL) dopisuje automatycznie rpmbuild; motyw ikon i czcionka – jawnie
set(CPACK_RPM_PACKAGE_REQUIRES "adwaita-icon-theme-legacy, liberation-sans-fonts, qt6-qtsvg")
set(CPACK_RPM_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
    /usr/share/applications /usr/share/metainfo /usr/share/icons /usr/share/icons/hicolor
    /usr/share/icons/hicolor/scalable /usr/share/icons/hicolor/scalable/apps)
foreach(size 16 22 24 32 48 64 128 256 512)
  list(APPEND CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
       /usr/share/icons/hicolor/${size}x${size} /usr/share/icons/hicolor/${size}x${size}/apps)
endforeach()
set(CPACK_RPM_POST_INSTALL_SCRIPT_FILE ${CMAKE_CURRENT_SOURCE_DIR}/packaging/rpm-post.sh)
set(CPACK_RPM_POST_UNINSTALL_SCRIPT_FILE ${CMAKE_CURRENT_SOURCE_DIR}/packaging/rpm-post.sh)
# Debian/Ubuntu (cpack -G DEB, budowane w packaging/container): biblioteki z dpkg-shlibdeps
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "adwaita-icon-theme-legacy, fonts-liberation, qt6-svg-plugins")
set(CPACK_DEBIAN_PACKAGE_SECTION net)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "${TUXSCP_HOMEPAGE}")
include(CPack)
