#pragma once

#include <aethergl/window.hpp>

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aethergl {

class InputMap {
public:
    void bindKey(std::string action,int virtualKey);
    void bindAxis(std::string action,int negativeKey,int positiveKey);
    void bindMouseButton(std::string action,MouseButton button=MouseButton::Left);
    bool unbind(std::string_view action);
    void clear();
    bool down(std::string_view action,const Window& window) const;
    bool down(std::string_view action,const InputSnapshot& input) const;
    bool pressed(std::string_view action,const Window& window) const;
    bool pressed(std::string_view action,const InputSnapshot& input) const;
    bool released(std::string_view action,const Window& window) const;
    bool released(std::string_view action,const InputSnapshot& input) const;
    float axis(std::string_view action,const Window& window) const;
    float axis(std::string_view action,const InputSnapshot& input) const;
    float value(std::string_view action,const Window& window) const{return axis(action,window);}
private:
    struct Binding { bool mouse=false;int code=0;float scale=1; };
    std::unordered_map<std::string,std::vector<Binding>> bindings;
    bool query(std::string_view action,const Window& window,int state) const;
    bool query(std::string_view action,const InputSnapshot& input,int state) const;
};

} // namespace aethergl
