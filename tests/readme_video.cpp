// The video of the README: the real interface, driven scene by scene and framed like a motion-design piece.
// A camera moves and zooms over the window, captions come and go, a pointer clicks, keys are pressed, and a
// band sweeps from one chapter to the next. Each frame goes to FFmpeg as it is drawn. Run by hand:
//   clipsapp_readme_video --output <folder> --work <folder> [--fps 60] [--stills 1.5,12,40]
// It writes clipsapp-demo-master.mp4 (60 images per second, near lossless) and clipsapp-demo.mp4 (30 images per
// second, under the 10 Mo GitHub accepts for a video in a README).
#include "ui/main_window.h"
#include "ui/clip_editor.h"
#include "ui/clip_list.h"
#include "ui/clip_timeline.h"
#include "ui/library_page.h"
#include "ui/replay_strip.h"
#include "ui/settings_page.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "core/config_store.h"
#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLayout>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
using namespace clipsapp;
namespace {
constexpr int W = 1920, H = 1080;
constexpr int windowWidth = 1600, windowHeight = 900;
constexpr double pi = 3.14159265358979323846;

void wait(int ms) { QElapsedTimer timer; timer.start(); while (timer.elapsed() < ms) { QApplication::processEvents(QEventLoop::AllEvents, 20); QThread::msleep(4); } }
bool waitFor(const std::function<bool()>& ready, int ms) { QElapsedTimer timer; timer.start(); while (timer.elapsed() < ms) { if (ready()) return true; wait(30); } return ready(); }

// Easing: 0 to 1, in to out.
using Ease = double (*)(double);
double linear(double p) { return p; }
double inOut(double p) { return p < 0.5 ? 4 * p * p * p : 1 - std::pow(-2 * p + 2, 3) / 2; }
double outCubic(double p) { return 1 - std::pow(1 - p, 3); }
double inCubic(double p) { return p * p * p; }
double outExpo(double p) { return p >= 1 ? 1 : 1 - std::pow(2, -10 * p); }
double outBack(double p) { const double c1 = 1.70158, c3 = c1 + 1; return 1 + c3 * std::pow(p - 1, 3) + c1 * std::pow(p - 1, 2); }
// Fast, slow through the middle, fast again: what crosses the screen lingers where it is read.
double lingering(double p) { return 0.5 + 4 * std::pow(p - 0.5, 3); }
double phase(double t, double start, double length) { return length <= 0 ? (t >= start ? 1.0 : 0.0) : std::clamp((t - start) / length, 0.0, 1.0); }

double mixed(double a, double b, double p) { return a + (b - a) * p; }
QPointF mixed(const QPointF& a, const QPointF& b, double p) { return a + (b - a) * p; }
QRectF mixed(const QRectF& a, const QRectF& b, double p) { return {mixed(a.topLeft(), b.topLeft(), p), QSizeF(mixed(a.width(), b.width(), p), mixed(a.height(), b.height(), p))}; }
QColor mixed(const QColor& a, const QColor& b, double p) { return tk::mix(a, b, p); }

// A value through time: each change starts from where the value is when it starts.
template <typename T> class Track {
public:
    explicit Track(T value = {}) : m_initial(value) {}
    void to(double start, double length, T value, Ease ease = inOut) { m_parts.append({start, start + length, at(start), value, ease}); }
    void set(double start, T value) { to(start, 0, value, linear); }
    T at(double t) const {
        T value = m_initial;
        for (const auto& part : m_parts) { if (t < part.start) break; value = mixed(part.from, part.to, part.ease(phase(t, part.start, part.end - part.start))); }
        return value;
    }
private:
    struct Part { double start, end; T from, to; Ease ease; };
    T m_initial; QList<Part> m_parts;
};

QFont face(double pixels, int weight, bool display = false) {
    QFont result; result.setFamilies({display ? QStringLiteral("Segoe UI Variable Display") : QStringLiteral("Segoe UI Variable Text"), QStringLiteral("Segoe UI")});
    result.setPixelSize(qRound(pixels)); result.setWeight(QFont::Weight(weight)); return result;
}
QColor faded(QColor color, double alpha) { color.setAlphaF(std::clamp(color.alphaF() * alpha, 0.0, 1.0)); return color; }
// A soft shadow under a rounded shape, made of a few widening outlines.
void softShadow(QPainter& painter, const QRectF& box, double radius, double depth, double alpha) {
    painter.save(); painter.setPen(Qt::NoPen);
    for (int step = 8; step >= 1; --step) {
        const double grow = depth * step / 8.0; painter.setBrush(QColor(0, 0, 0, qRound(alpha * 255 / 8.0 * (1.0 - step / 9.0))));
        painter.drawRoundedRect(box.adjusted(-grow, -grow * 0.6, grow, grow * 1.4), radius + grow, radius + grow);
    }
    painter.restore();
}

class Film {
public:
    struct Layer { double start, end; std::function<void(QPainter&, double)> paint; bool under = false; };
    // Where the subject of a shot is framed: above the band of the captions.
    static constexpr QRectF stage{40, 72, 1840, 788};
    static constexpr double homeZoom = 0.86, maxZoom = 1.75;
    Film(QWidget& window, int fps) : m_window(window), m_fps(fps) {
        // The shadow of the window, blurred once: drawn small, then enlarged smoothly.
        QImage small(windowWidth / 8 + 40, windowHeight / 8 + 40, QImage::Format_ARGB32_Premultiplied); small.fill(Qt::transparent);
        { QPainter painter(&small); painter.setRenderHint(QPainter::Antialiasing); painter.setPen(Qt::NoPen); painter.setBrush(QColor(0, 0, 0, 150)); painter.drawRoundedRect(QRectF(20, 22, windowWidth / 8.0, windowHeight / 8.0), 3, 3); }
        for (int pass = 0; pass < 3; ++pass) small = small.scaled(small.size() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).scaled(small.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        m_shadow = small.scaled(small.size() * 8, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        zoom = Track<double>(homeZoom); focus = Track<QPointF>(homeFocus());
    }
    void encodeTo(QProcess* encoder) { m_encoder = encoder; }
    void keepStills(const QList<double>& times, const QDir& folder) { m_stills = times; m_stillsFolder = folder; }
    double now() const { return m_frame / double(m_fps); }
    int frames() const { return m_frame; }

    // The camera: the point of the window at the middle of the image, and how many pixels of the image a pixel of the window takes.
    Track<QPointF> focus; Track<double> zoom;
    Track<QPointF> shift{QPointF()}; Track<double> windowAlpha{1.0};
    Track<QPointF> pointer{QPointF(windowWidth * 0.62, windowHeight * 0.55)}; Track<double> pointerAlpha{0.0};
    Track<QRectF> spot{QRectF()}; Track<double> spotAlpha{0.0};
    Track<QColor> ground{tk::window}, glow{tk::accent}, glowEnd{tk::accentEnd};
    Track<double> chapter{0.0};
    QList<Layer> layers;
    // Called before the window is drawn: what the window shows that its own timers would change back.
    std::function<void()> beforeDrawing;

    QRectF rectOf(QWidget* widget) const { return {QPointF(widget->mapTo(&m_window, QPoint(0, 0))), QSizeF(widget->size())}; }
    QPointF centerOf(QWidget* widget) const { return rectOf(widget).center(); }
    QTransform cardTransform(double t) const {
        const double scale = zoom.at(t); QPointF middle = QPointF(W / 2.0, H / 2.0) + shift.at(t) - focus.at(t) * scale;
        // A camera at rest stands on whole pixels: the window is drawn pixel for pixel.
        const double before = std::max(0.0, t - 1.0 / m_fps);
        if (std::abs(zoom.at(before) - scale) < 1e-9 && focus.at(before) == focus.at(t) && shift.at(before) == shift.at(t)) middle = QPointF(std::round(middle.x()), std::round(middle.y()));
        return QTransform(scale, 0, 0, scale, middle.x(), middle.y());
    }
    QPointF toImage(const QPointF& point, double t) const { return cardTransform(t).map(point); }

    // Frames from now on, for "seconds"; "step" changes the window at each of them.
    void play(double seconds, const std::function<void(double)>& step = {}) {
        const int last = qRound((now() + seconds) * m_fps);
        while (m_frame < last) {
            const double t = now();
            if (step) { step(t); dirty(); }
            write(compose(t)); ++m_frame;
        }
    }
    void dirty() { m_shots.clear(); }
    // A change in the window, shown by a short cross-fade from what it was.
    void change(const std::function<void()>& action, double fade = 0.28, int settleMs = 350) {
        m_before = shot(zoom.at(now()));
        action(); wait(settleMs); dirty();
        m_fade = Track<double>(1.0); m_fade.set(now(), 0.0); m_fade.to(now(), fade, 1.0, inOut);
    }
    // A change hidden by what covers the image: no fade.
    void cut(const std::function<void()>& action, int settleMs = 400) { action(); wait(settleMs); dirty(); m_fade = Track<double>(1.0); m_before = QImage(); }

    // Camera moves: a part of the window framed in the stage, or the whole window.
    QPointF focusFor(const QRectF& region, double scale) const { return region.center() - (stage.center() - QPointF(W / 2.0, H / 2.0)) / scale; }
    QPointF homeFocus() const { return focusFor(QRectF(0, 0, windowWidth, windowHeight), homeZoom); }
    // "top": the region stands at the top of the stage, what is under it filling the rest.
    void look(const QRectF& region, double length, double fill = 0.94, bool top = false, Ease ease = inOut) {
        const double scale = std::min({stage.width() * fill / region.width(), stage.height() * fill / region.height(), maxZoom});
        QRectF framed = region; if (top) framed.setHeight(std::max(region.height(), stage.height() * fill / scale));
        zoom.to(now(), length, scale, ease); focus.to(now(), length, focusFor(framed, scale), ease);
    }
    void home(double length, Ease ease = inOut) { zoom.to(now(), length, homeZoom, ease); focus.to(now(), length, homeFocus(), ease); }
    void homeNow() { zoom.set(now(), homeZoom); focus.set(now(), homeFocus()); }
    // The pointer: shown, moved to a widget, clicked.
    void showPointer(double length = 0.3) { pointerAlpha.to(now(), length, 1.0, outCubic); }
    void hidePointer(double length = 0.3) { pointerAlpha.to(now(), length, 0.0, inCubic); }
    void moveTo(const QPointF& at, double length) { pointer.to(now(), length, at, inOut); }
    void moveTo(QWidget* widget, double length) { if (widget) moveTo(centerOf(widget), length); }
    void press() { m_clicks.append({now(), pointer.at(now())}); }
    // A spotlight on a part of the window.
    void light(const QRectF& region, double length = 0.45) {
        if (spotAlpha.at(now()) < 0.05) spot.set(now(), region); else spot.to(now(), length, region, inOut);
        spotAlpha.to(now(), length, 1.0, outCubic);
    }
    void unlight(double length = 0.4) { spotAlpha.to(now(), length, 0.0, inOut); }
    // The colors of the ground follow those of the window when its theme changes.
    void followTheme(double length) {
        ground.to(now(), length, tk::window, inOut); glow.to(now(), length, tk::accent, inOut); glowEnd.to(now(), length, tk::accentEnd, inOut);
    }

    // Overlays.
    void caption(const QString& eyebrow, const QString& title, const QString& text, double length);
    void keys(const QStringList& names, double length, double pressAfter);
    double wipe(const QString& number, const QString& title, double length = 1.5);

private:
    // The window drawn at the scale it is shown at: its text is set for that size, never enlarged nor reduced.
    const QImage& shot(double scale) {
        const int key = qRound(scale * 400);
        for (const auto& [kept, image] : std::as_const(m_shots)) if (kept == key) return image;
        if (beforeDrawing) beforeDrawing();
        QApplication::processEvents();
        const double exact = key / 400.0;
        QImage image(qCeil(windowWidth * exact), qCeil(windowHeight * exact), QImage::Format_ARGB32_Premultiplied); image.setDevicePixelRatio(exact); image.fill(tk::window);
        m_window.render(&image); image.setDevicePixelRatio(1);
        if (m_shots.size() > 3) m_shots.removeFirst();
        m_shots.append({key, image}); return m_shots.last().second;
    }
    void paintGround(QPainter& painter, double t) {
        const QColor base = ground.at(t), light = glow.at(t), lightEnd = glowEnd.at(t);
        painter.fillRect(QRectF(0, 0, W, H), base);
        const auto blob = [&](QPointF center, double radius, const QColor& color, double alpha) {
            QRadialGradient gradient(center, radius); gradient.setColorAt(0, faded(color, alpha)); gradient.setColorAt(0.55, faded(color, alpha * 0.35)); gradient.setColorAt(1, faded(color, 0));
            painter.fillRect(QRectF(0, 0, W, H), gradient);
        };
        blob(QPointF(W * (0.18 + 0.04 * std::sin(t * 0.31)), H * (0.05 + 0.05 * std::cos(t * 0.23))), W * 0.62, light, 0.20);
        blob(QPointF(W * (0.88 + 0.03 * std::cos(t * 0.27)), H * (0.98 + 0.04 * std::sin(t * 0.19))), W * 0.55, lightEnd, 0.16);
        QRadialGradient vignette(QPointF(W / 2.0, H / 2.0), W * 0.75); vignette.setColorAt(0.6, QColor(0, 0, 0, 0)); vignette.setColorAt(1, QColor(0, 0, 0, 90));
        painter.fillRect(QRectF(0, 0, W, H), vignette);
    }
    void paintWindow(QPainter& painter, double t) {
        const double alpha = windowAlpha.at(t); if (alpha <= 0.002) return;
        const double scale = zoom.at(t);
        painter.save(); painter.setOpacity(alpha); painter.setTransform(cardTransform(t));
        // The shadow was drawn 20 px in from its edges, 2 px lower, at an eighth of the size.
        painter.drawImage(QRectF(-160, -160, m_shadow.width(), m_shadow.height()), m_shadow);
        QPainterPath shape; shape.addRoundedRect(QRectF(0, 0, windowWidth, windowHeight), 12, 12);
        painter.setClipPath(shape);
        const QRectF target(0, 0, windowWidth, windowHeight);
        const double fade = m_fade.at(t); const bool fading = fade < 1 && !m_before.isNull();
        if (fading) painter.drawImage(target, m_before);
        const auto& image = shot(scale);
        if (fading) painter.setOpacity(alpha * fade);
        painter.drawImage(target, image); painter.setOpacity(alpha);
        // The spotlight dims the rest of the window around what is shown.
        if (const double lit = spotAlpha.at(t); lit > 0.002) {
            const QRectF region = spot.at(t); QPainterPath hole; hole.addRect(target); QPainterPath inside; inside.addRoundedRect(region.adjusted(-6, -6, 6, 6), 10, 10);
            painter.fillPath(hole.subtracted(inside), QColor(0, 0, 0, qRound(110 * lit)));
            painter.setClipping(false); painter.setPen(QPen(faded(tk::accent, 0.9 * lit), 2.0 / scale)); painter.setBrush(Qt::NoBrush); painter.drawPath(inside);
        }
        painter.setClipping(false); painter.setPen(QPen(faded(tk::lineStrong, 0.9), 1.0 / scale)); painter.setBrush(Qt::NoBrush); painter.drawPath(shape);
        painter.restore();
    }
    void paintPointer(QPainter& painter, double t) {
        for (const auto& [at, where] : std::as_const(m_clicks)) {
            const double p = phase(t, at, 0.6); if (t < at || p >= 1) continue;
            const QPointF center = toImage(where, t); const double radius = 10 + 34 * outCubic(p);
            painter.setPen(QPen(faded(tk::accent, 0.85 * (1 - p)), 3)); painter.setBrush(faded(tk::accent, 0.22 * (1 - p))); painter.drawEllipse(center, radius, radius);
        }
        const double alpha = pointerAlpha.at(t); if (alpha <= 0.002) return;
        double pressed = 1.0; for (const auto& click : std::as_const(m_clicks)) if (t >= click.first && t < click.first + 0.22) pressed = 1 - 0.16 * std::sin(pi * (t - click.first) / 0.22);
        const QPointF tip = toImage(pointer.at(t), t); const double size = 1.55 * pressed;
        QPainterPath arrow; arrow.moveTo(0, 0); arrow.lineTo(0, 17.5); arrow.lineTo(4.4, 13.4); arrow.lineTo(7.4, 20.2); arrow.lineTo(10.2, 19.0); arrow.lineTo(7.3, 12.4); arrow.lineTo(13.0, 12.4); arrow.closeSubpath();
        painter.save(); painter.setOpacity(alpha); painter.translate(tip); painter.scale(size, size);
        painter.setPen(Qt::NoPen); for (int step = 1; step <= 3; ++step) { painter.setBrush(QColor(0, 0, 0, 40)); painter.drawPath(arrow.translated(0.8 * step, 1.2 * step)); }
        painter.setPen(QPen(QColor(18, 20, 24), 1.3)); painter.setBrush(Qt::white); painter.drawPath(arrow); painter.restore();
    }
    void paintChapters(QPainter& painter, double t) {
        const double current = chapter.at(t); if (current < 0.5) return;
        const double alpha = std::clamp(current, 0.0, 1.0) * windowAlpha.at(t);
        painter.save(); painter.setOpacity(alpha);
        // Top left, the name; top right, where the film is among its six chapters.
        paintLogo(painter, QRectF(48, 22, 30, 30));
        painter.setFont(face(22, QFont::Bold, true)); painter.setPen(tk::text); painter.drawText(QPointF(90, 46), QStringLiteral("Clipsapp"));
        double x = W - 48;
        for (int index = 6; index >= 1; --index) {
            const double on = std::clamp(1 - std::abs(current - index), 0.0, 1.0); const double width = 8 + 22 * on;
            x -= width; painter.setPen(Qt::NoPen); painter.setBrush(mixed(faded(tk::text3, 0.55), tk::accent, on)); painter.drawRoundedRect(QRectF(x, 33, width, 8), 4, 4); x -= 8;
        }
        painter.restore();
    }
    QImage compose(double t) {
        QImage image(W, H, QImage::Format_RGB32); QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing); painter.setRenderHint(QPainter::SmoothPixmapTransform); painter.setRenderHint(QPainter::TextAntialiasing);
        paintGround(painter, t);
        for (const auto& layer : std::as_const(layers)) if (layer.under && t >= layer.start && t < layer.end) { painter.save(); layer.paint(painter, t); painter.restore(); }
        paintWindow(painter, t);
        // Zoomed in, the top and the bottom of the image darken a little, under the name and under the captions.
        if (const double deep = std::clamp((zoom.at(t) - homeZoom) * 3, 0.0, 1.0); deep > 0) {
            QLinearGradient top(0, 0, 0, 120); top.setColorAt(0, QColor(0, 0, 0, qRound(130 * deep))); top.setColorAt(1, QColor(0, 0, 0, 0)); painter.fillRect(QRectF(0, 0, W, 120), top);
            QLinearGradient bottom(0, H - 260, 0, H); bottom.setColorAt(0, QColor(0, 0, 0, 0)); bottom.setColorAt(1, QColor(0, 0, 0, qRound(150 * deep))); painter.fillRect(QRectF(0, H - 260, W, 260), bottom);
        }
        paintChapters(painter, t);
        paintPointer(painter, t);
        for (const auto& layer : std::as_const(layers)) if (!layer.under && t >= layer.start && t < layer.end) { painter.save(); layer.paint(painter, t); painter.restore(); }
        painter.end(); return image;
    }
    void write(const QImage& image) {
        for (const double still : std::as_const(m_stills)) if (qRound(still * m_fps) == m_frame) image.save(m_stillsFolder.filePath(QStringLiteral("still-%1.png").arg(still, 6, 'f', 2, QLatin1Char('0'))));
        if (!m_encoder) return;
        m_encoder->write(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes());
        while (m_encoder->bytesToWrite() > 0) if (!m_encoder->waitForBytesWritten(30000)) break;
    }

    QWidget& m_window; int m_fps; int m_frame = 0; QProcess* m_encoder = nullptr;
    QList<double> m_stills; QDir m_stillsFolder;
    QList<QPair<int, QImage>> m_shots; QImage m_before; Track<double> m_fade{1.0};
    QImage m_shadow; QList<QPair<double, QPointF>> m_clicks;
    // The caption shown last: when the next one comes, it leaves first.
    std::shared_ptr<double> m_captionEnd;
};

// A caption at the bottom left: a small line in the accent, a title, a sentence.
void Film::caption(const QString& eyebrow, const QString& title, const QString& text, double length) {
    double start = now();
    if (m_captionEnd && *m_captionEnd > start) { *m_captionEnd = start + 0.35; start += 0.3; }
    auto end = std::make_shared<double>(start + length); m_captionEnd = end;
    layers.append({start, 1e9, [=](QPainter& painter, double t) {
        if (t >= *end) return;
        const double enter = outCubic(phase(t, start, 0.6)), leave = inCubic(phase(t, *end - 0.35, 0.35)); const double alpha = enter * (1 - leave);
        if (alpha <= 0.002) return;
        auto small = face(19, QFont::Bold); small.setLetterSpacing(QFont::AbsoluteSpacing, 2.4); const auto big = face(44, QFont::Bold, true), body = face(24, QFont::Normal);
        const QFontMetricsF smallMetrics(small), bigMetrics(big), bodyMetrics(body);
        const double padding = 28, textWidth = std::clamp(std::max({smallMetrics.horizontalAdvance(eyebrow), bigMetrics.horizontalAdvance(title), std::min(820.0, bodyMetrics.horizontalAdvance(text))}), 360.0, 980.0);
        const QRectF bodyBox = bodyMetrics.boundingRect(QRectF(0, 0, textWidth, 400), Qt::TextWordWrap, text);
        const double height = padding + smallMetrics.height() + 8 + bigMetrics.height() + (text.isEmpty() ? 0 : 6 + bodyBox.height()) + padding;
        const QRectF panel(72, H - 40 - height + 26 * (1 - enter) + 10 * leave, textWidth + 2 * padding + 6, height);
        painter.setOpacity(alpha);
        softShadow(painter, panel, 18, 26, 0.55);
        painter.setPen(QPen(faded(tk::lineStrong, 0.9), 1)); painter.setBrush(faded(tk::surface, 0.95)); painter.drawRoundedRect(panel, 18, 18);
        painter.setPen(Qt::NoPen); painter.setBrush(tk::accent); painter.drawRoundedRect(QRectF(panel.left() + 14, panel.top() + padding, 4, panel.height() - 2 * padding), 2, 2);
        const double left = panel.left() + padding + 12; double y = panel.top() + padding;
        painter.setFont(small); painter.setPen(tk::accent); painter.drawText(QPointF(left, y + smallMetrics.ascent()), eyebrow); y += smallMetrics.height() + 8;
        // The title comes word after word.
        painter.setFont(big); double x = left; int index = 0;
        for (const auto& word : title.split(' ')) {
            const double shown = outCubic(phase(t, start + 0.12 + index * 0.05, 0.45));
            painter.setOpacity(alpha * shown); painter.setPen(tk::text); painter.drawText(QPointF(x, y + bigMetrics.ascent() + 16 * (1 - shown)), word);
            x += bigMetrics.horizontalAdvance(word + ' '); ++index;
        }
        y += bigMetrics.height() + 6;
        if (!text.isEmpty()) { painter.setOpacity(alpha * outCubic(phase(t, start + 0.35, 0.5))); painter.setFont(body); painter.setPen(tk::text2); painter.drawText(QRectF(left, y, textWidth, bodyBox.height() + 4), Qt::TextWordWrap, text); }
    }});
}
// Keys at the top of the image, pressed once.
void Film::keys(const QStringList& names, double length, double pressAfter) {
    const double start = now(), end = start + length, pressAt = start + pressAfter;
    layers.append({start, end, [=](QPainter& painter, double t) {
        const double enter = outBack(phase(t, start, 0.4)), leave = inCubic(phase(t, end - 0.3, 0.3)); const double alpha = std::clamp(phase(t, start, 0.2), 0.0, 1.0) * (1 - leave);
        if (alpha <= 0.002) return;
        const double down = t >= pressAt && t < pressAt + 0.24 ? std::sin(pi * (t - pressAt) / 0.24) : 0.0;
        const auto label = face(30, QFont::DemiBold), plus = face(28, QFont::Normal); const QFontMetricsF metrics(label), plusMetrics(plus);
        double total = 0; for (const auto& name : names) total += std::max(68.0, metrics.horizontalAdvance(name) + 44); total += (names.size() - 1) * (plusMetrics.horizontalAdvance('+') + 28);
        painter.setOpacity(alpha); constexpr double top = 290; painter.translate(W / 2.0, top + 36); painter.scale(enter, enter); painter.translate(-W / 2.0, -top - 36);
        double x = (W - total) / 2.0;
        for (int index = 0; index < names.size(); ++index) {
            const double width = std::max(68.0, metrics.horizontalAdvance(names[index]) + 44); const QRectF key(x, top + 5 * down, width, 72);
            softShadow(painter, key, 14, 16, 0.6);
            painter.setPen(Qt::NoPen); painter.setBrush(tk::mix(tk::raised, tk::window, 0.4)); painter.drawRoundedRect(key.adjusted(0, 6 - 5 * down, 0, 6 - 5 * down), 14, 14);
            painter.setPen(QPen(mixed(tk::lineHover, tk::accent, down), 1.5)); painter.setBrush(mixed(tk::raised, tk::accentSoft, down)); painter.drawRoundedRect(key, 14, 14);
            painter.setFont(label); painter.setPen(mixed(tk::text, tk::accent, down)); painter.drawText(key, Qt::AlignCenter, names[index]); x += width;
            if (index + 1 < names.size()) { painter.setFont(plus); painter.setPen(tk::text3); const double gap = plusMetrics.horizontalAdvance('+') + 28; painter.drawText(QRectF(x, top, gap, 72), Qt::AlignCenter, QStringLiteral("+")); x += gap; }
        }
    }});
}
// A band in the accent sweeps the image: the chapter changes behind it, at its middle (returned).
double Film::wipe(const QString& number, const QString& title, double length) {
    const double start = now();
    if (m_captionEnd && *m_captionEnd > start) *m_captionEnd = start + 0.35;
    layers.append({start, start + length, [=](QPainter& painter, double t) {
        const double p = lingering(phase(t, start, length)); const double band = 1.5 * W, skew = 0.3 * W, x = -1.8 * W + 2.8 * W * p;
        const auto shape = [&](double left, double width) { QPolygonF polygon; polygon << QPointF(left, H) << QPointF(left + skew, 0) << QPointF(left + width + skew, 0) << QPointF(left + width, H); return polygon; };
        painter.setPen(Qt::NoPen);
        painter.setBrush(faded(tk::accent, 0.45)); painter.drawPolygon(shape(x - 0.09 * W, 0.06 * W));
        QLinearGradient fill(x, 0, x + band + skew, H); fill.setColorAt(0, tk::accentEnd); fill.setColorAt(0.5, tk::accent); fill.setColorAt(1, tk::mix(tk::accent, tk::window, 0.25));
        painter.setBrush(fill); painter.drawPolygon(shape(x, band));
        painter.setBrush(faded(tk::onAccent, 0.18)); painter.drawPolygon(shape(x + band + 0.025 * W, 0.035 * W));
        // The chapter, written on the band.
        const double middle = x + band / 2 + skew / 2;
        auto eyebrow = face(26, QFont::Bold); eyebrow.setLetterSpacing(QFont::AbsoluteSpacing, 4);
        painter.setFont(face(300, QFont::Black, true)); painter.setPen(faded(tk::onAccent, 0.10)); painter.drawText(QRectF(middle - 700, H / 2.0 - 250, 1400, 420), Qt::AlignCenter, number);
        painter.setFont(eyebrow); painter.setPen(faded(tk::onAccent, 0.75)); painter.drawText(QRectF(middle - 700, H / 2.0 - 92, 1400, 40), Qt::AlignCenter, QStringLiteral("CHAPITRE ") + number);
        painter.setFont(face(84, QFont::Bold, true)); painter.setPen(tk::onAccent); painter.drawText(QRectF(middle - 900, H / 2.0 - 52, 1800, 120), Qt::AlignCenter, title);
    }});
    return start + length / 2;
}

struct Clip { QString game, name; int seconds; QString kind; unsigned from, to, third; int daysAgo; QString time; };
// A clip of moving gradients with three tracks of sound, like a clip of Clipsapp.
bool makeClip(const QString& ffmpeg, const QString& path, const Clip& clip) {
    if (QFileInfo(path).size() > 100000) return true;
    const auto color = [](unsigned value) { return QStringLiteral("0x%1").arg(value, 6, 16, QLatin1Char('0')); };
    const auto voice = [&clip](double pitch, double pace, double noise) { return QStringLiteral("aevalsrc=exprs='0.42*sin(2*PI*%1*t)*abs(sin(%2*t))*(0.4+0.6*abs(sin(0.37*t)))+%4*(random(0)-0.5)':s=48000:d=%3").arg(pitch).arg(pace).arg(clip.seconds).arg(noise); };
    const QStringList arguments{"-y", "-loglevel", "error",
        "-f", "lavfi", "-i", QStringLiteral("gradients=s=1920x1080:r=30:n=3:type=%1:c0=%2:c1=%3:c2=%4:speed=0.03:d=%5").arg(clip.kind, color(clip.from), color(clip.to), color(clip.third)).arg(clip.seconds),
        "-f", "lavfi", "-i", voice(180, 1.3, 0.05), "-f", "lavfi", "-i", voice(330, 0.6, 0.0), "-f", "lavfi", "-i", voice(260, 2.1, 0.0),
        "-map", "0:v", "-map", "1:a", "-map", "2:a", "-map", "3:a", "-c:v", "libopenh264", "-b:v", "8000k", "-g", "60", "-c:a", "aac", "-b:a", "96k",
        "-metadata:s:a:0", "handler_name=Micro", "-metadata:s:a:1", "handler_name=Jeu", "-metadata:s:a:2", "handler_name=Discord", path};
    QProcess process; process.start(ffmpeg, arguments); process.waitForFinished(300000);
    if (process.exitCode() != 0) { qWarning("ffmpeg : %s", process.readAllStandardError().constData()); return false; }
    return true;
}
void dateClip(const QString& path, int daysAgo, const QString& time) {
    QFile file(path); if (!file.open(QIODevice::ReadWrite)) return;
    file.setFileTime(QDateTime(QDate::currentDate().addDays(-daysAgo), QTime::fromString(time, QStringLiteral("HH:mm"))), QFileDevice::FileModificationTime);
}
void makeScreenshot(const QString& path, unsigned from, unsigned to) {
    QImage image(1920, 1080, QImage::Format_RGB32); QPainter painter(&image);
    QLinearGradient gradient(0, 0, 1920, 1080); gradient.setColorAt(0, tk::rgb(from)); gradient.setColorAt(1, tk::rgb(to)); painter.fillRect(image.rect(), gradient); painter.end();
    QDir().mkpath(QFileInfo(path).absolutePath()); image.save(path);
}
ReplayView stripView(double seconds, bool replay, bool recording, double recordingSeconds) {
    ReplayView view; view.state = replay || recording ? ReplayView::Running : ReplayView::Idle; view.replay = replay; view.seconds = seconds; view.capacity = 60; view.bytes = qint64(seconds * 3.6) << 20; view.canSave = replay && seconds > 1;
    view.hotkey = QStringLiteral("Ctrl+Alt+F10"); view.recordHotkey = QStringLiteral("Ctrl+Alt+F9");
    view.liveSummary = QStringLiteral("Nova Strike détecté · 1440p 60 FPS · NVENC"); view.profileSummary = QStringLiteral("Profil Principal · Écran 1 · 60 dernières secondes · 3 pistes");
    view.recording = recording; view.recordingSeconds = recordingSeconds; view.recordingBytes = qint64(recordingSeconds * 1.6) << 20; return view;
}
QPushButton* option(QWidget* segmented, int index) {
    if (!segmented) return nullptr; const auto buttons = segmented->findChildren<QPushButton*>(Qt::FindDirectChildrenOnly); return index < buttons.size() ? buttons[index] : nullptr;
}
QPushButton* buttonWithText(QWidget* parent, const QString& text) {
    if (!parent) return nullptr; for (auto* button : parent->findChildren<QPushButton*>()) if (button->text() == text && button->isVisible()) return button; return nullptr;
}
void dropToasts(QWidget& window) {
    for (auto* title : window.findChildren<QLabel*>(QStringLiteral("toast-title"))) { QWidget* toast = title; while (toast->parentWidget() && !qobject_cast<QStackedWidget*>(toast->parentWidget())) toast = toast->parentWidget(); toast->hide(); toast->deleteLater(); }
}
}

int main(int argc, char** argv) {
    QApplication app(argc, argv); applyTheme(app);
    QCommandLineParser parser; parser.addHelpOption();
    parser.addOption({"output", "Folder of the video", "directory"}); parser.addOption({"work", "Folder of the generated library", "directory"});
    parser.addOption({"fps", "Images per second of the master", "number", "60"}); parser.addOption({"stills", "Seconds at which to keep an image, comma separated", "list"});
    parser.process(app);
    if (!parser.isSet("output") || !parser.isSet("work")) return 2;
    const QDir output(parser.value("output")), work(parser.value("work")); output.mkpath("."); work.mkpath(".");
    const auto ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg")); if (ffmpeg.isEmpty()) { qWarning("ffmpeg introuvable dans le PATH"); return 2; }
    const int fps = parser.value("fps").toInt();
    QList<double> stills; for (const auto& value : parser.value("stills").split(',', Qt::SkipEmptyParts)) stills.append(value.toDouble());

    // A library as a player has one: three games, clips of today, yesterday and the days before, screenshots.
    const auto library = work.filePath("Clipsapp");
    const QList<Clip> clips{
        {"Nova Strike", "Clutch 1v3", 42, "spiral", 0x1E8C7E, 0x0E3B4A, 0x6FE3B4, 0, "21:42"}, {"Turbo Ball", "Arrêt décisif", 30, "radial", 0x5B3FD9, 0x2A1460, 0xD48BFF, 0, "20:15"},
        {"Nova Strike", "Défuse au buzzer", 18, "linear", 0x2F6FDB, 0x101C40, 0x5EA8FF, 0, "19:03"}, {"Skyline Rally", "Dépassement final", 24, "circular", 0xF5B24A, 0x3A1E0E, 0xF57E4A, 0, "17:48"},
        {"Nova Strike", "Ace en défense", 30, "radial", 0xD9652E, 0x5A1E2E, 0xF2B35E, 1, "23:10"}, {"Turbo Ball", "But en ciseau", 25, "spiral", 0xD4A13A, 0x5A2A0E, 0xF5E08A, 1, "22:31"},
        {"Turbo Ball", "Remontée finale", 36, "linear", 0xC0408A, 0x2A1240, 0xFF7EB6, 1, "21:05"}, {"Skyline Rally", "Saut du pont", 20, "square", 0x3FA7D9, 0x0E2A40, 0x8FB8FF, 2, "18:20"},
        {"Nova Strike", "Triple kill", 22, "circular", 0x7E5BEF, 0x1A1040, 0x6FE3B4, 3, "22:02"}};
    QString hero, fresh;
    for (const auto& clip : clips) {
        const auto path = QStringLiteral("%1/%2/%3.mp4").arg(library, clip.game, clip.name); QDir().mkpath(QFileInfo(path).absolutePath());
        if (!makeClip(ffmpeg, path, clip)) return 3;
        dateClip(path, clip.daysAgo, clip.time);
        if (hero.isEmpty()) hero = path;
    }
    // The clip saved during the film: made beforehand, kept aside until the moment comes.
    const Clip saved{"Nova Strike", "Retake parfait", 26, "spiral", 0x14B88A, 0x082A2E, 0xA8F0D2, 0, "21:58"};
    const auto savedAside = work.filePath("Retake parfait.mp4"); if (!makeClip(ffmpeg, savedAside, saved)) return 3;
    fresh = QStringLiteral("%1/%2/%3.mp4").arg(library, saved.game, saved.name); QFile::remove(fresh);
    for (int index = 0; index < 4; ++index) makeScreenshot(QStringLiteral("%1/Screenshots/Nova Strike/Nova Strike-%2.png").arg(library).arg(index), 0x1E8C7E + index * 0x101010, 0x0E1B2A);
    const auto configDirectory = work.filePath("config"); QDir(configDirectory).removeRecursively();
    { auto config = AppConfig::defaults(); config.libraryPath = library; config.profiles[0].video.width = 2560; config.profiles[0].video.height = 1440; config.profiles[0].video.preset = QStringLiteral("high"); QString error; if (!ConfigStore(configDirectory).save(config, error)) return 2; }

    MainWindow window(configDirectory); window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); window.resize(windowWidth, windowHeight);
    auto* list = window.findChild<ClipListView*>("clip-library"); auto* strip = window.findChild<ReplayStrip*>();
    if (!waitFor([&] { return list && list->model() && list->model()->rowCount() >= int(clips.size()); }, 30000)) { qWarning("bibliothèque non lue"); return 4; }
    wait(2500); QThreadPool::globalInstance()->waitForDone(30000); wait(800);
    QWidget* pages = nullptr; for (auto* stack : window.findChildren<QStackedWidget*>()) if (stack->indexOf(window.findChild<LibraryPage*>("library-page")) >= 0) pages = stack;
    ToastHost toasts(pages ? pages : window.centralWidget());

