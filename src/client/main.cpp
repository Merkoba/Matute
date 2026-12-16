// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "version.h"
#include "client/controls.h"
#include "client/main_window.h"
#include "client/screenshots.h"
#include "client/theme.h"
#include "common/logging.h"
#include "config/config_file.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QSettings>

#include <span>
#include <string_view>

namespace {

// Client preferences live in QSettings (~/.config/Merkoba/Matute.conf).
// MATUTE_CONFIG_DIR moves them, so development runs (run.sh) never touch the
// installed app's settings.
void configureSettings()
{
    const QString dir = qEnvironmentVariable("MATUTE_CONFIG_DIR");

    if (!dir.isEmpty()) {
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir);
    }
}

// The settings that must be known before the first widget exists.
struct StartupSettings {
    double scale = 1.0;
    QString theme = QStringLiteral("dark");
};

// interface.scale and interface.theme from config.toml (the defaults if
// unset, the file has errors, or for --screenshots, which pick their own).
StartupSettings startupSettings(std::span<char*> args)
{
    for (const char* arg : args) {
        if (std::string_view(arg).starts_with("--screenshots")) {
            return {};
        }
    }

    const auto text = matute::config::readConfigText(matute::config::configFilePath());

    if (!text) {
        return {};
    }

    const matute::config::ParseResult result = matute::config::parseSettings(*text);

    if (result.hasErrors()) {
        return {};
    }

    return {.scale = result.settings.interfaceScale, .theme = result.settings.interfaceTheme};
}

} // namespace

int main(int argc, char* argv[])
{
    // interface.scale is Qt's own scale factor, read while QApplication is
    // constructed (times any QT_SCALE_FACTOR already set). It is put back
    // right after, so the daemon this GUI starts, and the shells in it,
    // don't inherit our zoom.
    const StartupSettings startup = startupSettings(std::span(argv, static_cast<std::size_t>(argc)));
    const double scale = startup.scale;
    const QByteArray inheritedScale = qgetenv("QT_SCALE_FACTOR");

    if (scale != 1.0) {
        bool ok = false;
        const double base = QString::fromLatin1(inheritedScale).toDouble(&ok);
        qputenv("QT_SCALE_FACTOR", QByteArray::number(ok && base > 0 ? base * scale : scale));
    }

    QApplication app(argc, argv);

    if (inheritedScale.isNull()) {
        qunsetenv("QT_SCALE_FACTOR");
    } else {
        qputenv("QT_SCALE_FACTOR", inheritedScale);
    }

    matute::client::theme::setInterfaceScale(scale);

    // Before any widget: "auto" asks the platform, which needs the application.
    matute::client::theme::setInterfaceTheme(matute::client::theme::resolveInterfaceTheme(startup.theme));
    QApplication::setOrganizationName(QStringLiteral("Merkoba"));
    QApplication::setApplicationName(QStringLiteral("Matute"));
    QApplication::setApplicationVersion(QStringLiteral(MATUTE_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("com.merkoba.Matute"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/app/app-icon.png")));
    app.setStyleSheet(matute::client::theme::applicationStyleSheet());

    // Keeps tooltips from landing under the pointer and hiding at once.
    matute::client::TipGuard tipGuard;
    app.installEventFilter(&tipGuard);

    matute::installLogging();
    configureSettings();

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Matute: a terminal environment for working with coding agents"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption screenshots(QStringLiteral("screenshots"), QStringLiteral("Render the UI screenshots into <dir> and exit."), QStringLiteral("dir"));
    parser.addOption(screenshots);
    parser.process(app);

    if (parser.isSet(screenshots)) {
        return matute::client::renderScreenshots(parser.value(screenshots));
    }

    matute::client::MainWindow window;
    window.show();
    window.start();
    return QApplication::exec();
}
