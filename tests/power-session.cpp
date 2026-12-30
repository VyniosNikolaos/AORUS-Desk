// SPDX-License-Identifier: GPL-3.0-only
// Deliberately excludes all device and process code.
#include "../power_channel.h"
#include "../desk_platform.h"
#include <cassert>
#include <cstdio>
namespace powerplan {
struct Memory {
    State state;
    string ac="1";
    int writes=0,fail=-1;
    bool drift=false,partial=false;
    Memory(){
        for(int i=0;i<32;i++)state[i]={ceiling(i),2};
    }
    State read()const{return state;}
    void pauseReadback(){}
    bool supported()const{return !drift;}
    int get(int i,bool e)const{return e?state[i].epp:state[i].mhz;}
    bool put(int i,bool e,int value){
        if(!e&&protectedCpu(i))assert(value<=2200);
        bool skip=++writes==fail;
        if(!skip||partial)(e?state[i].epp:state[i].mhz)=value;
        return !skip;
    }
};
struct Deferred : Memory {
    int delay=3,left=0,waits=0,index=0,value=0;
    bool pref=false,otherWriter=false;
    bool put(int i,bool e,int target){
        ++writes;
        index=i;pref=e;value=target;left=delay;
        return true;
    }
    void pauseReadback(){
        ++waits;
        if(left && !--left)(pref?state[index].epp:state[index].mhz)=otherWriter?2100:value;
    }
};
void run(){
    deskplatform::Board board{"GIGABYTE","AORUS 16X ASG","FF2","01/29/2026","3.8"};
    assert(board.family() && board.verified());
    for(auto product:{"AORUS 16X AKG","AORUS 16X 9SG","AORUS 16X 9KG"}){
        board.product=product;
        assert(board.family() && !board.verified());
    }
    board.product="AORUS 16X ASG";board.ec="3.9";
    assert(!board.verified());
    assert(supportedBins && !validBins(BoostBins{}));
    auto other=boostBins;
    other[0]=5800;
    assert(!validBins(other));
    other[1]=5800;
    assert(!validBins(other));
    other[2]=other[3]=5600;
    assert(validBins(other));
    Memory laptop;
    int marker=-1;
    auto publish=[&](int source){marker=source;return true;};
    auto automatic=[&]{
        Session<Memory> session(laptop);
        assert(applyDefault(session,marker,publish));
        assert(laptop.state==defaults(automaticSlot(laptop.ac=="1")).cpu);
        for(int i=0;i<16;i++)if(protectedCpu(i))assert(laptop.state[i].mhz==2200);
    };
    automatic();
    assert(marker==1);
    int writes=laptop.writes;
    automatic();
    assert(laptop.writes==writes);
    for(auto source:{"0","1","0","1"}){
        laptop.ac=source;
        // KDE may change preferences before the AC event reaches Desk.
        for(auto& cpu:laptop.state)cpu.epp=laptop.ac=="0"?1:2;
        automatic();
        assert(marker==(laptop.ac=="1"?1:0));
        Session<Memory> manual(laptop,marker);
        assert(manual.managedEntry);
        for(int slot:{3,4}){
            assert(manual.apply({defaults(slot),defaultMinutes(slot)},10));
            assert(manual.expire() && laptop.state==manual.initial);
        }
        assert(manual.apply({defaults(1),0},10));
        assert(manual.close() && laptop.state==manual.initial);
    }
    Session<Memory> unmarked(laptop);
    Session<Memory> staleMarker(laptop,0);
    assert(!unmarked.fits(defaults(3))&&!staleMarker.fits(defaults(3)));
    laptop.state[0].mhz=2400;
    Session<Memory> restricted(laptop,marker);
    assert(!restricted.fits(defaults(3))&&!applyDefault(restricted,marker,publish));
    assert(laptop.state[0].mhz==2400);
    Memory rollback;
    Session<Memory> noRecord(rollback);
    assert(!applyDefault(noRecord,-1,[](int){return false;})&&rollback.state==Memory().state);
    rollback.ac="0";
    Session<Memory> coldBattery(rollback);
    assert(applyDefault(coldBattery,-1,publish)&&marker==0&&rollback.state==defaults(0).cpu);
    rollback.ac="1";rollback.fail=rollback.writes+5;
    Session<Memory> unplugged(rollback);
    assert(!applyDefault(unplugged,marker,publish)&&marker==0&&rollback.state==defaults(0).cpu);
    puts("AC and battery defaults passed. Cold starts, reconnects, stricter caps, timers and rollback checked.");
    Deferred slow;
    Session<Deferred> queued(slow);
    assert(queued.apply({defaults(0),2},60) && slow.state==defaults(0).cpu);
    assert(queued.apply({defaults(1),2},90) && slow.state==defaults(1).cpu);
    assert(queued.close() && slow.state==Memory().state && slow.waits==slow.writes*3);
    Deferred stalled;
    stalled.delay=210;
    Session<Deferred> timeout(stalled);
    assert(!timeout.apply({defaults(0),2},60));
    assert(timeout.close() && stalled.writes==2);
    for(int i=0;i<250;i++)stalled.pauseReadback();
    assert(stalled.state==Memory().state);
    Deferred external;
    external.otherWriter=true;
    Session<Deferred> raced(external);
    assert(!raced.apply({defaults(0),2},60));
    assert(!raced.close() && external.writes==1 && external.state[0].mhz==2100);
    puts("Delayed apply and restore, timeout cancellation and concurrent limit checks passed.");
    Memory settings;
    Session<Memory> session(settings);
    assert(session.supported());
    for(int i=0;i<profileCount;i++){
        auto p=defaults(i);
        assert(p.valid() && Plan::parse(p.encode())==p);
        assert(Request::parse("10 "+p.encode()));
        assert(bool(Request::parse("0 "+p.encode()))==(i<3));
        assert(!Request::parse("121 "+p.encode()));
        assert(!Request::parse("1 "+p.encode()+" 1"));
        assert(!Request::parse("-1 "+p.encode()));
        assert(!Request::parse("10 "+p.encode().substr(3)));
        assert(!Request::parse(string(600,'0')));
        if(i>=3)assert(!session.apply({p,0},60));
        assert(session.apply({p,defaultMinutes(i)},60));
        if(i==4)for(int j=0;j<count;j++){
            assert(settings.state[j].mhz==ceiling(j));
            assert(settings.state[j].epp==3);
        }
        for(int j=0;j<16;j++)if(protectedCpu(j))assert(settings.state[j].mhz==2200);
        if(i==0)for(int j=0;j<count;j++)assert(settings.state[j].mhz==base(j));
        assert(session.held==p);
        p.cpu[2].mhz=p.cpu[3].mhz=2300;
        assert(!p.valid()&&!Plan::parse(p.encode()));
    }
    assert(session.deadline==360 && session.previous==defaults(2));
    assert(session.apply({defaults(1),5},120) && session.deadline==420);
    assert(session.expire() && session.held==defaults(2) && settings.state==defaults(2).cpu);
    assert(session.close() && settings.state==Memory().state);
    assert(session.apply({defaults(3),1},800));
    assert(session.expire() && !session.held && settings.state==Memory().state);
    auto p=defaults(0);p.cpu[0].mhz=p.cpu[1].mhz=2300;assert(!p.valid());
    p=defaults(2);p.cpu[4].mhz=3700;assert(!p.valid());
    p=defaults(2);p.cpu[6].epp=1;assert(!p.valid());
    p=defaults(3);p.cpu[18].epp=-1;assert(!p.valid());
    p=defaults(3);p.cpu[19].mhz=4200;assert(!p.valid());
    p=defaults(3);p.cpu[19].mhz=4010;assert(!p.valid());
    auto faultPlan=defaults(1);
    for(int i=0;i<16;i++)if(protectedCpu(i))faultPlan.cpu[i].mhz=2100;
    for(int j=1;j<=64;j++)for(bool partial:{true,false}){
        Memory m;m.fail=j;m.partial=partial;
        Session<Memory> s(m);
        assert(!s.apply({faultPlan,0},0));
        assert(s.close() && m.state==Memory().state);
    }
    Memory conflict;
    for(int i=0;i<16;i++)if(protectedCpu(i)){
        Memory old;
        old.state[i].mhz=2300;
        Session<Memory> unsafe(old);
        assert(!unsafe.supported() && old.writes==0);
    }
    conflict.state[2].mhz=5800;Session<Memory> invalid(conflict);
    assert(!invalid.supported());
    conflict.state[2].mhz=2000;Session<Memory> lower(conflict);
    assert(!lower.apply({defaults(1),0},0)&&conflict.writes==0);
    assert(session.apply({defaults(1),0},0));
    settings.state[0].epp=3;
    assert(!session.unchanged());
    assert(!session.close()&&settings.state[0].epp==3);
    settings.state[0].epp=2;assert(settings.state==Memory().state);
    settings.drift=true;assert(!session.apply({defaults(2),0},0));
    puts("Memory backend passed. 5 presets, nested timers, 128 write faults, protected caps, external drift, exact return.");
}
}
int main(int argc,char**){
    if(argc==1){powerplan::run();return 0;}
    using namespace powerplan;
    Memory memory;
    Session<Memory> session(memory);
    setvbuf(stdout,nullptr,_IOLBF,0);
    int rc=serve(session,[&]{return session.deadline?session.deadline+1:1000LL;});
    assert(memory.state==Memory().state);
    fprintf(stderr,"memory writes %d\n",memory.writes);
    return rc;
}