    Film film(window, fps);
    ReplayView view = stripView(0, false, false, 0);
    film.beforeDrawing = [&] { strip->apply(view); strip->layout()->activate(); };
    QProcess encoder;
    const auto master = output.filePath("clipsapp-demo-master.mp4");
    if (stills.isEmpty()) {
        encoder.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        encoder.start(ffmpeg, {"-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "bgr0", "-s", QStringLiteral("%1x%2").arg(W).arg(H), "-r", QString::number(fps), "-i", "-",
            "-vf", "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p", "-c:v", "h264_nvenc", "-preset", "p7", "-tune", "hq", "-rc", "vbr", "-cq", "16", "-b:v", "0", "-maxrate", "80M", "-bufsize", "160M",
            "-profile:v", "high", "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-color_range", "tv", "-movflags", "+faststart", master});
        if (!encoder.waitForStarted()) return 5;
        film.encodeTo(&encoder);
    } else film.keepStills(stills, output);
    window.setPage(MainWindow::Library); film.dirty();
    const auto click = [&](QWidget* widget, double move, double fade = 0.28, int settle = 350) {
        if (!widget) return;
        film.moveTo(widget, move); film.play(move + 0.05); film.press();
        film.change([widget] { if (auto* button = qobject_cast<QAbstractButton*>(widget)) button->click(); }, fade, settle);
    };

