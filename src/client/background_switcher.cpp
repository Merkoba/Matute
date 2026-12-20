// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/background_switcher.h"

#include "client/controls.h"
#include "client/icons.h"
#include "client/popup_menu.h"
#include "client/theme.h"
#include "config/settings.h"

#include <QAbstractButton>
#include <QHBoxLayout>
#include <QLinearGradient>
#include <QPainter>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace matute::client {

namespace {

constexpr int kSwatchSize = 12;
constexpr int kSwitcherHeight = 48;

// Each preset's two signature colors, for its swatch.
struct Swatch {
    QLatin1StringView name;
    QRgb from;
    QRgb to;
};

constexpr std::array kSwatches = {
    Swatch{QLatin1StringView("plasma"), 0xFF5A2A96, 0xFF0E6E86},
    Swatch{QLatin1StringView("drift"), 0xFFE0A030, 0xFF3050E0},
    Swatch{QLatin1StringView("ink"), 0xFF1E5C7A, 0xFF7A2A6C},
    Swatch{QLatin1StringView("stars"), 0xFFD8E0FF, 0xFF283A70},
    Swatch{QLatin1StringView("kaleido"), 0xFFE05AD0, 0xFF30B0E0},
    Swatch{QLatin1StringView("horizon"), 0xFFFF5A8C, 0xFFFFBE4D},
    Swatch{QLatin1StringView("aurora"), 0xFF2CD98A, 0xFF7038C8},
    Swatch{QLatin1StringView("rain"), 0xFF8CC8D8, 0xFF1A5A70},
    Swatch{QLatin1StringView("mist"), 0xFFC06080, 0xFF1A2050},
    Swatch{QLatin1StringView("mandala"), 0xFFFFC030, 0xFF9030FF},
    Swatch{QLatin1StringView("acid"), 0xFF7CFF3C, 0xFFFF3090},
    Swatch{QLatin1StringView("waves"), 0xFF40A0B8, 0xFF0C2048},
    Swatch{QLatin1StringView("cells"), 0xFF58B8CC, 0xFF4C1C5C},
    Swatch{QLatin1StringView("hex"), 0xFF3C8CE0, 0xFF10203C},
    Swatch{QLatin1StringView("silk"), 0xFF6C7CFF, 0xFFD060C0},
    Swatch{QLatin1StringView("tunnel"), 0xFF40D0C0, 0xFFC040E0},
    Swatch{QLatin1StringView("lava"), 0xFFF29A33, 0xFF8A1A4C},
};

static_assert(kSwatches.size() == config::kBackgroundPresets.size(), "one swatch per background.animation preset");

constexpr QLatin1StringView kRandom("random");

// The animated presets (background.animation values except "off" and "random"), in order.
std::vector<QString> presets()
{
    std::vector<QString> out;

    for (const QLatin1StringView name : config::kBackgroundPresets) {
        out.emplace_back(name);
    }

    return out;
}

// A swatch color as the animation shows it: background.hue and
// background.saturation applied (close to what the shader does).
QColor tinted(QRgb rgb)
{
    const config::Settings& settings = theme::settings();
    const QColor color = theme::color(rgb).toHsv();

    // A grey has no hue (-1); it stays grey.
    if (color.hsvHue() < 0) {
        return color;
    }

    const int hue = (color.hsvHue() + static_cast<int>(std::lround(settings.backgroundHue))) % 360;
    return QColor::fromHsvF(static_cast<float>(hue) / 360.0F, static_cast<float>(std::clamp(color.hsvSaturationF() * settings.backgroundSaturation, 0.0, 1.0)), color.valueF());
}

// A small round swatch: the preset's gradient, or an empty ring for "off"
// (and for "random" before it has a preset).
void paintSwatch(QPainter& painter, const QRectF& rect, const QString& animation)
{
    const auto* swatch = std::ranges::find_if(kSwatches, [&](const Swatch& candidate) {
        return animation == candidate.name;
    });

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);

