#pragma once
#include <string_view>
#include <initializer_list>
namespace fut::input {
// Semantic names denote original Xbox inputs, not physical Vita buttons.
constexpr std::string_view VitaPromptIcon(std::string_view name,bool gameplay){
    if(name=="a")return "cross";
    if(name=="b")return "circle";
    if(name=="x")return "square";
    if(name=="y")return "triangle";
    if(name=="lt" || name=="left_trigger" || name=="l1")return "l";
    if(name=="rt" || name=="right_trigger" || name=="r1")return "r";
    if(name=="white" || name=="l2")return gameplay?"dpad_left":"select_l";
    if(name=="black" || name=="r2")return gameplay?"dpad_right":"select_r";
    if(name=="l3" || name=="left_thumb")return gameplay?"dpad_down":"";
    if(name=="r3" || name=="right_thumb")return gameplay?"dpad_up":"";
    if(name=="back")return "select";
    return name;
}
constexpr bool VitaPromptAllowed(std::string_view name){
    for(auto s:{"cross","circle","square","triangle","l","r","start","select","select_l","select_r","dpad_left","dpad_right","dpad_up","dpad_down"})
        if(name==s)return true;
    return false;
}
}