    // ── Opening: the name, what it does, then the window rises under it.
    film.windowAlpha.set(0, 0); film.shift.set(0, QPointF(0, 420)); film.zoom.set(0, Film::homeZoom * 0.92);
    film.layers.append({0, 3.6, [&](QPainter& painter, double t) {
        const double leave = inCubic(phase(t, 2.45, 0.7)); const double alpha = 1 - leave; if (alpha <= 0.002) return;
        painter.setOpacity(alpha); painter.translate(0, -70 * leave + 6 * std::sin(t * 1.6));
        const double logo = 150, gap = 34; const auto name = face(172, QFont::Bold, true); const double nameWidth = QFontMetricsF(name).horizontalAdvance(QStringLiteral("Clipsapp"));
        const double left = (W - (logo + gap + nameWidth)) / 2.0, top = 300;
        paintLogo(painter, QRectF(left, top, logo, logo));
        painter.setFont(name); painter.setPen(tk::text); painter.drawText(QPointF(left + logo + gap, top + logo * 0.8), QStringLiteral("Clipsapp"));
        const auto line = face(52, QFont::DemiBold, true); const QFontMetricsF lineMetrics(line);
        const QString before = QStringLiteral("Vos meilleurs moments, "), accent = QStringLiteral("enregistrés et rangés"), after = QStringLiteral(" sur votre PC.");
        double x = (W - lineMetrics.horizontalAdvance(before + accent + after)) / 2.0; const double y = top + logo + 120;
        painter.setFont(line); painter.setPen(tk::text); painter.drawText(QPointF(x, y), before); x += lineMetrics.horizontalAdvance(before);
        painter.setPen(tk::accent); painter.drawText(QPointF(x, y), accent); x += lineMetrics.horizontalAdvance(accent); painter.setPen(tk::text); painter.drawText(QPointF(x, y), after);
        const auto chip = face(30, QFont::DemiBold); const QFontMetricsF chipMetrics(chip); const QStringList chips{QStringLiteral("Replay"), QStringLiteral("Éditeur"), QStringLiteral("Compresseur"), QStringLiteral("Sans compte, sans pub")};
        double total = -18; for (const auto& text : chips) total += chipMetrics.horizontalAdvance(text) + 44 + 18;
        x = (W - total) / 2.0; painter.setFont(chip);
        for (int index = 0; index < chips.size(); ++index) {
            const QRectF box(x, y + 64, chipMetrics.horizontalAdvance(chips[index]) + 44, 60); const double shine = 0.5 + 0.5 * std::sin(t * 2.2 - index * 0.7);
            painter.setPen(QPen(mixed(tk::accentLine, tk::accent, 0.25 * shine), 1.5)); painter.setBrush(tk::liveBg); painter.drawRoundedRect(box, 30, 30);
            painter.setPen(tk::accent); painter.drawText(box, Qt::AlignCenter, chips[index]); x = box.right() + 18;
        }
    }});
    film.windowAlpha.to(2.7, 0.8, 1.0, outCubic); film.shift.to(2.7, 1.25, QPointF(), outExpo); film.zoom.to(2.7, 1.3, Film::homeZoom, outExpo);
    film.chapter.to(3.6, 0.6, 1.0, outCubic);
    film.play(4.1);

