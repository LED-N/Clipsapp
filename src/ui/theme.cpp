#include "theme.h"
#include "core/i18n.h"
#include "core/config.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QRegularExpression>
#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <algorithm>
#include <QLinearGradient>
#include <QLineF>
#include <QPainter>
#include <QPalette>
#include <QPointer>
#include <QHelpEvent>
#include <QStyle>
#include <QToolTip>
#include <QVariant>
#include <QWidget>
#include <cctype>
#include <cmath>

namespace clipsapp {
namespace {
struct IconData { const char* name; const char* path; };
const IconData icons[] = {
#include "panorama_icons.inc"
    {"trim-start", "M7 2.5H4.5v11H7 M10.5 5v6"},
    {"trim-end", "M9 2.5h2.5v11H9 M5.5 5v6"},
};
bool bold(const QString& name) { return name == QLatin1String("more") || name == QLatin1String("grip"); }
bool filled(const QString& name) { return name == QLatin1String("play") || name == QLatin1String("starfill") || name == QLatin1String("flagfill"); }

// SVG endpoint arc, approximated by one cubic per quarter turn at most.
void arcTo(QPainterPath& path, QPointF from, double rx, double ry, double rotation, bool large, bool sweep, QPointF to) {
    rx = std::abs(rx); ry = std::abs(ry);
    if (rx == 0 || ry == 0 || from == to) { path.lineTo(to); return; }
    const double pi = 3.141592653589793, phi = rotation * pi / 180, cosPhi = std::cos(phi), sinPhi = std::sin(phi);
    const double dx = (from.x() - to.x()) / 2, dy = (from.y() - to.y()) / 2;
    const double x1 = cosPhi * dx + sinPhi * dy, y1 = -sinPhi * dx + cosPhi * dy;
    const double lambda = x1 * x1 / (rx * rx) + y1 * y1 / (ry * ry);
    if (lambda > 1) { rx *= std::sqrt(lambda); ry *= std::sqrt(lambda); }
    const double numerator = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1, denominator = rx * rx * y1 * y1 + ry * ry * x1 * x1;
    const double factor = (large != sweep ? 1 : -1) * std::sqrt(std::max(0.0, denominator == 0 ? 0.0 : numerator / denominator));
    const double cxp = factor * rx * y1 / ry, cyp = -factor * ry * x1 / rx;
    const double cx = cosPhi * cxp - sinPhi * cyp + (from.x() + to.x()) / 2, cy = sinPhi * cxp + cosPhi * cyp + (from.y() + to.y()) / 2;
    const double start = std::atan2((y1 - cyp) / ry, (x1 - cxp) / rx);
    double sweepAngle = std::atan2((-y1 - cyp) / ry, (-x1 - cxp) / rx) - start;
    if (sweep && sweepAngle < 0) sweepAngle += 2 * pi;
    if (!sweep && sweepAngle > 0) sweepAngle -= 2 * pi;
    const int segments = std::max(1, int(std::ceil(std::abs(sweepAngle) / (pi / 2) - 1e-9)));
    const double delta = sweepAngle / segments, handle = 4.0 / 3 * std::tan(delta / 4);
    const auto map = [&](double x, double y) { return QPointF(cx + cosPhi * rx * x - sinPhi * ry * y, cy + sinPhi * rx * x + cosPhi * ry * y); };
    for (int segment = 0; segment < segments; ++segment) {
        const double a = start + segment * delta, b = a + delta;
        path.cubicTo(map(std::cos(a) - handle * std::sin(a), std::sin(a) + handle * std::cos(a)), map(std::cos(b) + handle * std::sin(b), std::sin(b) - handle * std::cos(b)), map(std::cos(b), std::sin(b)));
    }
}
// The subset of SVG path syntax the icon set uses: M L H V C S A Z, absolute and relative.
QPainterPath parsePath(const char* data) {
    QPainterPath path; const QByteArray d(data); int i = 0; char command = 0; QPointF current, subpath, control; bool hadCurve = false;
    const auto skip = [&] { while (i < d.size() && (d[i] == ' ' || d[i] == ',')) ++i; };
    const auto number = [&] {
        skip(); const int first = i; bool dot = false;
        if (i < d.size() && (d[i] == '-' || d[i] == '+')) ++i;
        while (i < d.size() && (std::isdigit(static_cast<unsigned char>(d[i])) || (d[i] == '.' && !dot))) { if (d[i] == '.') dot = true; ++i; }
        return d.mid(first, i - first).toDouble();
    };
    const auto point = [&](bool relative) { const double x = number(), y = number(); return relative ? current + QPointF(x, y) : QPointF(x, y); };
    while (true) {
        skip(); if (i >= d.size()) break;
        if (std::isalpha(static_cast<unsigned char>(d[i]))) command = d[i++];
        else if (command == 'M') command = 'L';
        else if (command == 'm') command = 'l';
        const bool relative = std::islower(static_cast<unsigned char>(command)); bool curve = false;
        switch (std::toupper(static_cast<unsigned char>(command))) {
        case 'M': current = subpath = point(relative); path.moveTo(current); break;
        case 'L': current = point(relative); path.lineTo(current); break;
        case 'H': { const double x = number(); current.setX(relative ? current.x() + x : x); path.lineTo(current); break; }
        case 'V': { const double y = number(); current.setY(relative ? current.y() + y : y); path.lineTo(current); break; }
        case 'Q': { const auto cp = point(relative), end = point(relative); path.quadTo(cp,end); current=end; break; }
        case 'C': { const auto c1 = point(relative), c2 = point(relative), end = point(relative); path.cubicTo(c1, c2, end); control = c2; current = end; curve = true; break; }
        case 'S': { const auto c1 = hadCurve ? current * 2 - control : current; const auto c2 = point(relative), end = point(relative); path.cubicTo(c1, c2, end); control = c2; current = end; curve = true; break; }
        case 'A': { const double rx = number(), ry = number(), rotation = number(); const bool large = number() != 0, sweep = number() != 0; const auto end = point(relative); arcTo(path, current, rx, ry, rotation, large, sweep, end); current = end; break; }
        case 'Z': path.closeSubpath(); current = subpath; break;
        default: return path;
        }
        hadCurve = curve;
    }
    return path;
}
const QPainterPath& iconPath(const QString& name) {
    static QHash<QString, QPainterPath> cache;
    auto it = cache.find(name);
    if (it == cache.end()) {
        QPainterPath path;
        const auto lookup = name == QLatin1String("starfill") ? QStringLiteral("star") : name == QLatin1String("flagfill") ? QStringLiteral("flag") : name;
        for (const auto& entry : icons) if (lookup == QLatin1String(entry.name)) path = parsePath(entry.path);
        it = cache.insert(name, path);
    }
    return it.value();
}
}
QColor tk::track(int index) {
    static constexpr QColor colors[]{rgb(0x69E1BC), rgb(0x86A8F5), rgb(0xCFA2F0), rgb(0xF0B97A), rgb(0xF28FB3), rgb(0x7BD4E6)};
    return colors[((index % 6) + 6) % 6];
}
QFont uiFont(int pixels, int weight) {
    QFont font = QApplication::font(); font.setPixelSize(pixels); font.setWeight(QFont::Weight(weight)); return font;
}
QFont monoFont(int pixels, int weight) {
    QFont font; font.setFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"), QStringLiteral("Noto Sans Mono"), QStringLiteral("monospace")});
    font.setStyleHint(QFont::Monospace); font.setPixelSize(pixels); font.setWeight(QFont::Weight(weight)); return font;
}
void paintIcon(QPainter& painter, const QString& name, const QRectF& box, const QColor& color) {
    const auto& path = iconPath(name); if (path.isEmpty()) return;
    painter.save(); painter.setRenderHint(QPainter::Antialiasing);
    const bool original=name.startsWith("trim-");
    const double scale = box.width() / (original?16.:24.); painter.translate(box.topLeft()); painter.scale(scale, scale);
    if (filled(name)) { painter.setPen(Qt::NoPen); painter.setBrush(color); }
    else { painter.setPen(QPen(color, original ? 1.5 : bold(name) ? 2.5 : 1.85, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)); painter.setBrush(Qt::NoBrush); }
    painter.drawPath(path); painter.restore();
}
QPixmap iconPixmap(const QString& name, const QColor& color, int size, qreal ratio) {
    QPixmap pixmap(QSize(size, size) * ratio); pixmap.setDevicePixelRatio(ratio); pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap); paintIcon(painter, name, QRectF(0, 0, size, size), color); return pixmap;
}
QIcon icon(const QString& name, const QColor& color) {
    QIcon result;
    for (const qreal ratio : {1.0, 2.0}) {
        result.addPixmap(iconPixmap(name, color, 16, ratio), QIcon::Normal); result.addPixmap(iconPixmap(name, color, 16, ratio), QIcon::Active);
        result.addPixmap(iconPixmap(name, tk::textOff, 16, ratio), QIcon::Disabled);
    }
    return result;
}
void paintLogo(QPainter& painter, const QRectF& box) {
    painter.save(); painter.setRenderHint(QPainter::Antialiasing); painter.translate(box.topLeft()); painter.scale(box.width() / 26.0, box.height() / 26.0);
    // In the colors of the theme, its gradient crossing the logo when it has one.
    QLinearGradient gradient(1, 1, 25, 25); gradient.setColorAt(0, tk::accent); gradient.setColorAt(1, tk::accentGradient ? tk::accentEnd : tk::accent);
    painter.setPen(Qt::NoPen); painter.setBrush(gradient); painter.drawRoundedRect(QRectF(1, 1, 24, 24), 7, 7);
    painter.setBrush(tk::onAccent); painter.drawRoundedRect(QRectF(7.5, 7.5, 2.4, 11), 1.2, 1.2);
    painter.drawPolygon(QPolygonF{{12, 7.6}, {12, 18.4}, {19.4, 13}}); painter.restore();
}
QIcon appIcon() {
    QIcon result;
    for (const int size : {16, 24, 32, 48, 64, 128}) {
        QPixmap pixmap(size, size); pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap); paintLogo(painter, QRectF(0, 0, size, size)); painter.end(); result.addPixmap(pixmap);
    }
    return result;
}
void setStyleProperty(QWidget* widget, const char* name, const QVariant& value) {
    if (widget->property(name) == value) return;
    widget->setProperty(name, value); widget->style()->unpolish(widget); widget->style()->polish(widget); widget->update();
}
QColor tk::mix(const QColor& from, const QColor& to, double amount) {
    const auto blend = [amount](double a, double b) { return int(std::lround(a + (b - a) * amount)); };
    return QColor(blend(from.red(), to.red()), blend(from.green(), to.green()), blend(from.blue(), to.blue()));
}
namespace {
// Old theme codes predate selectable backdrops. Keep them byte-for-byte
// when the background color already identifies the correct design.
int impliedBase(const QColor& color) {
    if (color==tk::rgb(0x171326) || color==tk::rgb(0x120f1f)) return 1;
    return color==tk::rgb(0x080f1e) ? 2 : 0;
}
}
bool ThemeColors::operator==(const ThemeColors& other) const {
    return background == other.background && accent == other.accent && text == other.text && windowGradient == other.windowGradient && windowEnd == other.windowEnd
        && accentGradient == other.accentGradient && accentEnd == other.accentEnd && angle == other.angle && base == other.base;
}
QList<ThemePreset> themePresets() {
    const auto theme = [](unsigned background, unsigned accent, unsigned text, unsigned windowEnd = 0, unsigned accentEnd = 0) {
        ThemeColors colors; colors.background = tk::rgb(background); colors.base = impliedBase(colors.background); colors.accent = tk::rgb(accent); colors.text = tk::rgb(text);
        colors.windowGradient = windowEnd != 0; colors.windowEnd = windowEnd ? tk::rgb(windowEnd) : colors.background;
        colors.accentGradient = accentEnd != 0; colors.accentEnd = accentEnd ? tk::rgb(accentEnd) : colors.accent;
        return colors;
    };
    return {
        {QStringLiteral("clipsapp"), QStringLiteral("Clipsapp"), ThemeColors{}},
        {QStringLiteral("violet"), QStringLiteral("Violet"), theme(0x171326, 0xC2A5FF, 0xFAF5FF, 0x21182F, 0xFAAAD9)},
        {QStringLiteral("night"), trText("Nuit"), theme(0x080F1E, 0x81BDFF, 0xEFF6FF, 0x0B172A, 0x83E1F3)},
    };
}
namespace {
// Every color from the three of the theme. The default theme keeps the values it was drawn with.
void derive(const ThemeColors& colors) {
    using namespace tk;
    const QColor b = colors.background, a = colors.accent, t = colors.text;
    if (b == ThemeColors{}.background && a == ThemeColors{}.accent && t == ThemeColors{}.text) {
        window = rgb(0x0F1418); rail = rgb(0x11181B); surface = rgb(0x192024); raised = rgb(0x20272C); hover = rgb(0x262F34); press = rgb(0x30383D); field = rgb(0x101619); header = rgb(0x141B1F);
        line = rgb(0x283135); lineSoft = rgb(0x212A2E); lineStrong = rgb(0x364046); lineHover = rgb(0x404E54); control = rgb(0x4A5464); chip = rgb(0x1F242D); selected = rgb(0x262D38);
        text = rgb(0xF2F7F6); text2 = rgb(0xC2CBCB); text3 = rgb(0x9CA9AC); textOff = rgb(0x566070); muted = rgb(0x7C8696);
        accent = rgb(0x69E1BC); accentHover = rgb(0x8BEBC4); accentPress = rgb(0x55CFA0); onAccent = rgb(0x05261A); accentSoft = rgb(0x1C3834); accentLine = rgb(0x2F7A5F); liveBg = rgb(0x11251F); liveLine = rgb(0x1D3F33);
        accentOff = rgb(0x173229); onAccentOff = rgb(0x4F7A69); highlight = rgb(0x1D4A3B);
        warnSoft = rgb(0x352812); warnBg = rgb(0x241D10); warnLine = rgb(0x4D3B1C); warnText = rgb(0xE9D3B0);
        dangerSoft = rgb(0x3A1C1F); dangerBg = rgb(0x2A171A); dangerLine = rgb(0x5A2A30); infoSoft = rgb(0x1A2640); infoLine = rgb(0x2B3D63);
    } else {
        // Surfaces and lines rise from the background toward the text: they keep its hue, light or dark.
        const auto up = [&](double amount) { return mix(b, t, amount); };
        window = b; rail = up(0.018); surface = up(0.040); raised = up(0.066); hover = up(0.098); press = up(0.130); field = up(0.013); header = up(0.024);
        line = up(0.110); lineSoft = up(0.083); lineStrong = up(0.172); lineHover = up(0.213); control = up(0.282); chip = up(0.088); selected = up(0.120);
        text = t; text2 = mix(t, b, 0.33); text3 = mix(t, b, 0.42); textOff = mix(t, b, 0.66); muted = mix(t, b, 0.48);
        // The accent and what is written on it, dark on a light accent, light on a dark one.
        const bool light = a.lightnessF() > 0.5;
        accent = a; accentHover = mix(a, light ? QColor(Qt::white) : t, 0.2); accentPress = mix(a, b, 0.14); onAccent = light ? mix(a, QColor(Qt::black), 0.86) : mix(a, QColor(Qt::white), 0.92);
        accentSoft = mix(b, a, 0.14); accentLine = mix(b, a, 0.40); liveBg = mix(b, a, 0.07); liveLine = mix(b, a, 0.17);
        accentOff = mix(b, a, 0.12); onAccentOff = mix(b, a, 0.42); highlight = mix(b, a, 0.24);
        // Warnings, errors and information keep their color, on a ground taken from the background.
        warnSoft = mix(b, warn, 0.16); warnBg = mix(b, warn, 0.10); warnLine = mix(b, warn, 0.27); warnText = mix(t, warn, 0.30);
        dangerSoft = mix(b, danger, 0.16); dangerBg = mix(b, danger, 0.11); dangerLine = mix(b, danger, 0.28); infoSoft = mix(b, info, 0.11); infoLine = mix(b, info, 0.24);
    }
    windowGradient = colors.windowGradient; windowEnd = colors.windowGradient ? colors.windowEnd : window;
    accentGradient = colors.accentGradient; accentEnd = colors.accentGradient ? colors.accentEnd : accent; gradientAngle = colors.angle;
}
// The two ends of a gradient at this angle (0: left to right, 90: top to bottom), in the box's own units.
QLineF gradientLine(const QRectF& box, int angle) {
    const double radians = angle * 3.141592653589793 / 180, dx = std::cos(radians) / 2, dy = std::sin(radians) / 2;
    return {box.center().x() - dx * box.width(), box.center().y() - dy * box.height(), box.center().x() + dx * box.width(), box.center().y() + dy * box.height()};
}
// Every token a style sheet or a rich text may name, longest names first so that none cuts another.
QList<std::pair<QString, QString>> themeTokens() {
    using namespace tk;
    const auto axis = gradientLine(QRectF(0, 0, 1, 1), gradientAngle);
    const auto ground = windowGradient ? QStringLiteral("qlineargradient(x1:%1, y1:%2, x2:%3, y2:%4, stop:0 %5, stop:1 %6)").arg(axis.x1()).arg(axis.y1()).arg(axis.x2()).arg(axis.y2()).arg(window.name(), windowEnd.name()) : window.name();
    const auto veil = QStringLiteral("rgba(%1, %2, %3, 224)").arg(window.red()).arg(window.green()).arg(window.blue());
    const std::pair<const char*, QColor> colors[]{
        {"text2", text2}, {"text3", text3}, {"textOff", textOff}, {"text", text}, {"window", window}, {"raised", raised}, {"surface", surface}, {"field", field}, {"header", header},
        {"rail", rail}, {"lineStrong", lineStrong}, {"lineHover", lineHover}, {"lineSoft", lineSoft}, {"line", line}, {"control", control}, {"selected", selected}, {"highlight", highlight},
        {"accentSoft", accentSoft}, {"accentLine", accentLine}, {"onAccent", onAccent}, {"accent", accent}, {"liveBg", liveBg}, {"liveLine", liveLine}, {"warnText", warnText}, {"warnBg", warnBg}, {"warnLine", warnLine}, {"warnSoft", warnSoft}, {"warn", warn},
        {"dangerBg", dangerBg}, {"dangerLine", dangerLine}, {"dangerSoft", dangerSoft}, {"danger", danger}, {"infoSoft", infoSoft}, {"infoLine", infoLine}, {"info", info},
        {"muted", muted}, {"chip", chip}, {"hover", hover}, {"press", press}};
    QList<std::pair<QString, QString>> tokens{{QStringLiteral("{ground}"), ground}, {QStringLiteral("{veil}"), veil}};
    // Single opaque fill. Respect a user-defined background gradient.
    const auto panoramaGround=windowGradient?ground:QStringLiteral(
        "qradialgradient(cx:0.31,cy:0.02,radius:0.65,fx:0.31,fy:0.02,stop:0 %1,stop:1 %2)")
        .arg(mix(window,accent,.072).name(),window.name());
    tokens.append({QStringLiteral("{studioGround}"),panoramaGround});
    for (const auto& [name, color] : colors) tokens.append({QStringLiteral("{%1}").arg(QLatin1String(name)), color.name()});
    std::stable_sort(tokens.begin(), tokens.end(), [](const auto& left, const auto& right) { return left.first.size() > right.first.size(); });
    return tokens;
}
QString styleSheet() {
    QString sheet = QStringLiteral(R"(
        QWidget { color: {text}; }
        QWidget:disabled { color: {textOff}; }
        QMainWindow { background: {studioGround}; }
        QDialog { background: {ground}; }
        QWidget#settings-nav { background: {header}; }
        QToolTip { background: {raised}; color: {text}; border: 1px solid {lineStrong}; border-radius: 9px; padding: 10px 13px; font-size: 12px; }
        QLabel { background: transparent; }
        QLabel[role="t2"] { color: {text2}; }
        QLabel[role="t3"] { color: {text3}; }
        QLabel[role="small"], QLabel[role="hint"], QLabel[role="lbl"] { color: {text2}; }
        QLabel[role="small3"], QLabel[role="cap"] { color: {text3}; }
        QLabel[role="danger"] { color: {danger}; }
        QLabel[role="warn"] { color: {warn}; }
        QLabel[role="warnText"] { color: {warnText}; }
        QLabel:disabled { color: {textOff}; }
        QFrame[card="true"] { background: {surface}; border: 1px solid {line}; border-radius: 16px; }
        QFrame[card="well"] { background: {field}; border: 1px solid {line}; border-radius: 8px; }
        QFrame[card="panel"] { background: {header}; border: 1px solid {line}; border-radius: 8px; }
        QFrame[card="bar"] { background: {raised}; border: 1px solid {lineHover}; border-radius: 12px; }
        QFrame[banner="ok"] { background: {liveBg}; border: 1px solid {liveLine}; border-radius: 8px; }
        QFrame[banner="info"] { background: {infoSoft}; border: 1px solid {infoLine}; border-radius: 8px; }
        QFrame[banner="warn"] { background: {warnBg}; border: 1px solid {warnLine}; border-radius: 8px; }
        QFrame[banner="err"] { background: {dangerBg}; border: 1px solid {dangerLine}; border-radius: 8px; }
        QFrame[line="h"] { background: {line}; border: none; max-height: 1px; min-height: 1px; }
        QFrame[line="v"] { background: {line}; border: none; max-width: 1px; min-width: 1px; }
        QSplitter#library-split::handle { background: transparent; }
        QSplitter#library-split::handle:hover { background: {accent}; }
        QFrame#strip { background: qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 {header},stop:0.6 {rail},stop:1 {window}); border: none; border-bottom: 1px solid {line}; }
        QFrame#sidebar { background: qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 {header},stop:0.6 {window},stop:1 {field}); border: none; border-right: 1px solid {line}; }
        QFrame#savebar { background: {surface}; border: none; border-top: 1px solid {lineHover}; }
        QLineEdit, QComboBox, QAbstractSpinBox { background: {field}; border: 1px solid {lineStrong}; border-radius: 10px; padding: 0 10px; min-height: 30px; selection-background-color: {highlight}; selection-color: {text}; }
        QLineEdit:hover, QComboBox:hover, QAbstractSpinBox:hover { border-color: {control}; }
        QLineEdit:focus, QComboBox:focus, QAbstractSpinBox:focus { border: 2px solid {accent}; padding: 0 9px; }
        QLineEdit:disabled, QComboBox:disabled, QAbstractSpinBox:disabled { background: {header}; border-color: {lineSoft}; color: {textOff}; }
        QLineEdit[bare="true"], QLineEdit[bare="true"]:focus, QLineEdit[bare="true"]:hover { background: transparent; border: none; padding: 0; min-height: 0; }
        QKeySequenceEdit > QLineEdit { min-width: 140px; }
        QComboBox::drop-down { width: 28px; border: none; }
        QComboBox::down-arrow { image: none; }
        QComboBox QAbstractItemView { background: {raised}; border: 1px solid {lineStrong}; padding: 4px; outline: 0; selection-background-color: {selected}; selection-color: {text}; }
        QComboBox QAbstractItemView::item { min-height: 30px; padding: 0 8px; border-radius: 5px; }
        QComboBox QAbstractItemView::item:selected { background: {selected}; }
        QMenu { background: {raised}; border: 1px solid {lineStrong}; border-radius: 8px; padding: 4px; }
        QMenu::item { padding: 6px 28px 6px 10px; border-radius: 5px; background: transparent; }
        QMenu::item:selected { background: {selected}; }
        QMenu::item:disabled { color: {textOff}; }
        QMenu::item[danger="true"] { color: {danger}; }
        QMenu::separator { height: 1px; background: {line}; margin: 4px 6px; }
        QMenu::icon { padding-left: 8px; }
        QMenu::indicator { width: 0; }
        QScrollArea { background: transparent; border: none; }
        QScrollArea > QWidget > QWidget { background: transparent; }
        QAbstractItemView { background: transparent; border: none; outline: 0; }
        QScrollBar:vertical { background: transparent; width: 10px; margin: 2px 3px 2px 3px; }
        QScrollBar::handle:vertical { background: {lineStrong}; min-height: 30px; border-radius: 2px; }
        QScrollBar::handle:vertical:hover { background: {lineHover}; }
        QScrollBar:horizontal { background: {raised}; height: 8px; margin: 0; border-radius: 4px; }
        QScrollBar::handle:horizontal { background: {lineStrong}; min-width: 30px; border-radius: 3px; margin: 1px; }
        QScrollBar::handle:horizontal:hover { background: {lineHover}; }
        QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
        QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
        QSlider { min-height: 16px; }
        QSlider::groove:horizontal { height: 4px; background: {lineStrong}; border-radius: 2px; }
        QSlider::sub-page:horizontal { background: {accent}; border-radius: 2px; }
        QSlider::handle:horizontal { width: 10px; height: 10px; margin: -5px 0; border-radius: 7px; background: {text}; border: 2px solid {window}; }
        QSlider::handle:horizontal:focus { border-color: {info}; }
        QSlider::sub-page:horizontal:disabled, QSlider::handle:horizontal:disabled { background: {textOff}; }
    )");
    return themed(sheet);
}
void applyPalette(QApplication& application) {
    QPalette palette;
    palette.setColor(QPalette::Window, tk::window); palette.setColor(QPalette::WindowText, tk::text);
    palette.setColor(QPalette::Base, tk::field); palette.setColor(QPalette::AlternateBase, tk::surface);
    palette.setColor(QPalette::Text, tk::text); palette.setColor(QPalette::Button, tk::raised);
    palette.setColor(QPalette::ButtonText, tk::text); palette.setColor(QPalette::Highlight, tk::highlight);
    palette.setColor(QPalette::HighlightedText, tk::text); palette.setColor(QPalette::PlaceholderText, tk::text3);
    palette.setColor(QPalette::ToolTipBase, tk::raised); palette.setColor(QPalette::ToolTipText, tk::text);
    palette.setColor(QPalette::Disabled, QPalette::Text, tk::textOff); palette.setColor(QPalette::Disabled, QPalette::WindowText, tk::textOff);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, tk::textOff);
    application.setPalette(palette);
}
}
QBrush accentBrush(const QRectF& box) {
    if (!tk::accentGradient) return tk::accent;
    const auto line = gradientLine(box, 0); QLinearGradient gradient(line.p1(), line.p2());
    gradient.setColorAt(0, tk::accent); gradient.setColorAt(1, tk::accentEnd); return gradient;
}
ThemeColors darkTheme(ThemeColors colors) {
    const auto atMost = [](QColor color, double lightness) { return color.lightnessF() > lightness ? QColor::fromHslF(color.hslHueF(), color.hslSaturationF(), lightness).toRgb() : color; };
    const auto atLeast = [](QColor color, double lightness) { return color.lightnessF() < lightness ? QColor::fromHslF(color.hslHueF(), color.hslSaturationF(), lightness).toRgb() : color; };
    colors.background = atMost(colors.background, 0.22); colors.windowEnd = atMost(colors.windowEnd, 0.22); colors.text = atLeast(colors.text, 0.72);
    colors.angle = ((colors.angle % 360) + 360) % 360;
    return colors;
}
ThemeColors themeFromSettings(const ThemeSettings& settings) {
    ThemeColors colors; const auto read = [](const QString& name, const QColor& fallback) { const QColor color(name); return name.isEmpty() || !color.isValid() ? fallback : color; };
    colors.background = read(settings.background, colors.background); colors.accent = read(settings.accent, colors.accent); colors.text = read(settings.text, colors.text);
    colors.windowEnd = read(settings.windowEnd, colors.background); colors.accentEnd = read(settings.accentEnd, colors.accent);
    colors.windowGradient = settings.windowGradient; colors.accentGradient = settings.accentGradient; colors.angle = settings.angle;
    colors.base = settings.base>=0 && settings.base<=2 ? settings.base : impliedBase(colors.background);
    return darkTheme(colors);
}
ThemeSettings themeSettings(const ThemeColors& colors) {
    ThemeSettings settings; if (colors == ThemeColors{}) return settings;
    const auto name = [](const QColor& color) { return color.name().toUpper(); };
    settings.background = name(colors.background); settings.accent = name(colors.accent); settings.text = name(colors.text);
    settings.windowGradient = colors.windowGradient; settings.accentGradient = colors.accentGradient; settings.angle = colors.angle;
    if (colors.base!=impliedBase(colors.background)) settings.base=colors.base;
    if (colors.windowGradient) settings.windowEnd = name(colors.windowEnd);
    if (colors.accentGradient) settings.accentEnd = name(colors.accentEnd);
    return settings;
}
// clipsapp-theme-0F0B17-A98BFF-EEEAF7-1C1030-D48BFF-135: background, accent, text, the second color of
// each gradient ("0" without one), and the angle of the background's. One word, which survives a chat.
QString themeCode(const ThemeColors& colors) {
    const auto hex = [](const QColor& color) { return color.name().mid(1).toUpper(); };
    auto code = QStringLiteral("clipsapp-theme-%1-%2-%3-%4-%5-%6").arg(hex(colors.background), hex(colors.accent), hex(colors.text),
        colors.windowGradient ? hex(colors.windowEnd) : QStringLiteral("0"), colors.accentGradient ? hex(colors.accentEnd) : QStringLiteral("0")).arg(colors.angle);
    if (colors.base!=impliedBase(colors.background)) code+=QStringLiteral("-S%1").arg(colors.base);
    return code;
}
bool readThemeCode(const QString& text, ThemeColors& colors) {
    // Panorama 05 places the accent gradient first. Native codes also carry
    // the direction of the background gradient and remain lossless.
    static const QRegularExpression compact(QStringLiteral("^CLIPS1-([012])-([0-9a-f]{6})-([0-9a-f]{6})-([0-9a-f]{6})-([0-9a-f]{6}|0)-([0-9a-f]{6}|0)$"),QRegularExpression::CaseInsensitiveOption);
    if(const auto match=compact.match(text.trimmed());match.hasMatch()){
        const auto expanded=QStringLiteral("clipsapp-theme-%1-%2-%3-%4-%5-%6-S%7").arg(
            match.captured(2),match.captured(3),match.captured(4),match.captured(6),match.captured(5)).arg(ThemeColors{}.angle).arg(match.captured(1));
        return readThemeCode(expanded,colors);
    }
    static const QRegularExpression code(QStringLiteral("clipsapp-theme-([0-9a-f]{6})-([0-9a-f]{6})-([0-9a-f]{6})-([0-9a-f]{6}|0)-([0-9a-f]{6}|0)-(\\d{1,3})(?:-S([012]))?"), QRegularExpression::CaseInsensitiveOption);
    const auto match = code.match(text); if (!match.hasMatch()) return false;
    ThemeColors read; const auto color = [&match](int index) { return QColor(QLatin1Char('#') + match.captured(index)); };
    read.background = color(1); read.accent = color(2); read.text = color(3);
    read.windowGradient = match.captured(4) != QLatin1String("0"); read.windowEnd = read.windowGradient ? color(4) : read.background;
    read.accentGradient = match.captured(5) != QLatin1String("0"); read.accentEnd = read.accentGradient ? color(5) : read.accent;
    read.angle = match.captured(6).toInt() % 360;
    read.base = match.capturedStart(7)>=0 ? match.captured(7).toInt() : impliedBase(read.background);
    colors = darkTheme(read); return true;
}
QString writeThemeIcon(const QString& directory) {
    QDir folder(directory);
    for (const auto& old : folder.entryList({QStringLiteral("Clipsapp-*.ico")}, QDir::Files)) folder.remove(old);
    if (tk::accent == ThemeColors{}.accent && !tk::accentGradient) return {};
    // An .ico made of PNG images, one per size Windows asks for, from the taskbar to large icons.
    QList<QByteArray> images; const QList<int> sizes{16, 20, 24, 32, 40, 48, 64, 256};
    for (const int size : sizes) {
        QImage image(size, size, QImage::Format_ARGB32_Premultiplied); image.fill(Qt::transparent);
        { QPainter painter(&image); paintLogo(painter, QRectF(0, 0, size, size)); }
        QByteArray png; QBuffer buffer(&png); buffer.open(QIODevice::WriteOnly); image.save(&buffer, "PNG"); images.append(png);
    }
    QByteArray ico; QDataStream out(&ico, QIODevice::WriteOnly); out.setByteOrder(QDataStream::LittleEndian);
    out << quint16(0) << quint16(1) << quint16(images.size());
    quint32 offset = 6 + 16 * quint32(images.size());
    for (int index = 0; index < images.size(); ++index) {
        const int size = sizes[index];
        out << quint8(size >= 256 ? 0 : size) << quint8(size >= 256 ? 0 : size) << quint8(0) << quint8(0) << quint16(1) << quint16(32) << quint32(images[index].size()) << offset;
        offset += quint32(images[index].size());
    }
    for (const auto& image : images) out.writeRawData(image.constData(), int(image.size()));
    // Named after its colors: Windows keeps icons by file, a new name shows the new one at once.
    const auto path = folder.filePath(QStringLiteral("Clipsapp-%1.ico").arg(QString::fromLatin1(QCryptographicHash::hash(themeCode(ThemeColors{tk::window, tk::accent, tk::text, tk::windowGradient, tk::windowEnd, tk::accentGradient, tk::accentEnd, tk::gradientAngle}).toUtf8(), QCryptographicHash::Sha1).toHex().left(10))));
    QFile file(path); if (!folder.mkpath(QStringLiteral(".")) || !file.open(QIODevice::WriteOnly) || file.write(ico) != ico.size()) return {};
    return path;
}
void applyShellPalette(const ThemeColors& colors) {
    // Native dialogs, the application icon and the tray share the saved colors.
    // QML controls have their own palette, focus rules and tooltip host.
    derive(colors);
    if (auto* app=qobject_cast<QApplication*>(QCoreApplication::instance())) applyPalette(*app);
}
void applyColors(const ThemeColors& colors) {
    // Writing the style sheet again draws every window again: only when the theme changes.
    static ThemeColors applied; static bool any = false;
    auto* application = qobject_cast<QApplication*>(QCoreApplication::instance());
    if (any && applied == colors && application && !application->styleSheet().isEmpty()) return;
    applied = colors; any = true;
    derive(colors);
    if (!application) return;
    applyPalette(*application); application->setStyleSheet(styleSheet());
    // What draws itself reads the colors when it paints: it only needs to be painted again. What was
    // written with the tokens of the theme is written again with its new colors.
    for (auto* widget : QApplication::allWidgets()) {
        if (const auto sheet = widget->property("themedSheet"); sheet.isValid()) widget->setStyleSheet(themed(sheet.toString()));
        if (const auto text = widget->property("themedText"); text.isValid()) if (auto* label = qobject_cast<QLabel*>(widget)) label->setText(themed(text.toString()));
        if (const auto tip = widget->property("themedToolTip"); tip.isValid()) widget->setToolTip(themed(tip.toString()));
        widget->update();
    }
}
QString themed(QString text) {
    if (!text.contains(QLatin1Char('{'))) return text;
    for (const auto& [token, value] : themeTokens()) text.replace(token, value);
    return text;
}
void setThemedStyleSheet(QWidget* widget, const QString& sheet) { widget->setProperty("themedSheet", sheet); widget->setStyleSheet(themed(sheet)); }
void setThemedText(QLabel* label, const QString& text) { label->setProperty("themedText", text); label->setText(themed(text)); }
void setThemedToolTip(QWidget* widget, const QString& tip) { widget->setProperty("themedToolTip", tip); widget->setToolTip(themed(tip)); }
namespace {
// Buttons, tabs, tiles and switches answer the mouse alone: they never take the focus, so Espace or
// Entrée never press the one clicked last, and the keys stay with what they are meant for (Espace
// plays the clip in the editor). Entrée still answers the button a dialog marks as its default.
// A click on a button ends the typing in a field, as a click that took the focus used to.
class MouseOnlyButtons final : public QObject {
public:
    using QObject::QObject;
protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Polish) { if (auto* button = qobject_cast<QAbstractButton*>(watched)) button->setFocusPolicy(Qt::NoFocus); }
        else if (event->type() == QEvent::MouseButtonPress) {
            auto* button = qobject_cast<QAbstractButton*>(watched); auto* typing = QApplication::focusWidget();
            if (button && typing && typing != button && !typing->isAncestorOf(button) && typing->window() == button->window() && (qobject_cast<QLineEdit*>(typing) || qobject_cast<QAbstractSpinBox*>(typing))) typing->clearFocus();
        }
        return QObject::eventFilter(watched, event);
    }
};
}
namespace {
QString escaped(const QString& text) { return text.toHtmlEscaped(); }
// The keys of a shortcut, each on its own cap: « Ctrl + Z », « Ctrl Alt F10 », or one key whose name is two words.
QString keyCaps(const QString& keys) {
    static const QRegularExpression modifiers(QStringLiteral("^(Ctrl|Alt|Maj|Shift|Win)( (Ctrl|Alt|Maj|Shift|Win))* \\S+$"));
    const auto parts = keys.contains(QLatin1Char('+')) && keys.size() > 1 ? keys.split(QRegularExpression(QStringLiteral("\\s*\\+\\s*")), Qt::SkipEmptyParts) : modifiers.match(keys).hasMatch() ? keys.split(QLatin1Char(' '), Qt::SkipEmptyParts) : QStringList{keys};
    QString html; for (const auto& key : parts) html += QStringLiteral("&nbsp;<span style='background-color:{press}; color:{text}; font-size:11px; font-weight:600'>&nbsp;%1&nbsp;</span>").arg(escaped(key.trimmed()));
    return html;
}
// Shows every tip in the shape of tip(), whatever the widget was given.
class TipFilter final : public QObject {
public:
    using QObject::QObject;
protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::ToolTip || !watched->isWidgetType()) return false;
        auto* widget = static_cast<QWidget*>(watched); const auto text = widget->toolTip(); if (text.isEmpty()) return false;
        QToolTip::showText(static_cast<QHelpEvent*>(event)->globalPos(), shownTip(text), widget); return true;
    }
};
}
QString tip(const QString& title, const QString& text, const QList<TipLine>& lines, const QString& keys, const QString& note) {
    QString html; bool first = true;
    const auto margin = [&first](int px) { const auto top = first ? 0 : px; first = false; return top; };
    if (!title.isEmpty() || !keys.isEmpty()) html += QStringLiteral("<p style='margin:%1px 0 0 0; white-space:nowrap'><span style='font-weight:600'>%2</span>%3</p>").arg(margin(0)).arg(escaped(title), keys.isEmpty() ? QString() : QStringLiteral("&nbsp;") + keyCaps(keys));
    if (!text.isEmpty()) html += QStringLiteral("<p style='margin:%1px 0 0 0; color:{text2}'>%2</p>").arg(margin(5)).arg(escaped(text));
    if (!lines.isEmpty()) {
        // Each value on its line: its name, which never breaks, then what it does. A long line is given a width to fold in.
        int longest = 0; for (const auto& line : lines) longest = std::max<int>(longest, int(line.name.size() + line.text.size()));
        html += QStringLiteral("<table cellspacing='0' cellpadding='0' style='margin-top:%1px'%2>").arg(margin(7)).arg(longest > 58 ? QStringLiteral(" width='400'") : QString());
        for (const auto& line : lines) html += QStringLiteral("<tr><td style='padding:2px 14px 2px 0'><b>%1</b></td><td style='padding:2px 0 2px 0; color:{text2}'>%2</td></tr>").arg(escaped(line.name).replace(QLatin1Char(' '), QStringLiteral("&nbsp;")), escaped(line.text));
        html += QStringLiteral("</table>");
    }
    if (!note.isEmpty()) html += QStringLiteral("<p style='margin:%1px 0 0 0; color:{text3}'>%2</p>").arg(margin(7)).arg(escaped(note));
    // A name and its key stay on one line. A sentence without values under it is given a width of its own to fold in:
    // left to itself, the tip would fold it into a narrow column.
    const int longest = int(std::max(text.size(), note.size()));
    if (lines.isEmpty() && longest > 40) html = QStringLiteral("<table cellspacing='0' cellpadding='0' width='%1'><tr><td>%2</td></tr></table>").arg(std::min(380, longest * 6 + 12)).arg(html);
    return QStringLiteral("<qt>") + html + QStringLiteral("</qt>");
}
QString shownTip(const QString& text) {
    if (text.startsWith(QLatin1Char('<'))) return themed(text);
    // « Nom (Touche) »: what stands between the brackets at the end is a key when it is short.
    static const QRegularExpression keyed(QStringLiteral("^(.+) \\(([^()]{1,20})\\)$"));
    if (const auto match = keyed.match(text); match.hasMatch() && !text.contains(QLatin1Char('\n'))) return themed(tip(match.captured(1), {}, {}, match.captured(2)));
    // A few words are a name; a sentence is read as one.
    return themed(text.size() <= 44 && !text.contains(QLatin1Char('\n')) ? tip(text) : tip({}, text));
}
void applyTheme(QApplication& application) {
    static QPointer<QObject> mouseOnly; if (!mouseOnly) { mouseOnly = new MouseOnlyButtons(&application); application.installEventFilter(mouseOnly); }
    static QPointer<QObject> tips; if (!tips) { tips = new TipFilter(&application); application.installEventFilter(tips); }
    application.setStyle("Fusion");
    QFont font;
#ifdef Q_OS_WIN
    font.setFamilies({QStringLiteral("Segoe UI Variable Text"), QStringLiteral("Segoe UI")});
#else
    font.setFamilies({QStringLiteral("Noto Sans"), QStringLiteral("sans-serif")});
#endif
    font.setPixelSize(13); application.setFont(font);
    applyColors(ThemeColors{});
}
}
