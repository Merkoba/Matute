// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "build_info.h"
#include "client/main_window.h"
#include "client/screenshots.h"
#include "client/theme.h"
#include "common/logging.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QSettings>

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

} // namespace

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("Merkoba"));
    QApplication::setApplicationName(QStringLiteral("Matute"));
    QApplication::setApplicationVersion(QStringLiteral(MATUTE_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("com.merkoba.Matute"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/icons/app-mark.svg")));
    app.setStyleSheet(matute::client::theme::applicationStyleSheet());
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