    // ── 1. The replay, then a recording.
    film.caption(QStringLiteral("01 · REPLAY ET ENREGISTREMENT"), QStringLiteral("Le replay tourne pendant que vous jouez."), QStringLiteral("Les dernières secondes de votre écran, toujours prêtes à devenir un clip."), 5.0);
    auto* stripWidget = window.findChild<QWidget*>("strip");
    film.look(film.rectOf(stripWidget).adjusted(-10, -8, 10, 8), 1.0, 0.94, true);
    film.showPointer(); film.moveTo(window.findChild<QWidget*>("replay-switch"), 1.0); film.play(1.1); film.press(); film.play(0.12);
    film.change([&] { view = stripView(0, true, false, 0); view.state = ReplayView::Starting; }, 0.2, 50); film.play(0.25);
    film.play(1.6, [&](double) { view = stripView(std::min(60.0, view.seconds + 60.0 / (1.5 * fps)), true, false, 0); });
    view = stripView(60, true, false, 0); film.dirty(); film.play(0.2);
    // Saved with its key: the clip arrives in the library, a notification says so.
    film.keys({QStringLiteral("Ctrl"), QStringLiteral("Alt"), QStringLiteral("F10")}, 1.7, 0.5);
    film.moveTo(window.findChild<QWidget*>("replay-primary"), 0.5); film.play(0.5);
    film.change([&] { view.saving = true; }, 0.15, 50); film.play(0.4);
    film.home(0.9);
    film.change([&] {
        QFile::copy(savedAside, fresh); dateClip(fresh, 0, QTime::currentTime().toString(QStringLiteral("HH:mm")));
        view = stripView(60, true, false, 0);
        toasts.show(ToastHost::Ok, QStringLiteral("Clip sauvegardé"), QStringLiteral("Nova Strike · Retake parfait · 60 s"), {}, QStringLiteral("check"), true);
        waitFor([&] { return list->model()->rowCount() > int(clips.size()); }, 8000); wait(1500); QThreadPool::globalInstance()->waitForDone(15000);
    }, 0.35, 600);
    film.play(1.1);
    film.caption(QStringLiteral("01 · REPLAY ET ENREGISTREMENT"), QStringLiteral("Ou toute la partie, sans limite."), QStringLiteral("Micro, jeu et Discord, chacun sur sa piste."), 3.4);
    film.moveTo(window.findChild<QWidget*>("record-switch"), 0.8); film.play(0.85); film.press(); film.play(0.1);
    film.change([&] { view = stripView(60, true, true, 0); }, 0.2, 50);
    double recorded = 0; film.play(2.1, [&](double) { recorded += 1.0 / fps * 4.2; view = stripView(60, true, true, recorded); });