    if (swatch == kSwatches.end()) {
        painter.setPen(QPen(theme::color(theme::kTextMuted), 1.2));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(rect.adjusted(1, 1, -1, -1));
    } else {
        QLinearGradient gradient(rect.topLeft(), rect.bottomRight());
        gradient.setColorAt(0, tinted(swatch->from));
        gradient.setColorAt(1, tinted(swatch->to));
        painter.setPen(Qt::NoPen);
        painter.setBrush(gradient);
        painter.drawEllipse(rect);
    }

    painter.restore();
}

} // namespace

// The middle of the switcher: swatch + preset name, a flat button that
// fills on hover like the sidebar's other buttons.
class PresetButton : public QAbstractButton {
public:
    explicit PresetButton(BackgroundSwitcher* parent)
        : QAbstractButton(parent)
        , m_switcher(parent)
        , m_hover(new HoverFader(this))
    {
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);
        setToolTip(QStringLiteral("Background animation"));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight(theme::kActionRowHeight);
    }

    // Keeps the hover fill while the menu is open.
    void setMenuOpen(bool open)
    {
        m_menuOpen = open;
        update();
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QString animation = m_switcher->current();
        const bool off = !theme::backgroundAnimated();
        QColor fill = theme::color(theme::kBgHover);
        fill.setAlphaF(static_cast<float>(m_menuOpen ? 1.0 : m_hover->value()));

        if (isDown()) {
            fill = theme::color(theme::kBgActive);
        }

        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(rect(), theme::kRadiusButton, theme::kRadiusButton);

        // Swatch and name, centered together.
        const QFont font = theme::uiFont(theme::kUiTextPx, off ? QFont::Normal : QFont::Medium);
        const QString text = m_switcher->label();
        const qreal textWidth = QFontMetricsF(font).horizontalAdvance(text);
        const qreal gap = 8;
        const qreal left = std::max(4.0, (width() - (kSwatchSize + gap + textWidth)) / 2.0);
        paintSwatch(painter, QRectF(left, (height() - kSwatchSize) / 2.0, kSwatchSize, kSwatchSize), animation);
        painter.setFont(font);
        const QColor textColor = off ? theme::color(theme::kTextMuted) : theme::color(theme::kText);
        painter.setPen(mix(textColor, theme::color(theme::kText), m_hover->value()));
        const QRectF textRect(left + kSwatchSize + gap, 0, width() - (left + kSwatchSize + gap) - 4, height());
        painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, painter.fontMetrics().elidedText(text, Qt::ElideRight, static_cast<int>(textRect.width())));
    }

    void enterEvent(QEnterEvent* event) override
    {
        m_hover->setHovered(true);
        QAbstractButton::enterEvent(event);
    }

    void leaveEvent(QEvent* event) override
    {
        m_hover->setHovered(false);
        QAbstractButton::leaveEvent(event);
    }

private:
    BackgroundSwitcher* m_switcher;
    HoverFader* m_hover;
    bool m_menuOpen = false;
};

BackgroundSwitcher::BackgroundSwitcher(QWidget* parent)
    : QWidget(parent)
    , m_previous(new IconButton(Icon::ChevronLeft, this))
    , m_preset(new PresetButton(this))
    , m_next(new IconButton(Icon::ChevronRight, this))
    , m_menu(new PopupMenu(this))
    , m_tips(new TipAbove(this))
{
    setFixedHeight(kSwitcherHeight);
    m_previous->setAction(QStringLiteral("Previous Background"));
    m_next->setAction(QStringLiteral("Next Background"));
    m_previous->setFocusPolicy(Qt::NoFocus);
    m_next->setFocusPolicy(Qt::NoFocus);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(theme::kSidebarPadding - 2, 1, theme::kSidebarPadding - 2, 0);
    layout->setSpacing(2);
    layout->addWidget(m_previous);
    layout->addWidget(m_preset, 1);
    layout->addWidget(m_next);

    // At the bottom of the window, tooltips go above the buttons.
    m_tips->watch(m_previous);
    m_tips->watch(m_preset);
    m_tips->watch(m_next);

    connect(m_previous, &QAbstractButton::clicked, this, [this] {
        step(-1);
    });

    connect(m_next, &QAbstractButton::clicked, this, [this] {
        step(1);
    });

    connect(m_preset, &QAbstractButton::clicked, this, [this] {
        openMenu();
    });

    connect(m_menu, &PopupMenu::closed, this, [this] {
        m_preset->setMenuOpen(false);
    });
}

