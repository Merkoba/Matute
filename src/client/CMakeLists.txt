# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

# Everything except main(), so tests can link the GUI code.
add_library(matute_client STATIC
    about.cpp
    about.h
    action_buttons.cpp
    action_buttons.h
    background_switcher.cpp
    background_switcher.h
    buttons_window.cpp
    buttons_window.h
    background_view.cpp
    background_view.h
    box_drawing.cpp
    box_drawing.h
    code_editor.cpp
    code_editor.h
    command_palette.cpp
    command_palette.h
    combo_field.cpp
    combo_field.h
    completion_list.cpp
    completion_list.h
    combo_runner.cpp
    combo_runner.h
    controls.cpp
    controls.h
    daemon_client.cpp
    daemon_client.h
    drop_text.cpp
    drop_text.h
    find_bar.cpp
    find_bar.h
    fonts.cpp
    fonts.h
    icon_picker.cpp
    icon_picker.h
    icons.cpp
    icons.h
    key_bindings.cpp
    key_bindings.h
    key_bindings_window.cpp
    key_bindings_window.h
    key_map.cpp
    key_map.h
    layouts_window.cpp
    layouts_window.h
    main_window.cpp
    main_window.h
    modifier_taps.cpp
    modifier_taps.h
    mouse_gestures.cpp
    mouse_gestures.h
    notifier.cpp
    notifier.h
    overlay.cpp
    overlay.h
    pane_frame.cpp
    pane_frame.h
    popup_menu.cpp
    popup_menu.h
    screen_model.cpp
    screen_model.h
    screenshots.cpp
    screenshots.h
    settings_store.cpp
    settings_store.h
    settings_window.cpp
    settings_window.h
    shortcuts.cpp
    shortcuts.h
    sidebar.cpp
    sidebar.h
    splitter.cpp
    splitter.h
    tab_badge.cpp
    tab_badge.h
    tab_list.cpp
    tab_list.h
    tab_peek.cpp
    tab_peek.h
    terminal_area.cpp
    terminal_area.h
    terminal_renderer.cpp
    terminal_renderer.h
    terminal_view.cpp
    terminal_view.h
    theme.cpp
    theme.h
    title_bar.cpp
    title_bar.h
    url_detect.cpp
    url_detect.h
    web_access.cpp
    web_access.h
    window_frame.cpp
    window_frame.h
)

target_link_libraries(matute_client PUBLIC matute_ctl matute_protocol Qt6::Core Qt6::DBus Qt6::Gui Qt6::Widgets Qt6::Network Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Svg)
matute_target_defaults(matute_client)

if(MATUTE_PCH_EXPERIMENT)
    target_precompile_headers(matute_client PRIVATE
        <QApplication> <QGuiApplication> <QHBoxLayout> <QKeyEvent> <QLabel> <QLineEdit> <QMouseEvent>
        <QPainter> <QPointer> <QString> <QTimer> <QVBoxLayout> <QWidget>
        <algorithm> <expected> <memory> <optional> <string> <vector>
    )
endif()

# Icons (and later license texts) compiled into the binary, under :/icons/...
set(MATUTE_ICONS
    bell.svg
    check.svg
    chevron-down.svg
    chevron-left.svg
    chevron-right.svg
    chevron-up.svg
    go-back.svg
    filter.svg
    maximize.svg
    minimize.svg
    palette.svg
    plus.svg
    restore.svg
    search.svg
    split-down.svg
    split-right.svg
    x.svg
)

list(TRANSFORM MATUTE_ICONS PREPEND ${CMAKE_SOURCE_DIR}/resources/icons/ OUTPUT_VARIABLE MATUTE_ICON_FILES)

qt_add_resources(matute_client "matute_icons"
    PREFIX "/icons"
    BASE ${CMAKE_SOURCE_DIR}/resources/icons
    FILES ${MATUTE_ICON_FILES}
)

# Third-party license texts for the About dialog (:/licenses/...). The GPL
# text Qt's LGPL builds on is the repository's own LICENSE.
set(MATUTE_LICENSE_FILES
    apache-2.0.txt
    highway-bsd-3-clause.txt
    inter-ofl.txt
    jetbrains-mono-ofl.txt
    lgpl-3.0.txt
    libghostty-vt.txt
    qrcodegen-mit.txt
    simdutf-mit.txt
    symbols-nerd-font.txt
    tomlplusplus-mit.txt
    translate-c-mit.txt
    unicode-3.0.txt
    uucode.txt
    wuffs-mit.txt
)