    // ── 2. The settings of the capture.
    const double second = film.wipe(QStringLiteral("02"), QStringLiteral("Réglages de capture")); film.play(second - film.now());
    auto* settings = window.findChild<SettingsPage*>();
    QScrollArea* captureScroll = nullptr;
    film.cut([&] {
        dropToasts(window); view = stripView(60, true, false, 0);
        window.setPage(MainWindow::Settings); settings->showTab(0);
        for (auto* area : window.findChildren<QScrollArea*>()) if (auto* target = window.findChild<QWidget*>("video-target"); target && area->widget() && area->widget()->isAncestorOf(target)) captureScroll = area;
        if (captureScroll) captureScroll->verticalScrollBar()->setValue(0);
    });
    auto* rates = window.findChild<QWidget*>("fps"); auto* balanced = window.findChild<QWidget*>("quality-1");
    auto* sizes = window.findChild<QWidget*>("resolution-1080"), *highest = window.findChild<QWidget*>("quality-2");
    const QRectF quality = sizes && highest ? film.rectOf(sizes).united(film.rectOf(highest)).adjusted(-30, -150, 420, 40) : QRectF(0, 0, windowWidth, windowHeight);
    film.look(quality, 0); film.chapter.to(film.now(), 0.5, 2.0, inOut); film.pointer.set(film.now(), quality.center() + QPointF(120, 60));
    film.play(second + 0.75 - film.now());
    film.caption(QStringLiteral("02 · RÉGLAGES DE CAPTURE"), QStringLiteral("Votre qualité, en trois choix."), QStringLiteral("Résolution, images par seconde, préréglage : le poids d'un clip s'affiche à côté."), 4.4);
    film.play(0.3);
    click(buttonWithText(rates, QStringLiteral("120 FPS")), 0.9); film.play(0.45);
    click(balanced, 0.6); film.play(0.9);
    // Down the page: the list on the left follows the section being read.
    film.caption(QStringLiteral("02 · RÉGLAGES DE CAPTURE"), QStringLiteral("Tout sur une page, section par section."), QStringLiteral("Replay en mémoire ou sur le disque, raccourcis, dossier des clips."), 3.4);
    film.home(0.9); film.hidePointer(0.4); film.play(0.4);
    if (captureScroll) {
        // Down to the shortcuts: the folder of the clips, below them, would show a path of this machine.
        auto* bar = captureScroll->verticalScrollBar(); const int top = bar->value(), bottom = std::max(top, bar->maximum() - 240); const double begin = film.now();
        film.play(2.2, [&](double t) { bar->setValue(qRound(mixed(double(top), double(bottom), inOut(phase(t, begin, 2.2))))); });
    }
    film.showPointer(0.3); click(window.findChild<QWidget*>("settings-tab-1"), 0.7, 0.3, 300);
    film.caption(QStringLiteral("02 · RÉGLAGES DE CAPTURE"), QStringLiteral("Chaque son sur sa piste."), QStringLiteral("Le micro, le jeu, Discord, ou tout sauf ce que vous écartez."), 2.8);
    film.play(2.4);

