// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>

#include <functional>
#include <span>

class QWidget;

namespace matute::client {

class Overlay;

// A third-party component shipped with or linked into Matute, as listed in
// THIRD_PARTY.md (keep both in sync). Its license texts are compiled in
// under :/licenses/.
struct ThirdPartyComponent {
    QString name;
    QString version;
    QString license;

    // Resource paths of the full texts to show, in order.
    std::span<const char* const> texts;
};

std::span<const ThirdPartyComponent> thirdPartyComponents();

// The About card: app mark, name, version and build commit, copyright, the
// dual-license line and the third-party licenses, each with a "View" button
// that opens its full text (licenseViewer). Not shown yet; pass it to
// MainWindow::showOverlay.
Overlay* createAboutDialog(QWidget* window, const std::function<void(Overlay*)>& show);

// A card with a component's full license text (scrollable) and a Back
// button to the About card.
Overlay* createLicenseViewer(QWidget* window, const ThirdPartyComponent& component, const std::function<void(Overlay*)>& show);

// The text of a compiled-in license file (empty if missing).
QString licenseText(const char* resource);

} // namespace matute::client
