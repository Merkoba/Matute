// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QElapsedTimer>
#include <QOpenGLWidget>
#include <QString>

#include <array>
#include <memory>

class QOpenGLBuffer;
class QOpenGLFramebufferObject;
class QOpenGLShaderProgram;
class QOpenGLVertexArrayObject;
class QTimer;

namespace matute::client {

// The animated background behind the terminals (background.animation): one
// widget under TerminalArea's tab stack, so every tab and split shares the
// same running animation. Each preset is a fragment shader that renders the
// next frame into a small offscreen buffer (half the widget's resolution)
// from the previous one, which gives the feedback presets their trails; a
// second pass scales that buffer up to the widget with the brightness
// applied. Runs at kFps while the widget is visible and the window exposed
// (and focused, with background.pause-unfocused); otherwise the last frame
// stays and the timer only polls, slowly, for the window coming back. A
// resize scales the latest frame into the new buffers. A change of preset
// crossfades: the old preset's last frame stays under the new one, which
// also starts from it, for kFadeSeconds. With background.animation "random"
// the view picks the preset itself (from background.rotate-set) and changes
// it every background.rotate-minutes. The animation shown is
// theme::backgroundAnimation(): the active tab's own, else the setting. The
// terminals are translucent over it (theme::terminalBackgroundAlpha).
class BackgroundView : public QOpenGLWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(BackgroundView)

public:
    explicit BackgroundView(QWidget* parent = nullptr);
    ~BackgroundView() override;

    // Picks up theme::backgroundAnimation() and the other background.*
    // settings. quickFade: a change of preset fades fast (a tab switch).
    void applySettings(bool quickFade = false);

    // The preset being drawn: the animation in effect, or the one "random" picked.
    [[nodiscard]] const QString& preset() const { return m_preset; }

    // With "random", changes to another preset now (the rotation timer does this).
    void rotate();

    // Runs frames simulation steps of 1/kFps seconds at once, without the
    // timer (screenshots: the feedback presets need history to show trails).
    void advance(int frames);

Q_SIGNALS:
    // preset() changed.
    void presetChanged(const QString& preset);

protected:
    void initializeGL() override;
    void paintGL() override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    // Compiles the preset's programs (on the next paint, with the context current).
    bool buildPrograms();

    // Programs and buffers ready (built if stale); false when GL failed.
    bool ensureResources();

    // One simulation step into the other buffer, seconds (before speed) later.
    void step(double seconds);

    // The feedback buffers' size for the widget's current size (kBufferScale of its device pixels).
    [[nodiscard]] QSize bufferSize() const;

    // (Re)creates the two feedback buffers at bufferSize(), with seed (the
    // latest frame) scaled in when there is one (else black).
    void createBuffers(QOpenGLFramebufferObject* seed);

    // Draws name from the next paint on, fading over from the current
    // preset in fadeSeconds.
    void showPreset(const QString& name, double fadeSeconds);

    // Frees every GL object; the context must be current.
    void releaseGl();

    void drawQuad(QOpenGLShaderProgram& program);

    // Starts or stops the frame timer: running while the widget is visible.
    void updateRunning();

    // A timer tick: the next step, unless the window isn't exposed (or isn't
    // focused, with background.pause-unfocused).
    void tick();

    QTimer* m_timer;
    QElapsedTimer m_clock;

    // Animation time in seconds (scaled by speed, frozen while paused).
    double m_time = 0;

    // A timer tick asked for the next simulation step.
    bool m_stepPending = true;

    // background.animation as set: a preset's name or "random".
    QString m_animation;

    // The preset drawn.
    QString m_preset;

    // What "random" last picked (empty: nothing yet), and the time since
    // then (paused time and time on other tabs count too).
    QString m_randomPreset;
    QElapsedTimer m_rotateClock;

    // The previous preset's last frame while the new one fades in over it,
    // and how far the fade is (0 to 1).
    std::unique_ptr<QOpenGLFramebufferObject> m_fadeFrom;
    double m_fade = 1;
    double m_fadeSeconds = 1;

    double m_speed = 1;
    double m_brightness = 1;

    // background.hue in radians, and background.saturation.
    double m_hue = 0;
    double m_saturation = 1;
    bool m_programsStale = true;

    // GL failed (no context, shader errors): paint the plain background.
    bool m_failed = false;

    std::unique_ptr<QOpenGLShaderProgram> m_simulate;
    std::unique_ptr<QOpenGLShaderProgram> m_display;
    std::unique_ptr<QOpenGLBuffer> m_quad;
    std::unique_ptr<QOpenGLVertexArrayObject> m_vao;
    std::array<std::unique_ptr<QOpenGLFramebufferObject>, 2> m_buffers;

    // The buffer holding the latest frame.
    std::size_t m_current = 0;
};

} // namespace matute::client
