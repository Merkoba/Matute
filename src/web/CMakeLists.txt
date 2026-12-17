# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

# Everything except main(), so tests can link the bridge code.
add_library(matute_web STATIC
    assets.cpp
    assets.h
    http_request.cpp
    http_request.h
    web_server.cpp
    web_server.h
    web_session.cpp
    web_session.h
)

# matute_config: the tab icon settings and symbols the page gets in web.ready.
target_link_libraries(matute_web PUBLIC matute_protocol matute_config Qt6::Core Qt6::Network Qt6::WebSockets)
matute_target_defaults(matute_web)

# The web client (:/web/...): one page, one stylesheet, one script, no build step.
set(MATUTE_WEB_FILES
    app.css
    app.js
    icon.svg
    index.html
)

list(TRANSFORM MATUTE_WEB_FILES PREPEND ${CMAKE_SOURCE_DIR}/resources/web/)

qt_add_resources(matute_web "matute_web_files"
    PREFIX "/web"
    BASE ${CMAKE_SOURCE_DIR}/resources/web
    FILES ${MATUTE_WEB_FILES}
)

# The GUI's bundled fonts, served to the page (:/web-fonts/...). Keep in sync
# with assets.cpp.
set(MATUTE_WEB_FONT_FILES
    Inter-Medium.ttf
    Inter-Regular.ttf
    Inter-SemiBold.ttf
    JetBrainsMono-Bold.ttf
    JetBrainsMono-BoldItalic.ttf
    JetBrainsMono-Italic.ttf
    JetBrainsMono-Regular.ttf
    SymbolsNerdFontMono-Regular.ttf
)

list(TRANSFORM MATUTE_WEB_FONT_FILES PREPEND ${CMAKE_SOURCE_DIR}/resources/fonts/)

qt_add_resources(matute_web "matute_web_fonts"
    PREFIX "/web-fonts"
    BASE ${CMAKE_SOURCE_DIR}/resources/fonts
    FILES ${MATUTE_WEB_FONT_FILES}
)

add_executable(matute-web main.cpp)
target_link_libraries(matute-web PRIVATE matute_web)
matute_target_defaults(matute-web)
install(TARGETS matute-web RUNTIME DESTINATION bin)