list(TRANSFORM MATUTE_LICENSE_FILES PREPEND ${CMAKE_SOURCE_DIR}/resources/licenses/)
set_source_files_properties(${CMAKE_SOURCE_DIR}/LICENSE PROPERTIES QT_RESOURCE_ALIAS gpl-3.0.txt)

qt_add_resources(matute_client "matute_licenses"
    PREFIX "/licenses"
    BASE ${CMAKE_SOURCE_DIR}/resources/licenses
    FILES ${MATUTE_LICENSE_FILES} ${CMAKE_SOURCE_DIR}/LICENSE
)

# Bundled fonts (:/fonts/...), registered at startup by loadBundledFonts():
# the default terminal font, the UI font and the Nerd Font icon fallback.
# Keep in sync with src/client/fonts.cpp.
set(MATUTE_FONT_FILES
    Inter-Medium.ttf
    Inter-Regular.ttf
    Inter-SemiBold.ttf
    JetBrainsMono-Bold.ttf
    JetBrainsMono-BoldItalic.ttf
    JetBrainsMono-Italic.ttf
    JetBrainsMono-Regular.ttf
    SymbolsNerdFontMono-Regular.ttf
)

list(TRANSFORM MATUTE_FONT_FILES PREPEND ${CMAKE_SOURCE_DIR}/resources/fonts/)

qt_add_resources(matute_client "matute_fonts"
    PREFIX "/fonts"
    BASE ${CMAKE_SOURCE_DIR}/resources/fonts
    FILES ${MATUTE_FONT_FILES}
)

add_executable(matute main.cpp)
target_link_libraries(matute PRIVATE matute_client)
matute_target_defaults(matute)
install(TARGETS matute RUNTIME DESTINATION bin)

# Desktop integration: the .desktop file (named after the app id that
# main.cpp sets with setDesktopFileName) and the app icon in hicolor, as PNGs
# scaled at build time from the 1024 px resources/icons/app-icon.png.
add_executable(matute_render_icons render_icons.cpp)
target_link_libraries(matute_render_icons PRIVATE Qt6::Gui)
matute_target_defaults(matute_render_icons NO_SANITIZE)

set(MATUTE_APP_ICON ${CMAKE_SOURCE_DIR}/resources/icons/app-icon.png)
set(MATUTE_ICON_SIZES 16 24 32 48 64 128 256 512)
set(MATUTE_HICOLOR_DIR ${CMAKE_BINARY_DIR}/hicolor)
set(MATUTE_ICON_PNGS ${MATUTE_ICON_SIZES})
list(TRANSFORM MATUTE_ICON_PNGS REPLACE "(.+)" "${MATUTE_HICOLOR_DIR}/\\1x\\1/apps/com.merkoba.Matute.png")

add_custom_command(
    OUTPUT ${MATUTE_ICON_PNGS}
    COMMAND matute_render_icons ${MATUTE_APP_ICON} ${MATUTE_HICOLOR_DIR} ${MATUTE_ICON_SIZES}
    DEPENDS matute_render_icons ${MATUTE_APP_ICON}
    COMMENT "Rendering hicolor app icons"
)

add_custom_target(matute_hicolor_icons ALL DEPENDS ${MATUTE_ICON_PNGS})

# The window icon (:/app/app-icon.png) is the rendered 256 px PNG, so the
# binary doesn't carry the full 1024 px source.
set(MATUTE_WINDOW_ICON ${MATUTE_HICOLOR_DIR}/256x256/apps/com.merkoba.Matute.png)
set_source_files_properties(${MATUTE_WINDOW_ICON} PROPERTIES GENERATED TRUE QT_RESOURCE_ALIAS app-icon.png)

qt_add_resources(matute_client "matute_app_icon"
    PREFIX "/app"
    FILES ${MATUTE_WINDOW_ICON}
)

add_dependencies(matute_client matute_hicolor_icons)

install(FILES ${CMAKE_SOURCE_DIR}/dist/com.merkoba.Matute.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(DIRECTORY ${MATUTE_HICOLOR_DIR}/ DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor)
