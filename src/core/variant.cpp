#include "variant.h"
#include <atomic>
namespace clipsapp {
#ifdef CLIPSAPP_LAB
constexpr bool built = true;
#else
constexpr bool built = false;
#endif
namespace { std::atomic_bool trial{built}; }
bool lab() { return trial; }
void setLab(bool on) { trial = on; }
bool labBuild() { return built; }
QString appName() { return built ? QStringLiteral("Clipsapp Lab") : QStringLiteral("Clipsapp"); }
QString appKey() { return built ? QStringLiteral("ClipsappLab") : QStringLiteral("Clipsapp"); }
}
