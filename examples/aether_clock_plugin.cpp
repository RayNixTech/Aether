#include <aether/aether.hpp>

class ClockPlugin final:public aether::EngineSubsystem {
public:
    std::string_view name()const noexcept override{return "clock_plugin";}
    void update(float deltaTime,aether::EngineServices&)override{elapsed+=deltaTime;}
    float elapsed=0;
};

AETHER_DEFINE_SUBSYSTEM_PLUGIN(ClockPlugin)
