// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "version.h"
#include "client/main_window.h"
#include "client/screenshots.h"
#include "client/theme.h"
#include "common/logging.h"
#include "config/config_file.h"

#include <QApplication>
// TEMP tooltip diagnostic (remove before commit)
#include <QDateTime>
#include <QFile>
#include <QTextStream>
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

// interface.scale from config.toml (1 if unset, the file has errors, or
// for --screenshots, which always render at 1).
double configuredScale(std::span<char*> args)
{
    for (const char* arg : args) {
        if (std::string_view(arg).starts_with("--screenshots")) {
            return 1.0;
        }
    }

    const auto text = matute::config::readConfigText(matute::config::configFilePath());

    if (!text) {
        return 1.0;
    }

    const matute::config::ParseResult result = matute::config::parseSettings(*text);
    return result.hasErrors() ? 1.0 : result.settings.interfaceScale;
}

} // namespace

int main(int argc, char* argv[])
{
    // interface.scale is Qt's own scale factor, read while QApplication is
    // constructed (times any QT_SCALE_FACTOR already set). It is put back
    // right after, so the daemon this GUI starts, and the shells in it,
    // don't inherit our zoom.
    const double scale = configuredScale(std::span(argv, static_cast<std::size_t>(argc)));
    const QByteArray inheritedScale = qgetenv("QT_SCALE_FACTOR");

    if (scale != 1.0) {
        bool ok = false;
        const double base = QString::fromLatin1(inheritedScale).toDouble(&ok);
        qputenv("QT_SCALE_FACTOR", QByteArray::number(ok && base > 0 ? base * scale : scale));
    }

    QApplication app(argc, argv);

    // TEMP tooltip diagnostic (remove before commit): logs the events that
    // make QToolTip hide, app-wide, to $MATUTE_DEBUG_TOOLTIPS.
    struct TipSpy : QObject {
        QFile file;
        bool eventFilter(QObject* o, QEvent* e) override
        {
            switch (e->type()) {
            case QEvent::Enter:
            case QEvent::Leave:
            case QEvent::FocusIn:
            case QEvent::FocusOut:
            case QEvent::WindowActivate:
            case QEvent::WindowDeactivate:
            case QEvent::ToolTip:
            case QEvent::Show:
            case QEvent::Hide:
            case QEvent::MouseButtonPress:
            case QEvent::Wheel:
            case QEvent::Close: {
                if ((e->type() == QEvent::Show || e->type() == QEvent::Hide) && !o->isWidgetType()) {
                    break;
                }

                if ((e->type() == QEvent::Show || e->type() == QEvent::Hide) && !(static_cast<QWidget*>(o)->windowType() & Qt::Window)) {
                    break;
                }

                QTextStream(&file) << QDateTime::currentDateTime().toString(QStringLiteral("hh:mm:ss.zzz")) << ' ' << e->type() << ' '
                                   << o->metaObject()->className() << ' ' << o->objectName() << '\n';
                file.flush();
                break;
            }
            default:
                break;
            }

            return false;
        }
    };

    TipSpy tipSpy;

    if (const QByteArray path = qgetenv("MATUTE_DEBUG_TOOLTIPS"); !path.isEmpty()) {
        tipSpy.file.setFileName(QString::fromLocal8Bit(path));
        if (!tipSpy.file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return 1;
        }

        app.installEventFilter(&tipSpy);
    }

    if (inheritedScale.isNull()) {
        qunsetenv("QT_SCALE_FACTOR");
    } else {
        qputenv("QT_SCALE_FACTOR", inheritedScale);
    }

    matute::client::theme::setInterfaceScale(scale);
    QApplication::setOrganizationName(QStringLiteral("Merkoba"));
    QApplication::setApplicationName(QStringLiteral("Matute"));
    QApplication::setApplicationVersion(QStringLiteral(MATUTE_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("com.merkoba.Matute"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/app/app-icon.png")));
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
