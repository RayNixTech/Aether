#include "debug.hpp"

#include <algorithm>

namespace aethergl {

void RenderDebug::log(DiagnosticSeverity severity,std::string subsystem,std::string message) {
    if(!enabled)return;
    RenderDiagnostic diagnostic{nextSequence++,severity,std::move(subsystem),std::move(message)};
    if(messageLimit>0) {
        if(messages.size()>=messageLimit)messages.erase(messages.begin());
        messages.push_back(diagnostic);
    }
    if(callback)callback(diagnostic);
}
void RenderDebug::info(std::string subsystem,std::string message){log(DiagnosticSeverity::Info,std::move(subsystem),std::move(message));}
void RenderDebug::warning(std::string subsystem,std::string message){log(DiagnosticSeverity::Warning,std::move(subsystem),std::move(message));}
void RenderDebug::error(std::string subsystem,std::string message){log(DiagnosticSeverity::Error,std::move(subsystem),std::move(message));}
void RenderDebug::clearMessages(){messages.clear();}
void RenderDebug::resetStatistics(){statistics={};}

} // namespace aethergl