    // ── 3. The library.
    const double third = film.wipe(QStringLiteral("03"), QStringLiteral("Bibliothèque")); film.play(third - film.now());
    film.cut([&] { window.setPage(MainWindow::Library); list->verticalScrollBar()->setValue(0); });
    auto* filters = window.findChild<QWidget*>("library-filters"); auto* game = buttonWithText(filters, QStringLiteral("Nova Strike"));
    const QRectF top = game ? QRectF(86, film.rectOf(game).top() - 110, 1060, 520) : QRectF(0, 0, windowWidth, windowHeight);
    film.look(top, 0); film.chapter.to(film.now(), 0.5, 3.0, inOut); film.pointer.set(film.now(), top.center() + QPointF(200, 120));
    film.play(third + 0.75 - film.now());
    film.caption(QStringLiteral("03 · BIBLIOTHÈQUE"), QStringLiteral("Vos clips, rangés par jeu et par jour."), QStringLiteral("En grandes vignettes ou en liste, avec favoris et recherche."), 4.2);
    film.play(0.3);
    click(game, 1.0, 0.2, 400); film.play(0.7);
    film.home(0.9); click(option(window.findChild<QWidget*>("library-view"), 1), 0.9, 0.35, 500); film.play(0.5);
    film.caption(QStringLiteral("03 · BIBLIOTHÈQUE"), QStringLiteral("Classez, compressez, glissez dans Discord."), QStringLiteral("Une barre suit votre sélection, d'un clip ou de dix."), 3.0);
    {
        QStringList picked; for (int row = 0; row < list->model()->rowCount() && picked.size() < 2; ++row) { const auto path = list->model()->index(row, 0).data(ClipRole::Path).toString(); if (!path.isEmpty()) picked << path; }
        film.change([&] { list->selectPaths(picked); }, 0.3, 400);
        if (auto* bar = window.findChild<QWidget*>("library-selection-bar")) { film.light(film.rectOf(bar), 0.5); film.moveTo(QPointF(film.rectOf(bar).left() + 60, film.rectOf(bar).center().y()), 0.9); }
        film.play(2.4); film.unlight(0.4); film.play(0.3);
    }

