#include "input.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace aethergl {
void InputMap::bindKey(std::string action,int virtualKey){
    if(action.empty())throw std::invalid_argument("input action name cannot be empty");
    if(virtualKey<0||virtualKey>255)throw std::out_of_range("virtual key code must be in [0,255]");
    auto& list=bindings[std::move(action)];const Binding next{false,virtualKey,1};for(const auto& item:list)if(item.mouse==next.mouse&&item.code==next.code&&item.scale==next.scale)return;list.push_back(next);
}
void InputMap::bindAxis(std::string action,int negativeKey,int positiveKey){
    if(action.empty())throw std::invalid_argument("input action name cannot be empty");
    if(negativeKey<0||negativeKey>255||positiveKey<0||positiveKey>255)throw std::out_of_range("virtual key code must be in [0,255]");
    if(negativeKey==positiveKey)throw std::invalid_argument("axis keys must be different");
    auto& list=bindings[std::move(action)];const Binding negative{false,negativeKey,-1},positive{false,positiveKey,1};
    for(const auto& next:{negative,positive}){bool exists=false;for(const auto& item:list)if(!item.mouse&&item.code==next.code&&item.scale==next.scale){exists=true;break;}if(!exists)list.push_back(next);}
}
void InputMap::bindMouseButton(std::string action,MouseButton button){
    if(action.empty())throw std::invalid_argument("input action name cannot be empty");
    const int code=static_cast<int>(button);if(code<0||code>2)throw std::out_of_range("invalid mouse button");
    auto& list=bindings[std::move(action)];const Binding next{true,code,1};for(const auto& item:list)if(item.mouse==next.mouse&&item.code==next.code&&item.scale==next.scale)return;list.push_back(next);
}
bool InputMap::unbind(std::string_view action){return bindings.erase(std::string(action))!=0;}
void InputMap::clear(){bindings.clear();}
bool InputMap::query(std::string_view action,const Window& window,int state)const{
    return query(action,window.inputSnapshot(),state);
}
bool InputMap::query(std::string_view action,const InputSnapshot& input,int state)const{
    const auto found=bindings.find(std::string(action));if(found==bindings.end())return false;
    for(const auto& binding:found->second){const auto index=static_cast<std::size_t>(binding.code);bool active=false;if(binding.mouse)active=state==0?input.mouseDown[index]:(state==1?input.mousePressed[index]:input.mouseReleased[index]);else active=state==0?input.keysDown[index]:(state==1?input.keysPressed[index]:input.keysReleased[index]);if(active)return true;}return false;
}
bool InputMap::down(std::string_view action,const Window& window)const{return query(action,window,0);}
bool InputMap::down(std::string_view action,const InputSnapshot& input)const{return query(action,input,0);}
bool InputMap::pressed(std::string_view action,const Window& window)const{return query(action,window,1);}
bool InputMap::pressed(std::string_view action,const InputSnapshot& input)const{return query(action,input,1);}
bool InputMap::released(std::string_view action,const Window& window)const{return query(action,window,2);}
bool InputMap::released(std::string_view action,const InputSnapshot& input)const{return query(action,input,2);}
float InputMap::axis(std::string_view action,const Window& window)const{return axis(action,window.inputSnapshot());}
float InputMap::axis(std::string_view action,const InputSnapshot& input)const{const auto found=bindings.find(std::string(action));if(found==bindings.end())return 0;float result=0;for(const auto& binding:found->second){const auto index=static_cast<std::size_t>(binding.code);if(binding.mouse?input.mouseDown[index]:input.keysDown[index])result+=binding.scale;}return std::clamp(result,-1.0f,1.0f);}
}
