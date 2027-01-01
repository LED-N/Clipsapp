#pragma once
#include <QJsonObject>
#include <memory>
namespace clipsapp {
// All values are percentages of a single hardware engine, never of the entire GPU.
struct EncoderShare {
    double app = 0, discord = 0, other = 0, unknown = 0;
    void add(double percent, bool ours, const QString& executable);
    QJsonObject json() const;
};
class PerfMeter {
public:
    PerfMeter();
    ~PerfMeter();
    QJsonObject sample();
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
}