    // ── 4. The editor.
    const double fourth = film.wipe(QStringLiteral("04"), QStringLiteral("Éditeur")); film.play(fourth - film.now());
    ClipEditor* editor = nullptr; ClipTimeline* timeline = nullptr;
    film.cut([&] {
        list->clearSelection(); emit list->openRequested(hero);
        waitFor([&] { editor = window.findChild<ClipEditor*>(); timeline = window.findChild<ClipTimeline*>(); auto* width = window.findChild<QWidget*>("crop-width"); return editor && timeline && width && width->isEnabled() && timeline->hasAnalysis(); }, 20000);
        wait(2500);
    }, 300);
    auto* bar = window.findChild<QWidget*>("timelineBar");
    const QRectF tracks = film.rectOf(bar).united(film.rectOf(timeline)).adjusted(-20, -40, 20, 20);
    film.look(tracks, 0, 0.97); film.chapter.to(film.now(), 0.5, 4.0, inOut); film.pointer.set(film.now(), tracks.center() + QPointF(-200, -40));
    film.play(fourth + 0.75 - film.now());
    film.caption(QStringLiteral("04 · ÉDITEUR"), QStringLiteral("Coupez à l'image près."), QStringLiteral("La timeline prend toute la largeur ; le clip d'origine ne change jamais."), 4.3);
    film.moveTo(window.findChild<QWidget*>("play-pause"), 0.9); film.play(0.95); film.press(); film.play(0.1);
    // The clip plays: each image is asked for, then shown.
    { const double begin = film.now(); film.play(1.6, [&](double t) { editor->showPosition(qRound64((t - begin) * 1000)); wait(28); }); }
    auto* start = window.findChild<QDoubleSpinBox*>("trim-start"); auto* end = window.findChild<QDoubleSpinBox*>("trim-end");
    if (start && end) {
        const double begin = film.now(), fullEnd = end->value();
        film.hidePointer(0.3);
        film.play(1.4, [&](double t) { const double p = inOut(phase(t, begin + 0.05, 1.3)); start->setValue(std::round(mixed(0.0, 4.0, p) * 1000) / 1000); end->setValue(std::round(mixed(fullEnd, 34.0, p) * 1000) / 1000); });
    }
    film.caption(QStringLiteral("04 · ÉDITEUR"), QStringLiteral("Retirez un passage, posez des signets."), QStringLiteral("Annulez et rétablissez ; un montage non exporté vous attend au prochain lancement."), 3.6);
    film.change([&] { editor->showPosition(14000); }, 0.2, 300);
    film.keys({QStringLiteral("X")}, 1.2, 0.4); film.play(0.45);
    film.change([&] { window.findChild<QPushButton*>("cut-here")->click(); }, 0.3, 350); film.play(0.7);
    film.change([&] { editor->showPosition(25000); }, 0.2, 300);
    film.keys({QStringLiteral("M")}, 1.2, 0.4); film.play(0.45);
    film.change([&] { window.findChild<QPushButton*>("mark-here")->click(); }, 0.3, 350); film.play(0.9);
    // The side: the framing, the sound, the export.
    auto* side = window.findChild<QWidget*>("editorSide"); auto* tabs = window.findChild<QWidget*>("editor-tabs"); const QRectF panel = film.rectOf(side);
    film.look(QRectF(panel.left() - 620, panel.top(), panel.width() + 640, 470), 0.9);
    film.showPointer(0.3); click(option(tabs, 1), 0.8, 0.25, 300);
    film.caption(QStringLiteral("04 · ÉDITEUR"), QStringLiteral("Recadrez pour les formats verticaux."), QStringLiteral("16:9, 9:16, 1:1 ou libre, glissé dans l'aperçu."), 2.6);
    click(window.findChild<QWidget*>("crop-ratio-2"), 0.6, 0.3, 400); film.play(1.0);
    film.look(QRectF(panel.left() - 360, panel.top(), panel.width() + 380, 520), 0.8);
    click(option(tabs, 2), 0.7, 0.25, 300);
    film.caption(QStringLiteral("04 · ÉDITEUR"), QStringLiteral("Réduisez le bruit d'une piste."), QStringLiteral("Normal, ou Fort + silences : écoutez le résultat avant d'exporter."), 2.8);
    QWidget* noise = nullptr; for (auto* candidate : window.findChildren<Segmented*>()) if (candidate->objectName().startsWith(QStringLiteral("track-noise-")) && candidate->isVisible()) { noise = candidate; break; }
    click(option(noise, 1), 0.6, 0.3, 1500); film.play(1.3);
    // What the export makes and what it weighs.
    auto* format = window.findChild<QWidget*>("export-format"); auto* weight = window.findChild<QWidget*>("export-weight"); auto* exportButton = window.findChild<QWidget*>("export-clip");
    if (format && weight && exportButton) film.look(film.rectOf(format).united(film.rectOf(weight)).united(film.rectOf(exportButton)).adjusted(-420, -150, 40, 40), 0.8);
    film.caption(QStringLiteral("04 · ÉDITEUR"), QStringLiteral("Exportez sans perte, allégé ou compressé."), QStringLiteral("Ou le montage en GIF, ou son seul son."), 3.4);
    click(option(format, 1), 0.8, 0.25, 300); film.play(0.5);
    click(option(format, 0), 0.5, 0.25, 300); film.play(0.2);
    click(option(weight, 1), 0.5, 0.25, 300); film.play(0.3);
    film.moveTo(exportButton, 0.5); film.play(0.8);

