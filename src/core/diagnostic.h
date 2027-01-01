#pragma once
#include "capture_pace.h"
#include <QStringList>
namespace clipsapp {
// What a diagnostic knows of the machine and of the capture when it is copied, gathered in one place
// so that what looks wrong can be said in plain words at the top, before the figures and the journal.
struct DiagnosticFacts {
    // The clip as the profile asks for it, and the screen it is taken from; a screen of width 0 is unknown.
    int clipWidth = 0, clipHeight = 0, clipFps = 0;
    int screenWidth = 0, screenHeight = 0, screenHertz = 0; bool screenHdr = false, screenTarget = false;
    // The card the screen is plugged into, and the one the capture runs on; either may be empty.
    QString screenAdapter, captureAdapter;
    // The capture: its encoder, the share of images it lost since it started and why, the screen that stands in.
    QString encoder, verdict, standIn; double lostShare = 0; bool screenLost = false;
    // The machine: other recorders that run, its power, its load, the room left for the clips (-1: unknown).
    QStringList recorders; bool onBattery = false, powerSaver = false; MachineLoad load; qint64 freeBytes = -1;
};
// One sentence per thing worth looking at, the most likely cause of trouble first; empty when nothing stands out.
QStringList diagnosticFindings(const DiagnosticFacts& facts);
}
