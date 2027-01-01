#pragma once
#include "capture/replay_engine.h"

namespace clipsapp {
QString diagnosticReport(const AppConfig& config,const ReplayEngine& replay,const MachineLoad& load,
                         const QString& error,int* count=nullptr);
}
