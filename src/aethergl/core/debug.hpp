#pragma once

#include <cstdint>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace aethergl {

enum class DiagnosticSeverity { Info, Warning, Error };

struct RenderDiagnostic {
    std::uint64_t sequence=0;
    DiagnosticSeverity severity=DiagnosticSeverity::Info;
    std::string subsystem;
    std::string message;
};

struct RenderStatistics {
    std::uint64_t drawCalls=0;
    std::uint64_t submittedTriangles=0;
    std::uint64_t rasterizedFragments=0;
    std::uint64_t depthRejectedFragments=0;
    std::uint64_t culledTriangles=0;
    std::uint64_t culledObjects=0;
    std::uint64_t queueFlushes=0;
};

class RenderDebug {
public:
    bool enabled=true;
    std::size_t messageLimit=256;
    RenderStatistics statistics{};
    std::vector<RenderDiagnostic> messages;
    std::function<void(const RenderDiagnostic&)> callback;

    void log(DiagnosticSeverity severity,std::string subsystem,std::string message);
    void info(std::string subsystem,std::string message);
    void warning(std::string subsystem,std::string message);
    void error(std::string subsystem,std::string message);
    void clearMessages();
    void resetStatistics();

private:
    std::uint64_t nextSequence=1;
};

} // namespace aethergl
