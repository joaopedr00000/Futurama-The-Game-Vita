#pragma once
// Offline test driver. Never changes health, collision, script flags or completion records.
#include "core/fs/Vfs.h"
#include "platform/vita/LabControls.h"
#include "platform/vita/AsyncLog.h"
#include "platform/vita/LabPickup.h"
#include "game/app/App.h"
#include "game/app/Contexts.h"
#include "game/app/Frontend.h"
#include "game/app/Breakdown.h"
#include "game/app/MemoryCards.h"
#include "game/app/PauseMenu.h"
#include "game/object/Character.h"
#include "game/object/GenericNpc.h"
#include "game/object/Pickup.h"
#include "game/defs/Defs.h"
#include "game/level/Session.h"
#include "game/level/Stage.h"
#include "game/level/Camera.h"
#include "game/level/TriggerManager.h"
#include "game/level/ScriptTriggers.h"
#include "core/memory/MemoryManager.h"
#include "engine/ni/NiCollision.h"
#include "core/CrtString.h"
#include <psp2/kernel/processmgr.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
#include <queue>
#include <string>
#include <vector>
#include <cctype>
#include <map>
namespace fut::vita_lab {
using ni::NiPoint3;
inline float Dist(const NiPoint3& a,const NiPoint3& b){
    const float x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;
    return std::sqrt(x*x+y*y+z*z);
}
inline bool Finite(const NiPoint3& p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
inline u64 Now(){return sceKernelGetProcessTimeWide();}
class Pilot {
    std::vector<std::string> levels;
    NextLevelButton manualNext;
    LabButton manualWeapons;
    ManualControls manual;
    bool manualOnly=false;
    std::set<std::string> visited, completed, targets;
    std::string level,stage,goalName;
    std::vector<NiPoint3> route;
    size_t cursor=0;
    NiPoint3 lastPos{},goal{};
    float lastHealth=0;
    int lastLives=-1;
    unsigned retries=0;
    float closestGoal=std::numeric_limits<float>::infinity();
    u64 goalProgress=0,interactionSince=0,nextDecision=0;
    std::map<std::string,unsigned> attempts;
    std::string objectiveKind;
    script::VmAddr objectiveHandle=0;
    unsigned goalAction=255;
    u64 lastGroundCheck=0;
    bool groundAhead=true;
    unsigned failedGround=0;
    std::uintptr_t pickupTarget=0;
    unsigned pickupRetries=0;
    u64 pickupWaitSince=0;
    NiPoint3 pickupPoint{};
    std::string pickupName,pickupKey;
    std::map<std::string,u64> pickupCooldown;
    std::map<std::string,unsigned> pickupFailures;
    unsigned observedCollections=0;
    FILE* decisionFile=nullptr;
    bool routeDetour=false;
    unsigned detourAttempts=0;
    FILE* pickupFile=nullptr;
    u64 segmentSince=0,lastJump=0;
    float segmentBest=1e30f;
    unsigned segmentJumps=0;
    size_t segmentIndex=~size_t(0);
    std::map<std::string,unsigned> campaignAttempts;
    std::string pendingLevel;
    unsigned deathRetries=0;
    u64 sinceLevel=0,lastReport=0,lastMove=0,lastPlan=0,lastPulse=0,session=0;
    u64 contextSince=0;
    std::string contextName;
    bool deathScheduled=false;
    bool havePos=false,halted=false;
    bool surveyMode=false;
    using EdgeKey=std::array<int,6>;
    std::map<EdgeKey,unsigned> blockedEdges;
    u64 lastGoalRetry=0, combatSince=0, combatCooldown=0, nextCombatScan=0;
    const game::Character* combatTarget=nullptr;
    float combatHealth=0;
    unsigned combatAttempts=0;
    static EdgeKey Edge(const NiPoint3& a,const NiPoint3& b){
        auto q=[](float v){return int(std::round(std::clamp(v,-1000000.f,1000000.f)*2.f));};
        return {q(a.x),q(a.y),q(a.z),q(b.x),q(b.y),q(b.z)};
    }
    void RememberBlocked(const NiPoint3& from,const NiPoint3& to){
        const auto key=Edge(from,to);
        auto it=blockedEdges.find(key);
        if(it!=blockedEdges.end()){it->second=std::min(5u,it->second+1);}
        else if(blockedEdges.size()<512)blockedEdges.emplace(key,1);
    }
    float Penalty(const NiPoint3& from,const NiPoint3& to)const{
        if(blockedEdges.empty())return 0.f;
        const auto it=blockedEdges.find(Edge(from,to));
        return it==blockedEdges.end()?0.f:FailedEdgePenalty(it->second);
    }
    bool Fight(const game::LevelData& l,const NiPoint3& p,input::GamepadState& pad,u64 now,bool pulse){
        if(!l.player||!l.camera||!l.camera->sceneCamera||now<combatCooldown)return false;
        const auto& player=*l.player;
        if(player.firstPerson||player.OnLadder()||player.OnLedge()||!player.OnGround())return false;
        if(now>=nextCombatScan){
            nextCombatScan=now+300000;
            const game::Character* best=nullptr;float dBest=9.f;
            for(const auto* ch:l.characters){
                if(!ch||ch==&player||!ch->IsTargetable()||!ch->agent||ch->agent->target!=&player)continue;
                const auto q=ch->GetWorldPosition();if(!Finite(q)||std::fabs(q.y-p.y)>2.5f)continue;
                const float d=Dist(p,q);
                if(d<dBest&&(d<2.5f||LocalWalk(p,q))){best=ch;dBest=d;}
            }
            if(best!=combatTarget){combatTarget=best;combatSince=now;combatHealth=best?best->health:0;combatAttempts=0;}
        }
        if(!combatTarget||std::find(l.characters.begin(),l.characters.end(),combatTarget)==l.characters.end()||!combatTarget->IsTargetable()){
            combatTarget=nullptr;return false;
        }
        if(combatTarget->health<combatHealth){combatHealth=combatTarget->health;combatSince=now;}
        if(now-combatSince>6000000){combatTarget=nullptr;combatCooldown=now+5000000;return false;}
        const auto q=combatTarget->GetWorldPosition();
        const float dx=q.x-p.x,dz=q.z-p.z,length=std::hypot(dx,dz);
        if(!Finite(q)||length>10.f||std::fabs(q.y-p.y)>2.5f){combatTarget=nullptr;return false;}
        if(length>2.5f && length>0.01f){
            const auto& C=l.camera->sceneCamera->local.rotate;
            NiPoint3 A=ni::MulVector(C,NiPoint3{1,0,0}),B=ni::MulVector(C,NiPoint3{0,0,1});
            A.y=B.y=0;ni::Unitize(A);ni::Unitize(B);
            const auto stick=CameraStick(dx/length,dz/length,A.x,A.z,B.x,B.z,0.65f);
            pad.thumbLX=s16(std::clamp(stick.x,-1.f,1.f)*32767);
            pad.thumbLY=s16(std::clamp(stick.y,-1.f,1.f)*32767);
        }else{
            ApplyButton(pad,player.actions.Binding(0xF));
            if(pulse&&ApplyButton(pad,player.actions.Binding((combatAttempts++&1)?31:32)))lastPulse=now;
        }
        // Combat is an interruption, not a failed campaign objective.
        goalProgress=segmentSince=now;
        return true;
    }
    FILE* trace=nullptr;
    // Bounded A* over authored AI links; blocked segments accrue a non-negative cost.
    bool Plan(const game::LevelData& l,const NiPoint3& from,const NiPoint3& to){
        route.clear();cursor=0;
        const game::AiNet* selected=nullptr;int start=-1,end=-1;
        float best=std::numeric_limits<float>::infinity();
        for(auto& net:l.aiNets){
            if(!net || net->nodes.empty() || net->nodes.size()>20000)continue;
            int s=-1,e=-1;float ds=std::numeric_limits<float>::infinity(),de=ds;
            for(size_t i=0;i<net->nodes.size();++i){
                auto& pos=net->nodes[i].pos;if(!Finite(pos))continue;
                float x=Dist(from,pos),y=Dist(to,pos);
                if(x<ds && std::fabs(pos.y-from.y)<8.f){ds=x;s=int(i);}if(y<de && std::fabs(pos.y-to.y)<8.f){de=y;e=int(i);}
            }
            if(s>=0&&e>=0&&ds+de<best){best=ds+de;selected=net.get();start=s;end=e;}
        }
        if(!selected || best>30.f)return false;
        const auto& nodes=selected->nodes;
        using Entry=std::pair<float,int>;
        std::priority_queue<Entry,std::vector<Entry>,std::greater<Entry>> open;
        std::vector<float> cost(nodes.size(),std::numeric_limits<float>::infinity());
        std::vector<int> prev(nodes.size(),-1);
        cost[start]=0;open.push({Dist(nodes[start].pos,nodes[end].pos),start});
        unsigned expanded=0;bool reached=false;
        while(!open.empty()&&expanded<4096){
            auto [priority,i]=open.top();open.pop();
            if(priority>cost[i]+Dist(nodes[i].pos,nodes[end].pos)+0.0001f)continue;
            if(i==end){reached=true;break;}++expanded;
            for(int k=0;k<std::min(nodes[i].count,8);++k){
                const auto& link=nodes[i].links[size_t(k)];
                int j=link.node;if(j<0||size_t(j)>=nodes.size()||!Finite(nodes[j].pos))continue;
                float n=cost[i]+std::max(0.01f,Dist(nodes[i].pos,nodes[j].pos))+Penalty(nodes[i].pos,nodes[j].pos);
                if(n<cost[j]){cost[j]=n;prev[j]=i;open.push({n+Dist(nodes[j].pos,nodes[end].pos),j});}
            }
        }
        if(!reached || !std::isfinite(cost[end]))return false;
        for(int i=end;i>=0;i=prev[i]){route.push_back(nodes[i].pos);if(i==start)break;}
        std::reverse(route.begin(),route.end());route.push_back(to);
        std::fprintf(stderr,"[lab][path] net=%s nodes=%u expanded=%u cost=%.2f\n",selected->name.data(),unsigned(route.size()),expanded,cost[end]);
        return true;
    }
    std::string ItemKey(const game::Pickup& item,const std::string& stageName) const {
        // A script and a fallback referring to the same item share a key;
        // labels survive streaming/reallocation. Anonymous items use ID + position.
        if(item.label&&!item.label->empty())return stageName+"/"+*item.label;
        const auto q=item.GetWorldPosition();
        return stageName+"/"+item.def->name+"/"+std::to_string(item.id)+"/"+
            std::to_string(int(q.x))+"/"+std::to_string(int(q.z));
    }
    void FailPickup(const char* why){
        if(pickupKey.empty())return;
        auto count=++pickupFailures[pickupKey];
        pickupCooldown[pickupKey]=Now()+std::min(120u,15u*count)*1000000ull;
        if(decisionFile){std::fprintf(decisionFile,"[pickup deferred] %s reason=%s failures=%u\n",pickupKey.c_str(),why,count);std::fflush(decisionFile);}
    }
    // Test a short candidate path in the same walkable band, without altering physics.
    bool LocalWalk(const NiPoint3& from,const NiPoint3& to){
        const float dx=to.x-from.x,dz=to.z-from.z,dist=std::sqrt(dx*dx+dz*dz);
        if(dist<0.25f || dist>24.f || std::fabs(to.y-from.y)>5.f)return false;
        NiPoint3 origin{from.x,from.y+2.f,from.z};
        float reach=1.f;
        if(ni::RayCast(origin,{dx,0,dz},reach,true,3))return false;
        unsigned steps=std::max(1u,unsigned(std::ceil(dist/4.f)));
        for(unsigned i=1;i<=steps;++i){
            float f=float(i)/steps;
            NiPoint3 q{from.x+dx*f,from.y+3.f,from.z+dz*f};
            float down=8.f;
            if(!ni::RayCast(q,{0,-1,0},down,true,3))return false;
        }
        return true;
    }
    bool Detour(const NiPoint3& pos,const NiPoint3& dest){
        // Bounded local obstacle avoidance: prefer candidate with clear path,
        // not repeated blind forward movement.
        const float heading=std::atan2(dest.z-pos.z,dest.x-pos.x);
        float best=1e30f;NiPoint3 chosen{};
        for(float offset:{0.65f,-0.65f,1.2f,-1.2f,1.85f,-1.85f}){
            float angle=heading+offset;
            NiPoint3 q{pos.x+8.f*std::cos(angle),pos.y,pos.z+8.f*std::sin(angle)};
            if(!LocalWalk(pos,q))continue;
            float score=Dist(q,dest);
            if(score<best){best=score;chosen=q;}
        }
        if(best==1e30f)return false;
        route.insert(route.begin()+cursor,chosen);routeDetour=true;segmentIndex=~size_t(0);
        if(decisionFile){std::fprintf(decisionFile,"[detour] target=%s xyz=%.3f,%.3f,%.3f\n",goalName.c_str(),chosen.x,chosen.y,chosen.z);std::fflush(decisionFile);}
        return true;
    }
    bool Eligible(const game::Pickup& item,const game::Player& player) const {
        if(!item.CanCollect()||item.state==game::Pickup::kHeld)return false;
        if(item.def->IsType(0x100000)&&!player.CanTakeCharge())return false;
        if(item.def->IsType(0x400)&&player.health==player.maxHealth&&!player.HasCockpit())return false;
        return true;
    }
    NiPoint3 Approach(const NiPoint3& item,const NiPoint3& player,unsigned attempt){
        // Try different ground positions within the native horizontal pickup radius.
        // First candidate is on the player's side, subsequent ones circle the item.
        float angle=std::atan2(player.z-item.z,player.x-item.x)+float(attempt)*1.570796327f;
        NiPoint3 candidate{item.x+2.5f*std::cos(angle),item.y+0.75f,item.z+2.5f*std::sin(angle)};
        float drop=10.5f;
        if(ni::RayCast(candidate,{0,-1,0},drop,true,3))candidate.y-=drop;
        else candidate.y=item.y-3.f; // preserve destination elevation, never substitute current floor
        return candidate;
    }
    bool Choose(const game::LevelData& l,const NiPoint3& p){
        if(Now()<nextDecision)return false;
        nextDecision=Now()+350000;
        float best=std::numeric_limits<float>::infinity();std::string key;
        script::VmAddr selectedHandle=0;
        unsigned selectedAction=255;
        std::string selectedKind;
        const game::Pickup* selectedPickup=nullptr;
        std::string selectedKey;
        auto consider=[&](const NiPoint3& q,const std::string& k,float bias,script::VmAddr handle=0,const char* kind="",unsigned action=255,const game::Pickup* item=nullptr){
            std::string lower=k;for(auto& ch:lower)ch=char(std::tolower(static_cast<unsigned char>(ch)));
            if(!handle&&(lower.find("cam")!=std::string::npos||lower.find("spawn")!=std::string::npos||lower.find("respawn")!=std::string::npos))return;
            bool interactive=handle || lower.find("trigger/")==0 || lower.find("/pickup/")!=std::string::npos;
            const auto tried=attempts.find(k);if(tried!=attempts.end()&&tried->second>=3)return;
            if(!Finite(q)||targets.count(k))return;
            float dist=Dist(p,q);
            if(dist<1.25f && !interactive){targets.insert(k);return;}
            float score=dist+std::fabs(q.y-p.y)*5.f+bias+(tried==attempts.end()?0.f:45.f*tried->second);
            if(item){
                const auto* ownerStage=dynamic_cast<const game::Stage*>(item->owner);
                const auto ik=ItemKey(*item,ownerStage?ownerStage->name:stage);
                const auto cd=pickupCooldown.find(ik);if(cd!=pickupCooldown.end()&&cd->second>Now())return;
                const auto failures=pickupFailures.find(ik);
                const float horizontal=std::hypot(q.x-p.x,q.z-p.z);
                score=PickupRank(horizontal,q.y-p.y,bias<-10000.f,handle!=0,failures==pickupFailures.end()?0:failures->second);
                if(ownerStage!=l.currentStage)score+=25.f;
                if(score<best)selectedKey=ik;
            }
            if(score<best){best=score;goal=q;key=k;selectedHandle=handle;selectedAction=action;selectedKind=kind;selectedPickup=item;}
        };
        // Read-only observation of conditions the original VM actually polls.
        // Never invoke Test() here: it changes game state and pad disable counters.
        if(l.scriptTriggers&&l.player&&l.triggers){
            const auto recent=Now();
            for(const auto& holder:l.scriptTriggers->list){
                if(!holder)continue;
                const auto& t=*holder;
                if(t.state||!t.labPollCount||recent-t.labPollUs>2500000)continue;
                const auto key="script/"+std::to_string(t.vm);
                // A polled AND-group defines an actual interaction: enter its
                // spatial condition before pressing the action specified by the VM.
                if(t.kind==game::ScriptTrigger::Group && t.vtbl==0x002A24C0u){
                    const game::ScriptTrigger* volume=nullptr;
                    const game::ScriptTrigger* button=nullptr;
                    bool otherReady=true;
                    for(auto child:t.children){
                        const auto* ch=l.scriptTriggers->Get(child);
                        if(!ch){otherReady=false;continue;}
                        if(ch->kind==game::ScriptTrigger::Button)button=ch;
                        else if((ch->kind==game::ScriptTrigger::Sphere||ch->kind==game::ScriptTrigger::Box)&&ch->rec0&&ch->rec0->target==l.player)volume=ch;
                        else if(!ch->state)otherReady=false;
                    }
                    if(volume&&button&&otherReady){
                        auto q=volume->centre;
                        if(volume->rec1&&volume->rec1->target)q=l.triggers->Position(*volume->rec1);
                        float drop=8.f;auto from=q;from.y+=2.f;
                        if(ni::RayCast(from,{0,-1,0},drop,true,3))q.y=from.y-drop;
                        consider(q,key+"/script_interact",-110.f,t.vm,"script_button",l.player->actions.Binding(button->action));
                    }
                }
                if(t.kind==game::ScriptTrigger::Pickup&&t.name0){
                    const char* label=static_cast<const char*>(mem::FromVmAddr(t.name0));
                    if(!label)continue;
                    for(auto& st:l.stages)if(st&&st->IsLoaded())
                        for(auto* o=st->NextObject(nullptr);o;o=st->NextObject(o)){
                            auto* pk=dynamic_cast<const game::Pickup*>(o);
                            if(pk&&Eligible(*pk,*l.player)&&pk->label&&crt::StrICmp(pk->label->c_str(),label)==0)
                                consider(pk->GetWorldPosition(),key+"/pickup/"+label,-30000.f,t.vm,"collect",255,pk);
                        }
                }else if((t.kind==game::ScriptTrigger::Sphere||t.kind==game::ScriptTrigger::Box)&&t.rec0&&t.rec0->target==l.player){
                    auto q=t.centre;
                    if(t.rec1&&t.rec1->target)q=l.triggers->Position(*t.rec1);
                    // Script centre uses body height; prefer a nearby walkable ground point.
                    float drop=8.f;auto from=q;from.y+=2.f;
                    if(ni::RayCast(from,{0,-1,0},drop,true,3))q.y=from.y-drop;
                    consider(q,key+"/volume/"+(t.rec1?t.rec1->name:"fixed"),-35.f,t.vm,"volume");
                }else if(t.kind==game::ScriptTrigger::Health||t.kind==game::ScriptTrigger::Destructable){
                    if(t.rec0&&t.rec0->target){
                        auto q=l.triggers->Position(*t.rec0);
                        consider(q,key+"/attack/"+t.rec0->name,-65.f,t.vm,"attack");
                    }
                }
            }
        }
        for(auto& st:l.stages)if(st&&st->IsLoaded()){
            for(auto& wp:st->waypoints)consider(wp.position,st->name+"/"+wp.name,st.get()==l.currentStage?0.f:15.f);
            for(auto* obj=st->NextObject(nullptr);obj;obj=st->NextObject(obj)){
                auto* pickup=dynamic_cast<const game::Pickup*>(obj);
                if(!pickup||!l.player||!Eligible(*pickup,*l.player))continue;
                const std::string name=pickup->def?pickup->def->name:"pickup";
                const auto point=pickup->GetWorldPosition();
                std::string low=name;for(auto& ch:low)ch=char(std::tolower(static_cast<unsigned char>(ch)));
                const bool tool=low=="drill"||low=="cup"||low=="bucket"||low=="book"||low=="cog"||
                    low=="calculator"||low=="hairdryer"||low=="fireextinguisher"||low=="pogostick"||low=="pairofpliers"||low=="jack";
                const bool required=low.find("hammer")!=std::string::npos||low.find("tool")!=std::string::npos||low.find("key")!=std::string::npos||tool;
                const float bias=required?-12000.f:(low.find("nibbler")!=std::string::npos?-600.f:-100.f);
                consider(point,st->name+"/pickup/"+name+"/"+std::to_string(pickup->id)+"/"+std::to_string(reinterpret_cast<std::uintptr_t>(pickup)),
                    bias+(st.get()==l.currentStage?0.f:40.f),0,"collect",255,pickup);
            }
        }
        if(l.triggers)for(auto& rec:l.triggers->records){
            if(!rec||!rec->target||(rec->kind!=3&&rec->kind!=4&&rec->kind!=6))continue;
            std::string name=rec->name;
            for(auto& ch:name)ch=char(std::tolower(static_cast<unsigned char>(ch)));
            if(name.find("exit")!=std::string::npos||name.find("end")!=std::string::npos||name.find("switch")!=std::string::npos||
                name.find("button")!=std::string::npos||name.find("hammer")!=std::string::npos||name.find("door")!=std::string::npos||name.find("locker")!=std::string::npos||name.find("tool")!=std::string::npos||name.find("key")!=std::string::npos||name.find("fan")!=std::string::npos||name.find("rack")!=std::string::npos||name.find("lift")!=std::string::npos||name.find("elevator")!=std::string::npos||name.find("shutter")!=std::string::npos||name.find("fridge")!=std::string::npos||name.find("grate")!=std::string::npos||name.find("glass")!=std::string::npos)
                consider(l.triggers->Position(*rec),"trigger/"+rec->name,name.find("hammer")!=std::string::npos?-70.f:(name.find("lift")!=std::string::npos||name.find("elevator")!=std::string::npos)?-35.f:-5.f);
        }
        // Explore actual AI graph nodes when authored waypoints run out.
        if(key.empty())for(auto& net:l.aiNets)if(net&&net->nodes.size()<=20000){
            for(size_t i=0;i<net->nodes.size();++i)consider(net->nodes[i].pos,std::string(net->name.data())+"/"+std::to_string(i),0.f);
        }
        if(key.empty())return false;
        goalName=key;lastPlan=goalProgress=Now();closestGoal=Dist(p,goal);interactionSince=0;route.clear();cursor=0;
        objectiveHandle=selectedHandle;goalAction=selectedAction;
        objectiveKind=!selectedKind.empty()?selectedKind:key.rfind("trigger/",0)==0?"interact":key.find("/pickup/")!=std::string::npos?"collect":"navigate";
        std::fprintf(stderr,"[lab][strategy] kind=%s script_handle=0x%X actual_poll=%d\n",objectiveKind.c_str(),unsigned(objectiveHandle),int(objectiveHandle!=0));
        pickupTarget=selectedPickup?reinterpret_cast<std::uintptr_t>(selectedPickup):0;
        pickupKey=selectedPickup?selectedKey:"";detourAttempts=0;routeDetour=false;
        SelectPickup(pickupTarget);pickupRetries=0;pickupWaitSince=0;
        if(selectedPickup){
            pickupPoint=selectedPickup->GetWorldPosition();pickupName=selectedPickup->def->name;
            goal=Approach(pickupPoint,p,0);closestGoal=Dist(p,goal);
            std::fprintf(stderr,"[lab][pickup selected] name=%s label=%s id=%u item=%.3f,%.3f,%.3f approach=%.3f,%.3f,%.3f\n",pickupName.c_str(),selectedPickup->label?selectedPickup->label->c_str():"-",selectedPickup->id,pickupPoint.x,pickupPoint.y,pickupPoint.z,goal.x,goal.y,goal.z);
        }
        segmentIndex=~size_t(0); groundAhead=true; failedGround=0;
        if(!Plan(l,p,goal)){
            if(pickupTarget && std::fabs(goal.y-p.y)>8.f){
                // Do not walk towards an item across a ceiling. Defer until
                // elevator/stair/platform access is found by other objectives.
                FailPickup("no_route_to_floor");goalName.clear();pickupTarget=0;SelectPickup(0);objectiveHandle=0;return false;
            }
            route.push_back(goal);
        }
        if(decisionFile){std::fprintf(decisionFile,"[goal] stage=%s name=%s kind=%s target=%.3f,%.3f,%.3f path_nodes=%u\n",stage.c_str(),goalName.c_str(),objectiveKind.c_str(),goal.x,goal.y,goal.z,unsigned(route.size()));std::fflush(decisionFile);}
        std::fprintf(stderr,"[lab][goal] level=%s stage=%s goal=%s xyz=%.3f,%.3f,%.3f\n",level.c_str(),stage.c_str(),goalName.c_str(),goal.x,goal.y,goal.z);
        return true;
    }
    void GrantWeapons(game::LevelData& scene){
        auto* p=scene.player;
        if(!p||p->type!=1||p->HasCockpit()||p->health<=0||p->locked||p->ladder||p->ledge||
           p->stowedWeapon||p->pendingWeapon||!scene.defs||!scene.currentStage){
            if(decisionFile){
                std::fprintf(decisionFile,"manual_L level=%s skipped=unavailable_or_busy player_type=%d\n",
                    scene.name.c_str(),p?int(p->type):-1);
                std::fflush(decisionFile);
            }
            return;
        }
        std::array<bool,5> owned{};
        for(auto* o=p->inventory.NextObject(nullptr);o;o=p->inventory.NextObject(o)){
            auto* w=dynamic_cast<game::Weapon*>(o);
            if(w&&w->WeaponType()<owned.size())owned[w->WeaponType()]=true;
        }
        // Use the same stage -> inventory transfer as the carry loader.
        // OnPickup selects the last added weapon and updates the HUD.
        // Weapon constructors append projectile definitions to the registry.
        // Finish scanning its vector before any Spawn can reallocate it.
        std::array<game::WeaponDef*,5> available{};
        for(const auto& entry:scene.defs->Defs()){
            auto* d=dynamic_cast<game::WeaponDef*>(entry.get());
            if(!d||d->weaponType>=owned.size()||owned[d->weaponType]||!d->model2)continue;
            if(d->animations[5].empty()||!p->FindSequence(d->animations[5].c_str()))continue;
            if(!available[d->weaponType])available[d->weaponType]=d;
        }
        unsigned added=0;
        for(auto* d:available){
            if(!d)continue;
            auto* w=d->Spawn(scene,scene.currentStage,ni::NiPoint3{},ni::NiMatrix3{},nullptr);
            if(!w)continue;
            w->SetOwner(&p->inventory);
            if(auto* node=w->GetNode();node&&node->parent)node->parent->DetachChild(node);
            owned[d->weaponType]=true;
            ++added;
        }
        for(int i=0;i<4;++i)if(owned[i+1])p->SetAmmo(i,game::Player::kMaxAmmo[i]);
        if(decisionFile){
            std::fprintf(decisionFile,"manual_L level=%s added=%u owned=%d%d%d%d%d\n",
                scene.name.c_str(),added,owned[0],owned[1],owned[2],owned[3],owned[4]);
            std::fflush(decisionFile);
        }
    }
    bool Advance(game::app::App& app,const char* reason){
        if(!surveyMode){
            std::fprintf(stderr,"[lab][campaign stopped] level=%s reason=%s genuine_completions=%u; no level skip\n",level.c_str(),reason,unsigned(completed.size()));
            halted=true;return false;
        }
        for(auto& next:levels)if(!visited.count(next)){
            std::fprintf(stderr,"[lab][audit transition NOT completion] from=%s to=%s reason=%s\n",level.c_str(),next.c_str(),reason);
            app.carry={};app.lives=5;app.SetLevelName(next.c_str());
            level.clear();route.clear();goalName.clear();havePos=false;
            return true;
        }
        std::fprintf(stderr,"[lab][survey finished] visited=%u genuine_completions=%u discovered=%u reason=%s\n",unsigned(visited.size()),unsigned(completed.size()),unsigned(levels.size()),reason);
        halted=true;return false;
    }
public:
    explicit Pilot(const fs::Vfs& vfs,bool human=false):manualOnly(human){
        game::labObserveScriptPolls=!manualOnly;
        session=Now();
        if(!manualOnly)if(FILE* mode=std::fopen("ux0:data/futurama/lab_survey","r")){surveyMode=true;std::fclose(mode);}
        std::fprintf(stderr,"[lab][mode] %s\n",manualOnly?"manual_only R=next L=weapons":surveyMode?"survey":"campaign_manual_L_R");
        // Only level IDs accepted by the engine and present in the user's archive.
        for(int a=1;a<=5;++a)for(int b=1;b<=7;++b){
            char name[16];std::snprintf(name,sizeof name,"Level%d-%d",a,b);
            if(game::app::LevelRecords::Index(name)<0)continue;
            if(vfs.Exists(std::string("scripts\\")+name+".Ful") && vfs.Exists(std::string("Levels\\")+name+"\\"+name+".nif"))levels.emplace_back(name);
        }
        static vita_logs::AsyncLog decisions;
        decisionFile=decisions.Open("ux0:data/futurama/lab_decisions_0056.log");
        if(decisionFile){std::fprintf(decisionFile,"build=00.56 session=%llu\n",(unsigned long long)session);std::fflush(decisionFile);}
        if(!manualOnly)pickupFile=std::fopen("ux0:data/futurama/lab_pickups_0056.log","w");
        pickupProbe.file=pickupFile;
        if(pickupFile){std::fprintf(pickupFile,"build=00.56 results: 1=not_collectable 2=height 3=distance 4=collision 5=rejected 6=collected\n");std::fflush(pickupFile);}
        if(!manualOnly)trace=std::fopen("ux0:data/futurama/lab_trace_0056.csv","w");
        if(trace){std::fprintf(trace,"session,frame,level,stage,context,ready,x,y,z,health,lives,goal,axis_x,axis_y,buttons,A,B,X,Y,action\n");std::fflush(trace);}
        std::fprintf(stderr,"[lab][start] discovered_levels=%u session=%llu isolated_saves=1\n",unsigned(levels.size()),(unsigned long long)session);
        for(auto& name:levels)std::fprintf(stderr,"[lab][discovered] %s\n",name.c_str());
    }
    ~Pilot(){game::labObserveScriptPolls=false;pickupProbe.file=nullptr;SelectPickup(0);if(pickupFile)std::fclose(pickupFile);if(decisionFile)std::fclose(decisionFile);if(trace)std::fclose(trace);}
    const char* First()const{return levels.empty()?"Level1-1":levels.front().c_str();}
    void Stop(){if(!halted)std::fprintf(stderr,"[lab][manual stop]\n");halted=true;}
    input::GamepadState Drive(game::app::App& app,bool playing,const input::GamepadState& physical){
        const auto* active=playing&&app.ingame?app.ingame->Level():nullptr;
        auto* scene=active?active->level.get():nullptr;
        if(manualOnly){
            auto pad=physical;
            const bool ready=scene&&!app.LevelName()[0]&&!app.IsMoviePlaying();
            if(ready&&level!=scene->name){
                level=scene->name;
                if(decisionFile){
                    std::fprintf(decisionFile,"frame=%d ready=%s\n",app.frame,level.c_str());
                    std::fflush(decisionFile);
                }
            }
            const auto action=manual.Poll(pad,playing,ready,levels,level);
            if(action.level){
                if(decisionFile){
                    std::fprintf(decisionFile,"frame=%d manual_R from=%s to=%s\n",app.frame,level.c_str(),action.level);
                    std::fflush(decisionFile);
                }
                app.carry={};app.lives=5;app.SetLevelName(action.level);
                return {};
            }
            if(action.grant)GrantWeapons(*scene);
            return pad;
        }
        if((physical.buttons&48)==48)Stop(); // START+SELECT
        const bool pressed=physical.analog[7]!=0;
        const bool eligible=scene&&!app.LevelName()[0]&&!(physical.buttons&48);
        const bool grant=manualWeapons.Press(physical.analog[6]!=0,eligible&&!pressed);
        if(const char* next=manualNext.Poll(pressed,eligible,levels,scene?scene->name:level)){
            // Request the normal context transition without awarding completion.
            if(decisionFile){
                std::fprintf(decisionFile,"manual_R from=%s to=%s\n",scene->name.c_str(),next);
                std::fflush(decisionFile);
            }
            visited.insert(scene->name);
            app.carry={};app.lives=5;app.SetLevelName(next);
            route.clear();goalName.clear();havePos=false;
            return {};
        }
        if(grant){GrantWeapons(*scene);return {};}
        if(halted){
            auto manual=physical;
            if(playing)manual.analog[6]=manual.analog[7]=0;
            return manual;
        }
        input::GamepadState pad{};
        const u64 now=Now();const bool pulse=now-lastPulse>=400000;
        auto press=[&](unsigned button){if(pulse&&button<pad.analog.size()){pad.analog[button]=255;lastPulse=now;}};
        auto pressBinding=[&](unsigned b){
            if(pulse&&ApplyButton(pad,b))lastPulse=now;
        };
        const auto* loaded=app.ingame?app.ingame->Level():nullptr;
        const auto* l=loaded?loaded->level.get():nullptr;
        const bool ready=loaded&&loaded->session&&loaded->session->IsReady();
        const auto* current=app.Current();
        const std::string ctxName=current?current->name:"none";
        if(contextName!=ctxName){contextName=ctxName;contextSince=now;deathScheduled=false;}
        if(l && l->name!=level){
            level=l->name;if(pendingLevel!=level)deathRetries=0;pendingLevel.clear();visited.insert(level);stage.clear();targets.clear();attempts.clear();pickupCooldown.clear();pickupFailures.clear();blockedEdges.clear();combatTarget=nullptr;combatCooldown=nextCombatScan=0;lastGoalRetry=now;route.clear();goalName.clear();objectiveHandle=0;interactionSince=0;pickupTarget=0;pickupWaitSince=0;SelectPickup(0);sinceLevel=lastMove=now;havePos=false;retries=0;
            std::fprintf(stderr,"[lab][enter] level=%s\n",level.c_str());
        }
        if(l&&current==app.ingame&&app.breakdown&&app.breakdown->open&&app.records.BestTime(l->name.c_str())>=0&&completed.insert(l->name).second)
            std::fprintf(stderr,"[lab][genuine completion] %s\n",l->name.c_str());
        const char* action="wait";
        NiPoint3 pos{};float health=0;
        if(l&&l->player){pos=l->player->GetWorldPosition();health=l->player->health;}
        if(current==app.ingame&&app.breakdown&&app.breakdown->open){
            action="continue_completed";
            if(!app.breakdown->closing){
                if(app.breakdown->confirm){if(app.memoryCards&&app.memoryCards->dialog.selection==1)pad.buttons=4;else press(0);}
                else if(app.breakdown->selection!=1)pad.buttons=8;
                else press(0);
            }
        }else if(current==app.ingame && app.intermission.active){
            action="cutscene_skip";press(0);
        }else if(current==app.ingame && app.memoryCards&&app.memoryCards->running){
            action="card_dialog_wait"; // never guess confirmation for an unknown flow
        }else if(current==app.ingame && app.pause&&app.pause->shown){
            action="paused";if(pulse){pad.buttons=16;lastPulse=now;}
        }else if(current==app.ingame && l && !ready){
            action="loading";
            if(sinceLevel&&now-sinceLevel>90000000 && !app.LevelName()[0])Advance(app,"load_timeout");
        }else if(playing&&l&&l->player&&Finite(pos)){
            auto& player=*l->player;
            std::string stageName=l->currentStage?l->currentStage->name:"-";
            if(stageName!=stage){stage=stageName;lastMove=now;
                // Streaming stage change is not a failed objective. Keep it until
                // the next live-object check proves it disappeared.
                std::fprintf(stderr,"[lab][stage] level=%s stage=%s\n",level.c_str(),stage.c_str());
                for(auto& st:l->stages)if(st&&st->IsLoaded())std::fprintf(stderr,"[lab][stage assets] %s waypoints=%u instances=%u ladders=%u\n",st->name.c_str(),unsigned(st->waypoints.size()),unsigned(st->instances.size()),unsigned(st->ladders.size()));
            }
            if(!havePos||Dist(pos,lastPos)>0.6f){lastPos=pos;lastMove=now;havePos=true;}
            if(player.IsDead()){action="dead_wait";}
            else if(player.hasControl){
                if(goalName.empty()){pickupTarget=0;pickupWaitSince=0;SelectPickup(0);objectiveHandle=0;}
                if(observedCollections!=pickupProbe.collections){
                    observedCollections=pickupProbe.collections;
                    if(decisionFile){std::fprintf(decisionFile,"[collection progress] total=%u selected=%u frame=%d\n",observedCollections,pickupProbe.selectedCollections,app.frame);std::fflush(decisionFile);}
                }
                if(pickupTarget){
                    const game::Pickup* live=nullptr;
                    for(auto& st:l->stages)if(st&&st->IsLoaded())
                        for(auto* obj=st->NextObject(nullptr);obj;obj=st->NextObject(obj))
                            if(reinterpret_cast<std::uintptr_t>(obj)==pickupTarget){live=dynamic_cast<const game::Pickup*>(obj);break;}
                    if(pickupProbe.result==PickupResult::Collected||!live){
                        const bool collected=pickupProbe.result==PickupResult::Collected;
                        std::fprintf(stderr,"[lab][pickup result] item=%s collected=%d disappeared=%d checks=%u total=%u\n",pickupName.c_str(),int(collected),int(!live),pickupProbe.checks,pickupProbe.collections);
                        if(collected){targets.insert(goalName);pickupFailures.erase(pickupKey);pickupCooldown.erase(pickupKey);}
                        else {++attempts[goalName];FailPickup("unloaded_or_removed");}
                        pickupTarget=0;SelectPickup(0);goalName.clear();route.clear();objectiveHandle=0;interactionSince=0;
                    }else{
                        const auto q=live->GetWorldPosition();
                        if(Dist(q,pickupPoint)>1.5f){pickupPoint=q;pickupWaitSince=0;goal=Approach(q,pos,pickupRetries);if(!Plan(*l,pos,goal))route.push_back(goal);segmentIndex=~size_t(0);goalProgress=now;closestGoal=Dist(pos,goal);}
                        const bool inRange=live->IgnoresRange()||PickupInRange(q.x-pos.x,q.y-pos.y,q.z-pos.z);
                        if(inRange||Dist(pos,goal)<0.9f){
                            if(!pickupWaitSince)pickupWaitSince=now;
                            if(now-pickupWaitSince>1200000){
                                ++pickupRetries;pickupWaitSince=0;interactionSince=0;
                                if(pickupRetries>=4){FailPickup("native_collection_rejected");++attempts[goalName];goalName.clear();route.clear();pickupTarget=0;SelectPickup(0);objectiveHandle=0;}
                                else {goal=Approach(q,pos,pickupRetries);if(!Plan(*l,pos,goal))route.push_back(goal);segmentIndex=~size_t(0);goalProgress=now;closestGoal=Dist(pos,goal);}
                                std::fprintf(stderr,"[lab][pickup retry] item=%s attempt=%u result=%u\n",pickupName.c_str(),pickupRetries,unsigned(pickupProbe.result));
                            }
                        }else pickupWaitSince=0;
                    }
                }
                if(!pickupTarget && objectiveHandle && l->scriptTriggers){
                    const auto* t=l->scriptTriggers->Get(objectiveHandle);
                    if(!t || t->state){
                        std::fprintf(stderr,"[lab][script condition changed] handle=0x%X state=%u target=%s (not level completion)\n",unsigned(objectiveHandle),t?t->state:0,goalName.c_str());
                        targets.insert(goalName);goalName.clear();route.clear();objectiveHandle=0;interactionSince=0;
                    }
                }
                if(!goalName.empty() && !pickupWaitSince){
                    float distance=Dist(pos,goal);
                    if(distance+0.75f<closestGoal){closestGoal=distance;goalProgress=now;}
                    bool spatialReady=distance<0.75f;
                    if(objectiveKind=="script_button"&&l->scriptTriggers){
                        if(auto* group=l->scriptTriggers->Get(objectiveHandle))for(auto child:group->children){
                            auto* ch=l->scriptTriggers->Get(child);
                            if(ch&&(ch->kind==game::ScriptTrigger::Box||ch->kind==game::ScriptTrigger::Sphere)&&ch->state)spatialReady=true;
                        }
                    }
                    const float nearRadius=objectiveKind=="volume"||objectiveKind=="collect"?0.55f:1.25f;
                    if(!pickupTarget && (objectiveKind=="script_button"?spatialReady:distance<nearRadius) && objectiveKind!="navigate"){
                        if(!interactionSince)interactionSince=now;
                        // Y is the original interaction button; X/A attack.
                        // Do not treat reaching a scripted object as completing its objective.
                        if(now-interactionSince<4500000){
                            unsigned phase=unsigned((now-interactionSince)/750000)%3;
                            if(objectiveKind=="script_button"){pressBinding(goalAction);action="script_exact_button";}
                            else if(objectiveKind=="attack"){pressBinding(player.actions.Binding(phase%2?31:32));action="script_attack";}
                            else if(objectiveKind=="collect"||objectiveKind=="volume"){action="await_script_condition";}
                            else {press(phase==0?3:phase==1?2:0);action=phase==0?"interact_Y":"attack_object";}
                        }else{
                            ++attempts[goalName];
                            std::fprintf(stderr,"[lab][interaction trial ended] target=%s attempts=%u (not objective completion)\n",goalName.c_str(),attempts[goalName]);
                            goalName.clear();route.clear();interactionSince=0;
                        }
                    }else if(distance<1.8f && objectiveKind=="navigate"){
                        targets.insert(goalName);
                        std::fprintf(stderr,"[lab][waypoint reached] %s\n",goalName.c_str());
                        goalName.clear();route.clear();retries=0;
                    }else if(now-goalProgress>12000000){
                        ++attempts[goalName];
                        std::fprintf(stderr,"[lab][goal stalled] target=%s best_distance=%.2f current_distance=%.2f attempts=%u xyz=%.3f,%.3f,%.3f\n",goalName.c_str(),closestGoal,distance,attempts[goalName],pos.x,pos.y,pos.z);
                        if(pickupTarget)FailPickup("goal_distance_stall");goalName.clear();route.clear();interactionSince=0;++retries;
                    }
                }
                if(route.empty()||goalName.empty()){
                    if(!Choose(*l,pos)&&now-lastGoalRetry>30000000){
                        // Reconsider previously failed objectives after time has passed; do not permanently abandon a puzzle.
                        for(auto& [name,count]:attempts)if(count) --count;
                        lastGoalRetry=now;
                    }
                }
                if(pickupTarget&&pickupWaitSince){action="pickup_wait_native";}
                else if(interactionSince && !goalName.empty()){
                    // Stay close while sending a real interaction/attack pulse.
                }else if(Fight(*l,pos,pad,now,pulse)){action="combat_threat";}
                else if(!route.empty()&&l->camera&&l->camera->sceneCamera){
                    while(cursor+1<route.size()&&Dist(pos,route[cursor])<1.25f){++cursor;goalProgress=now;}
                    if(segmentIndex!=cursor){segmentIndex=cursor;segmentSince=now;segmentBest=1e30f;segmentJumps=0;groundAhead=true;}
                    const float segmentDistance=Dist(pos,route[cursor]);
                    if(segmentDistance+0.25f<segmentBest){segmentBest=segmentDistance;segmentSince=now;goalProgress=now;}
                    const auto& q=route[cursor];float dx=q.x-pos.x,dz=q.z-pos.z;
                    float length=std::sqrt(dx*dx+dz*dz);
                    if(length>0.01f){
                        dx/=length;dz/=length;
                        const auto& C=l->camera->sceneCamera->local.rotate;
                        NiPoint3 A=ni::MulVector(C,NiPoint3{1,0,0}),B=ni::MulVector(C,NiPoint3{0,0,1});
                        A.y=B.y=0;ni::Unitize(A);ni::Unitize(B);
                        // Invert the actual Steer() basis (not a transpose:
                        // projected camera axes are not always orthogonal).
                        const auto stick=CameraStick(dx,dz,A.x,A.z,B.x,B.z,std::clamp(length/4.f,0.35f,0.85f));
                        pad.thumbLX=s16(std::clamp(stick.x,-1.f,1.f)*32767);
                        pad.thumbLY=s16(std::clamp(stick.y,-1.f,1.f)*32767);
                        if(player.firstPerson){pad.thumbLX=pad.thumbLY=0;pressBinding(player.actions.Binding(player.actions.Binding(8)!=0xFF?20:(player.actions.Binding(20)!=0xFF?20:16)));}
                        if(player.OnLadder()){pad.thumbLX=0;pad.thumbLY=q.y>=pos.y?24000:-24000;}
                        // Check ahead at bounded frequency; do not blindly run off ledges.
                        if(now-lastGroundCheck>300000 && player.OnGround()){
                            lastGroundCheck=now;float down=4.0f;
                            NiPoint3 probe{pos.x+dx*2.0f,pos.y+1.0f,pos.z+dz*2.0f};
                            groundAhead=bool(ni::RayCast(probe,{0,-1,0},down,true,3));
                        }
                        if(!groundAhead && player.OnGround() && q.y<pos.y+0.6f){
                            pad.thumbLX=0;pad.thumbLY=0;
                            if(++failedGround>12){segmentSince=0;failedGround=0;}
                        }else failedGround=0;
                    }
                    action="navigate";
                    bool gap=false;
                    if(!groundAhead&&player.OnGround()&&length>=1.f&&length<=4.f&&pulse&&segmentJumps<2){
                        float down=3.5f;NiPoint3 landing{q.x,q.y+2.f,q.z};
                        const bool supported=bool(ni::RayCast(landing,{0,-1,0},down,true,3));
                        gap=GapJump(true,supported,player.OnLadder()||player.OnLedge(),q.y+2.f-down-pos.y,length,segmentJumps,now-lastJump);
                        if(gap){
                            const auto& C=l->camera->sceneCamera->local.rotate;
                            NiPoint3 A=ni::MulVector(C,NiPoint3{1,0,0}),B=ni::MulVector(C,NiPoint3{0,0,1});
                            A.y=B.y=0;ni::Unitize(A);ni::Unitize(B);
                            const auto stick=CameraStick(dx,dz,A.x,A.z,B.x,B.z,0.85f);
                            pad.thumbLX=s16(std::clamp(stick.x,-1.f,1.f)*32767);pad.thumbLY=s16(std::clamp(stick.y,-1.f,1.f)*32767);
                            pressBinding(player.actions.Binding(0x18));lastJump=now;++segmentJumps;action="planned_gap_jump";
                        }
                    }
                    // Xbox action 0x18 is B in this engine, not A.
                    if(!gap&&StepJump(player.OnGround(),groundAhead,player.OnLadder()||player.OnLedge(),q.y-pos.y,length,segmentJumps,now-lastJump)&&pulse){pressBinding(player.actions.Binding(0x18));lastJump=now;++segmentJumps;action="planned_step_jump";}
                    else if(!gap&&player.lockTarget&&std::find(l->characters.begin(),l->characters.end(),player.lockTarget)!=l->characters.end()&&!player.lockTarget->IsDead()){press(0);action="attack_locked";}
                    else if(!gap&&goalName.rfind("trigger/",0)==0&&Dist(pos,goal)<2.f){press(3);action="near_interaction_Y";}
                    if(now-segmentSince>5000000){
                        std::fprintf(stderr,"[lab][segment blocked] goal=%s cursor=%u distance=%.2f jumps=%u\n",goalName.c_str(),unsigned(cursor),segmentDistance,segmentJumps);
                        if(cursor>0)RememberBlocked(route[cursor-1],q);
                        if(detourAttempts<2 && ++detourAttempts && Detour(pos,q)){pad={};action="detour_segment";}
                        else {if(pickupTarget)FailPickup("blocked_route");++attempts[goalName];goalName.clear();route.clear();objectiveHandle=0;interactionSince=0;pad={};action="replan_segment";}
                    }
                }else {action="no_route";}
            }else action="script_control";
            if((!havePos||goalName.empty())&&now-lastMove>45000000 && !app.LevelName()[0])Advance(app,"no_movement");
            else if(sinceLevel && now-sinceLevel>600000000 && !app.LevelName()[0])Advance(app,"level_time_limit");
        }else if(current!=app.ingame){
            action="context_wait";press(0);
            // Leave the normal death sequence alone; once in frontend enter the
            // next audit level through the original context transition.
            if(current==app.death && app.death){
                if(!surveyMode){
                    if(!deathScheduled){deathScheduled=true;std::fprintf(stderr,"[lab][campaign game over] level=%s completed=%u; no forced restart\n",level.c_str(),unsigned(completed.size()));}
                    halted=true;return physical;
                }
                if(!deathScheduled){
                    deathScheduled=true;
                    if(!level.empty()&&deathRetries<2){++deathRetries;pendingLevel=level;app.carry={};app.lives=5;app.SetLevelName(pendingLevel.c_str());app.death->next=app.ingame;level.clear();}
                    else if(Advance(app,"game_over"))app.death->next=app.ingame;
                }
                if(now-contextSince>12000000 && !halted){
                    // Only skip the stuck lab death presentation, never gameplay or a win.
                    app.death->state=2;
                    std::fprintf(stderr,"[lab][death watchdog] resume=%s\n",app.LevelName());
                }
            }else if(current==app.frontend && app.frontend && app.frontend->started && now-contextSince>1000000 && !app.LevelName()[0]){
                if(Advance(app,"frontend_after_death")){
                    app.RequestContext("Ingame",0);
                    app.frontend->stay=false;
                }
            }
        }
        if(now-lastReport>=1000000){
            lastReport=now;
            const char* ctx=current?current->name.c_str():"none";
            std::fprintf(stderr,"[lab][state] frame=%d level=%s stage=%s context=%s ready=%d xyz=%.3f,%.3f,%.3f health=%.1f lives=%d goal=%s action=%s input=%d,%d,%u,%u,%u,%u,%u\n",app.frame,level.c_str(),stage.c_str(),ctx,int(ready),pos.x,pos.y,pos.z,health,app.lives,goalName.c_str(),action,pad.thumbLX,pad.thumbLY,pad.buttons,pad.analog[0],pad.analog[1],pad.analog[2],pad.analog[3]);
            if(trace){std::fprintf(trace,"%llu,%d,%s,%s,%s,%d,%.3f,%.3f,%.3f,%.1f,%d,%s,%d,%d,%u,%u,%u,%u,%u,%s\n",(unsigned long long)session,app.frame,level.c_str(),stage.c_str(),ctx,int(ready),pos.x,pos.y,pos.z,health,app.lives,goalName.c_str(),pad.thumbLX,pad.thumbLY,pad.buttons,pad.analog[0],pad.analog[1],pad.analog[2],pad.analog[3],action);std::fflush(trace);}
        }
        if(health!=lastHealth||app.lives!=lastLives){
            std::fprintf(stderr,"[lab][health/lives] frame=%d health=%.1f->%.1f lives=%d->%d\n",app.frame,lastHealth,health,lastLives,app.lives);
            lastHealth=health;lastLives=app.lives;
        }
        return pad;
    }
};
}
