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
// resize scales the latest frame into the new buffers. The terminals are
// translucent over it (theme::terminalBackgroundAlpha).
class BackgroundView : public QOpenGLWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(BackgroundView)

public:
    explicit BackgroundView(QWidget* parent = nullptr);
    ~BackgroundView() override;

    // Picks up background.animation, .speed and .brightness from theme::settings().
    void applySettings();

    // Runs frames simulation steps of 1/kFps seconds at once, without the
    // timer (screenshots: the feedback presets need history to show trails).
    void advance(int frames);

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

    // (Re)creates the two feedback buffers at bufferSize(), with the latest
    // frame scaled in when there was one (else black).
    void createBuffers();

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

    QString m_preset;
    double m_speed = 1;
    double m_brightness = 1;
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
