#pragma once
#include <QString>
namespace clipsapp {
// Clipsapp Lab: the trial copy, built apart (CLIPSAPP_LAB in CMake). It carries what is being tried
// before the application has it, under its own name and with its own settings, so that it lives
// beside a Clipsapp that stays as it is. What is on trial is in the code of both; only Lab shows it.
bool lab();
// For the tests: what is on trial is checked in the build of the application itself.
void setLab(bool on);
// Whether this program was built as Clipsapp Lab, whatever a test turned on.
bool labBuild();
// « Clipsapp », or « Clipsapp Lab ».
QString appName();
// The name of what it keeps outside its folder: its settings, its shortcut, its launch with the session.
QString appKey();
}
