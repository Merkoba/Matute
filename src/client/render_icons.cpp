// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// Build tool (not installed): scales the app icon PNG down to the hicolor
// sizes, so launchers and compositors get a sharp icon at every size.
//   matute_render_icons <app-icon.png> <output dir> <size>...
// writes <output dir>/<size>x<size>/apps/com.merkoba.Matute.png.

#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QTextStream>

int main(int argc, char* argv[])
{
    // No display at build time (also inside the Nix sandbox).
    qputenv("QT_QPA_PLATFORM", "offscreen");
    const QGuiApplication app(argc, argv);
    const QStringList args = QGuiApplication::arguments();
    QTextStream err(stderr);

    if (args.size() < 4) {
        err << "usage: matute_render_icons <png> <outdir> <size>...\n";
        return 2;
    }

    const QImage source(args.at(1));

    if (source.isNull()) {
        err << "cannot read " << args.at(1) << '\n';
        return 1;
    }

    for (const QString& sizeText : args.sliced(3)) {
        bool ok = false;
        const int size = sizeText.toInt(&ok);

        if (!ok || size <= 0 || size > 4096) {
            err << "bad size " << sizeText << '\n';
            return 2;
        }

        const QString dir = QStringLiteral("%1/%2x%2/apps").arg(args.at(2)).arg(size);

        // Smooth scaling area-averages on downscale, so small sizes stay clean.
        const QImage image = source.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);

        if (!QDir().mkpath(dir) || !image.save(dir + QStringLiteral("/com.merkoba.Matute.png"))) {
            err << "cannot write into " << dir << '\n';
            return 1;
        }
    }

    return 0;
}