BackgroundSwitcher::~BackgroundSwitcher() = default;

QWidget* BackgroundSwitcher::previousButton() const
{
    return m_previous;
}

QString BackgroundSwitcher::title(const QString& animation)
{
    if (animation.isEmpty()) {
        return {};
    }

    return animation.left(1).toUpper() + animation.mid(1);
}

QString BackgroundSwitcher::current() const
{
    const QString& animation = theme::backgroundAnimation();
    return animation == kRandom && !m_shownPreset.isEmpty() ? m_shownPreset : animation;
}

QString BackgroundSwitcher::label() const
{
    const QString& animation = theme::backgroundAnimation();
    const QString preset = current();

    // The active tab's own background, not the setting the arrows change.
    if (!theme::tabBackground().isEmpty()) {
        return QStringLiteral("Tab · %1").arg(title(preset));
    }

    return preset == animation ? title(animation) : QStringLiteral("%1 · %2").arg(title(animation), title(preset));
}

void BackgroundSwitcher::setShownPreset(const QString& preset)
{
    m_shownPreset = preset;
    m_preset->update();
}

void BackgroundSwitcher::refresh()
{
    m_preset->update();
}

void BackgroundSwitcher::step(int steps)
{
    const std::vector<QString> names = presets();

    if (names.empty()) {
        return;
    }

    const auto count = static_cast<std::ptrdiff_t>(names.size());
    // The setting is what changes, also on a tab that shows its own.
    const QString& setting = theme::settings().backgroundAnimation;
    const auto shown = std::ranges::find(names, theme::tabBackground().isEmpty() ? current() : setting);
    std::ptrdiff_t index = 0;

    // From "off", the first step lands on the first (or the last) preset;
    // from "random", beside the preset it is showing.
    if (shown == names.end()) {
        index = steps > 0 ? 0 : count - 1;
    } else {
        index = ((std::distance(names.begin(), shown) + steps) % count + count) % count;
    }

    Q_EMIT animationRequested(names.at(static_cast<std::size_t>(index)));
}

void BackgroundSwitcher::openMenu(bool animate)
{
    const QString current = theme::settings().backgroundAnimation;
    std::vector<MenuItem> items;
    int currentIndex = -1;

    const auto add = [&](const QString& name) {
        if (name == current) {
            currentIndex = static_cast<int>(items.size());
        }

        items.push_back(MenuItem{
            .label = title(name),
            .shortcut = name == current ? QStringLiteral("✓") : QString(),
            .run =
                [this, name] {
                    Q_EMIT animationRequested(name);
                },
        });
    };

    add(QStringLiteral("off"));
    add(kRandom);
    items.push_back(MenuItem::line());

    for (const QString& name : presets()) {
        add(name);
    }

    m_menu->setItems(std::move(items));

    // Upward from the button, left-aligned with it: the switcher sits at the
    // bottom of the window.
    const QPoint topLeft = m_preset->mapToGlobal(QPoint(0, -m_menu->cardSize().height() - 4));
    m_preset->setMenuOpen(true);
    m_menu->popup(topLeft, animate);

    if (currentIndex >= 0) {
        m_menu->setCurrentItem(currentIndex);
    }
}

void BackgroundSwitcher::paintEvent(QPaintEvent* /*event*/)
{
    // The sidebar's background (also when grabbed on its own), with a
    // hairline over the switcher separating it from the tab list.
    QPainter painter(this);
    painter.fillRect(rect(), theme::color(theme::kBgSidebar));
    painter.fillRect(QRect(0, 0, width(), 1), theme::color(theme::kBorder));
}

} // namespace matute::client
