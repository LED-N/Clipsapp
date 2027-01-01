#pragma once
#include <QImage>
#include <QRect>
#include <QString>
#include <memory>
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Texture2D;
namespace clipsapp {
// A screen read through DXGI Desktop Duplication, for the systems where Windows Graphics Capture cannot
// go without its yellow border (Windows 10). The images are upright, in BGRA, on the device given,
// whichever graphics card the screen is plugged into.
class DesktopDuplication {
public:
    enum class Step {
        Image,   // image() holds a new picture.
        Same,    // Nothing changed on the screen.
        Waiting  // Windows holds the screen back for now (a change of mode, the secure desktop).
    };
    // Throws when this screen cannot be read this way. `testRotation`, for the probe, treats the screen as
    // turned by that DXGI_MODE_ROTATION.
    DesktopDuplication(ID3D11Device* device, void* monitor, bool cursor, int testRotation = 0);
    ~DesktopDuplication();
    // Never waits. Called from one thread, the one that uses the device.
    Step next();
    // The latest picture; empty until the first one. Stays valid until the next call of next().
    ID3D11Texture2D* image() const;
    struct Impl;
private:
    std::unique_ptr<Impl> m_impl;
};
// One picture of a screen. A screen this program is already reading gives its latest image, Windows
// allowing a program only one reading of each screen.
QImage duplicatedScreenImage(void* monitor, bool cursor, QString& error);
// A texture read back into the processor, `size` pixels from its corner.
QImage textureImage(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Texture2D* texture, QSize size);
// What can be seen of a window on a screen, counted from the corner of that screen; empty when nothing is.
QRect windowOnScreen(const QRect& window, const QRect& screen);
}
