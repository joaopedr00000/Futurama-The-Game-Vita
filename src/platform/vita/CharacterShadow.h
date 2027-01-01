#pragma once
#include <string_view>
#include <initializer_list>
namespace fut::vita_shadow {
inline constexpr bool characterShadows=false,characterSphereMap=false;
constexpr bool Monkey(std::string_view name){
    if(name.starts_with("Hermes_Slug_Mesh")||name.starts_with("Hermes_Locker"))return true;
    for(auto key:std::initializer_list<std::string_view>{"monkey","chimp","guenter","gunther","günter","günther","gunter"}){
        if(name.size()<key.size())continue;
        size_t i=0;
        for(;i<key.size();++i){
            char c=name[i];
            if((c>='A'&&c<='Z'?c+32:c)!=key[i])break;
        }
        if(i==key.size())return true;
    }
    return false;
}
constexpr bool FixedProp(std::string_view name){
    if(Monkey(name))return true;
    for(auto part:{"Locker","locker","Cage","cage","Grate","grate","Bars","bars"}){
        const auto at=name.find(part);
        if(at==name.npos||(at&&name[at-1]!='_'&&name[at-1]!=':'))continue;
        auto tail=name.substr(at+std::string_view(part).size());
        if(tail.empty()||tail.starts_with("Shape")||tail.front()==':'||tail.front()=='_'||
           (tail.front()>='0'&&tail.front()<='9'))return true;
    }
    return false;
}

// Only dedicated shadow nodes and meshes. Avoid matching rooms, ordinary
// models, collision nodes and texture names that merely contain "shadow".
constexpr bool Mesh(std::string_view name){
    if(Monkey(name)){
        auto pos=name.find_first_of("_:");
        if(pos!=name.npos)name.remove_prefix(pos+1);
    }
    if(name=="shad"||name=="shadShape"||name=="shad:Pivot"||name.starts_with("shad:Animation"))return true;
    for(auto prefix:{"gunswitch_","Mine_","shutter_","Casing_"}){
        if(name.starts_with(prefix)){name.remove_prefix(std::string_view(prefix).size());break;}
    }
    if(!name.starts_with("shadow")&&!name.starts_with("Shadow"))return false;
    name.remove_prefix(6);
    if(name=="s"||name=="sGRP"||name=="_Anim"||name==":Pivot"||name.starts_with(":Animation"))return true;
    if(name.starts_with("Shape"))name.remove_prefix(5);
    for(char c:name)if((c<'0'||c>'9')&&c!=':')return false;
    return true;
}
constexpr bool Owl(std::string_view name){
    return name=="Owl"||name=="CharacterDef::Owl"||name=="Owl_head"||
        name=="L_wing"||name=="R_wing"||name=="Owl_headShape"||
        name=="L_wingShape"||name=="R_wingShape"||name=="eyes_blinkShape"||
        name=="ClawShape1"||name=="ClawShape2";
}
constexpr bool Trap(std::string_view name){
    return name.starts_with("Pendel")||name.starts_with("Spinner")||
           name.starts_with("Spik_")||name.starts_with("R1_spik")||
           name.starts_with("Saw_")||name.starts_with("Blade")||
           name.starts_with("R9Blade")||name.starts_with("R13Saw");
}
constexpr bool Texture(std::string_view name){
    if(name.size()<10)return false;
    const auto base=[name](size_t len){
        return name.size()>len&&(name[name.size()-len-1]=='/'||name[name.size()-len-1]=='\\');
    };
    if(base(10))name=name.substr(name.size()-10);
    else if(base(12))name=name.substr(name.size()-12);
    const std::string_view target=name.size()==10?"shadow.tga":"newshade.tga";
    if(name.size()!=target.size())return false;
    for(unsigned i=0;i<name.size();++i){
        const char c=name[i];
        if((c>='A'&&c<='Z'?c+32:c)!=target[i])return false;
    }
    return true;
}
}
