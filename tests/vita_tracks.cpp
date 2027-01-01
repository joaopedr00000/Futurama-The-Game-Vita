#include "engine/ni/NiKeyframeManager.h"
#include "game/input/Pad.h"
#include "game/object/Character.h"
#include "render/nixbox/NiXBoxRenderState.h"
#include "platform/vita/CameraInput.h"
#include "platform/vita/LabControls.h"
#include <cassert>
#include <chrono>
#include <cstdio>

using namespace fut;
using namespace fut::ni;

static void SharedAlpha(){
#ifdef FUT_VITA
    using namespace render::xd3d;
    XD3DDevice d;
    render::nixbox::NiXBoxRenderState state(d);
    NiAlphaProperty alpha;
    alpha.flags=0x1200;
    alpha.alphaTestRef=48;
    state.ApplyAlpha(&alpha);
    assert(d.renderState[RS_ALPHATESTENABLE]&&d.renderState[RS_ALPHAREF]==48);
    alpha.alphaTestRef=128;
    state.ApplyAlpha(&alpha);
    assert(d.renderState[RS_ALPHAREF]==128);
    alpha.flags=0xed;
    state.ApplyAlpha(&alpha);
    assert(!d.renderState[RS_ALPHATESTENABLE]&&d.renderState[RS_ALPHABLENDENABLE]);
    state.ApplyAlpha(nullptr);
    assert(!d.renderState[RS_ALPHABLENDENABLE]);
#endif
}

static void DeathInput(){
    input::InputSystem system;
    input::Pad pad(system,0);
    pad.SetDeviceOpen(true);
    input::GamepadState sample;
    pad.Poll(&sample);
    pad.SetDisabled(input::kButtonA,200);
    pad.DecrementDisabled(255);
    vita_input::DeathScreen screen{0};
    int accepted=0;
    for(int frame=1;frame<=91;++frame){
        sample.analog[0]=(frame==7||frame==8)?255:0;
        for(int step=0;step<2;++step){
            pad.Poll(&sample);
            if(screen.Accept(1,pad.JustPressedUnlatched(input::kButtonA),false)){
                pad.Latch(input::kButtonA);
                ++accepted;
            }
        }
        assert(screen.FrameTicks(frame*33333)==33333);
    }
    assert(accepted==1&&screen.last>3000000);
    game::ActionMap actions;
    assert(actions.Binding(15)==input::kRightTrigger);
    sample.analog[7]=255;
    pad.Poll(&sample);
    assert(pad.JustPressedUnlatched(actions.Binding(15)));
    pad.Poll(&sample);
    assert(pad.IsDownUnlatched(input::kRightTrigger)&&!pad.JustPressed(input::kRightTrigger));
    vita_lab::ManualControls lab;
    std::vector<std::string> levels{"Level1-1","Level1-3"};
    assert(lab.Poll(sample,true,true,levels,levels.front()).level==levels.back());
    pad.Poll(&sample);
    assert(!pad.IsDown(input::kRightTrigger));
    lab.Poll(sample,true,true,levels,levels.front());
    sample.buttons=32;
    sample.analog[7]=255;
    assert(!lab.Poll(sample,true,true,levels,levels.front()).level);
    pad.Poll(&sample);
    assert(pad.JustPressedUnlatched(actions.Binding(15))&&!pad.IsDown(input::kBack));
}

int main(){
    DeathInput();
    SharedAlpha();
    NiPointer<NiAVObject> target=new NiAVObject;
    NiPointer<NiKeyframeController> c=new NiKeyframeController;
    NiPointer<NiKeyframeData> data=new NiKeyframeData;
    data->positions.type=KeyType::Linear;
    data->positions.keys={{0,{0,0,0}},{1,{8,4,2}}};
    c->hiKeyTime=1;
    c->SetTarget(target.Get());
    NiSequence seq("walk",1);
    auto& entry=seq.entries[0];
    assert(!seq.Controller(0)&&!seq.Controller(1));
    entry.controllerObj=data.Get();
    assert(!seq.Controller(0));
    entry.controllerObj=c.Get();
    assert(!seq.UpdateController(0,0));
    c->dataPtr=data.Get();
    assert(seq.UpdateController(0,0));
    assert(seq.UpdateController(.5f,0)&&target->local.translate.x==4);
    NiPointer<NiVisController> vis=new NiVisController;
    vis->SetTarget(target.Get());
    vis->priority=2;
    assert(!seq.UpdateController(.75f,0));
    vis->priority=c->priority;
    assert(seq.UpdateController(.75f,0)&&target->local.translate.x==6);
    vis->SetTarget(nullptr);
    NiPointer<NiKeyframeManager> manager=new NiKeyframeManager;
    manager->priority=5;
    manager->SetTarget(target.Get());
    assert(seq.UpdateController(.875f,0));
    manager->SetTarget(nullptr);
    NiPointer<NiAVObject> other=new NiAVObject;
    c->SetTarget(other.Get());
    assert(seq.UpdateController(.25f,0)&&other->local.translate.x==2);
    const auto start=std::chrono::steady_clock::now();
    unsigned updates=0;
    for(unsigned i=0;i<200000;++i)updates+=seq.UpdateController(float(i%128)/128.f,0);
    const auto end=std::chrono::steady_clock::now();
    assert(updates==200000);
    std::printf("tracks: %u updates, %.3f ms, x=%f\n",updates,
        std::chrono::duration<double,std::milli>(end-start).count(),other->local.translate.x);
    c->SetTarget(nullptr);
}