    // ── 5. The compressor.
    const double fifth = film.wipe(QStringLiteral("05"), QStringLiteral("Compresseur")); film.play(fifth - film.now());
    film.cut([&] { window.findChild<QPushButton*>("editor-back")->click(); wait(400); window.setPage(MainWindow::Compressor); }, 600);
    film.homeNow(); film.chapter.to(film.now(), 0.5, 5.0, inOut); film.pointer.set(film.now(), QPointF(windowWidth * 0.6, windowHeight * 0.4));
    film.play(fifth + 0.75 - film.now());
    film.caption(QStringLiteral("05 · COMPRESSEUR"), QStringLiteral("De la place, ou une copie pour Discord."), QStringLiteral("Sans perte visible : un clip, une sélection ou toute la bibliothèque, en arrière-plan."), 4.6);
    film.play(0.4);
    if (auto* all = window.findChild<QCheckBox*>("heaviest-check-all")) {
        click(all, 0.9, 0.3, 400); film.play(0.4);
        if (auto* discord = window.findChild<QWidget*>("heaviest-discord"); discord && discord->isVisible()) { film.light(film.rectOf(window.findChild<QWidget*>("heaviest-selection")), 0.5); film.moveTo(discord, 0.8); film.play(1.8); film.unlight(0.4); }
    }
    film.play(0.3);

    // ── 6. The themes.
    const double sixth = film.wipe(QStringLiteral("06"), QStringLiteral("Thèmes")); film.play(sixth - film.now());
    QWidget* themes = nullptr;
    film.cut([&] {
        if (auto* all = window.findChild<QCheckBox*>("heaviest-check-all"); all && all->isChecked()) all->click();
        window.setPage(MainWindow::Settings); settings->showTab(2);
        themes = window.findChild<QWidget*>("theme-editor");
        if (themes) for (auto* area : window.findChildren<QScrollArea*>()) if (area->isVisible() && area->widget() && area->widget()->isAncestorOf(themes)) area->verticalScrollBar()->setValue(0);
    });
    if (themes) film.look(film.rectOf(themes).adjusted(-40, -60, 40, 40), 0); else film.homeNow();
    film.chapter.to(film.now(), 0.5, 6.0, inOut); film.pointer.set(film.now(), film.rectOf(themes ? themes : &window).center());
    film.play(sixth + 0.75 - film.now());
    film.caption(QStringLiteral("06 · THÈMES"), QStringLiteral("Vos couleurs, appliquées en direct."), QStringLiteral("Cinq thèmes pour commencer, ou le vôtre, à partager d'un code."), 5.9);
    film.play(0.2);
    for (const auto* id : {"violet", "night", "amber", "rose"}) {
        auto* preset = window.findChild<QPushButton*>(QStringLiteral("theme-preset-") + QString::fromLatin1(id)); if (!preset) continue;
        click(preset, 0.6, 0.5, 300); film.followTheme(0.5); film.play(0.75);
    }
    film.play(0.2);

    // ── Closing: the window leaves, the name stays, back in the colors of Clipsapp.
    film.hidePointer(0.4);
    const double closing = film.now();
    film.windowAlpha.to(closing, 0.9, 0.0, inOut); film.zoom.to(closing, 1.0, film.zoom.at(closing) * 0.9, inOut); film.shift.to(closing, 1.0, QPointF(0, -60), inOut); film.chapter.to(closing, 0.5, 0.0, inOut);
    film.play(0.9);
    film.cut([&] { if (auto* usual = window.findChild<QPushButton*>("theme-preset-clipsapp")) usual->click(); if (auto* revert = window.findChild<QPushButton*>("settings-revert"); revert && revert->isVisible()) revert->click(); });
    film.followTheme(0.8);
    const double outroStart = film.now();
    film.layers.append({outroStart, outroStart + 30, [&, outroStart](QPainter& painter, double t) {
        const double enter = outCubic(phase(t, outroStart, 0.9)); painter.setOpacity(enter); painter.translate(0, 30 * (1 - enter));
        const double logo = 120, gap = 28; const auto name = face(132, QFont::Bold, true); const double nameWidth = QFontMetricsF(name).horizontalAdvance(QStringLiteral("Clipsapp"));
        const double left = (W - (logo + gap + nameWidth)) / 2.0, top = 290;
        paintLogo(painter, QRectF(left, top, logo, logo)); painter.setFont(name); painter.setPen(tk::text); painter.drawText(QPointF(left + logo + gap, top + logo * 0.8), QStringLiteral("Clipsapp"));
        painter.setFont(face(44, QFont::DemiBold, true)); painter.setPen(tk::text2);
        painter.drawText(QRectF(0, top + logo + 50, W, 60), Qt::AlignHCenter, QStringLiteral("Gratuit, open source, sans compte ni publicité."));
        const auto link = face(34, QFont::DemiBold); const QString url = QStringLiteral("github.com/LED-N/Clipsapp"); const double width = QFontMetricsF(link).horizontalAdvance(url) + 70;
        const QRectF pill((W - width) / 2.0, top + logo + 150, width, 72); const double glowing = 0.5 + 0.5 * std::sin((t - outroStart) * 2.4);
        softShadow(painter, pill, 36, 20, 0.45); painter.setPen(QPen(mixed(tk::accentLine, tk::accent, 0.4 + 0.3 * glowing), 1.5)); painter.setBrush(tk::liveBg); painter.drawRoundedRect(pill, 36, 36);
        painter.setFont(link); painter.setPen(tk::accent); painter.drawText(pill, Qt::AlignCenter, url);
        painter.setFont(face(26, QFont::Normal)); painter.setPen(tk::text3); painter.drawText(QRectF(0, pill.bottom() + 34, W, 40), Qt::AlignHCenter, QStringLiteral("Windows 10 et 11 · 64 bits"));
    }});
    film.play(3.8);

    window.close(); QThreadPool::globalInstance()->waitForDone(20000);
    if (!stills.isEmpty()) { qInfo("%d images, %.1f s", film.frames(), film.now()); return 0; }
    encoder.closeWriteChannel(); encoder.waitForFinished(600000);
    if (encoder.exitCode() != 0) return 6;
    // The copy for GitHub: thirty images per second, under 10 Mo.
    QProcess light; light.setProcessChannelMode(QProcess::ForwardedChannels);
    light.start(ffmpeg, {"-y", "-loglevel", "error", "-i", master, "-vf", "fps=30", "-c:v", "h264_nvenc", "-preset", "p7", "-tune", "hq", "-multipass", "fullres", "-rc", "vbr", "-b:v", "980k", "-maxrate", "3000k", "-bufsize", "6000k",
        "-rc-lookahead", "32", "-spatial-aq", "1", "-temporal-aq", "1", "-profile:v", "high", "-pix_fmt", "yuv420p", "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-color_range", "tv",
        "-movflags", "+faststart", output.filePath("clipsapp-demo.mp4")});
    light.waitForFinished(600000);
    qInfo("%d images, %.1f s", film.frames(), film.now());
    return light.exitCode() == 0 ? 0 : 7;
}
