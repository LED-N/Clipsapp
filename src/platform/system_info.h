#pragma once
#include <QList>
#include <QStringList>
namespace clipsapp {
// A screen as a diagnostic describes it: its size, its frequency, the card it is plugged into.
// "handle" is the one of windowsMonitors.
struct ScreenFacts { void* handle = nullptr; QString name, adapter; int width = 0, height = 0, hertz = 0; bool primary = false, hdr = false; };
QList<ScreenFacts> screenFacts();
// The power of the PC: on its battery, the saver of Windows on, and the whole in words.
struct PowerFacts { bool onBattery = false, saver = false; QString description; };
PowerFacts powerFacts();
// Processor, memory, power and the settings of Windows that weigh on a capture: one line each.
QStringList machineDescription();
// The other programs that record or broadcast the screen and run now, by the name users know them by.
QStringList otherRecorders();
// What a diagnostic says about the machine: the system, the graphics cards with their driver, the media libraries.
QString systemDescription();
QStringList graphicsAdapters();
QString mediaLibraries();
// The memory installed in the PC, in bytes; 0 if unknown.
qint64 physicalMemoryBytes();
// Whether the drive holding this folder is a hard drive (1), not one (0), or cannot be told (-1).
int rotationalDrive(const QString& folder);
}
