// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "curve_audit.h"

namespace curves::lab {
// Pure in-memory fixtures. No hardware adapter, paths, command strings or timers.
enum class Leg { Trial, Return };
enum class State { Unknown, Starting, Staged, Mixed, Target, External };
inline QString describe(State s){
    switch(s){
    case State::Starting:return "Starting table unchanged";
    case State::Staged:return "Pending buffer · starting table visible";
    case State::Mixed:return "Partial table visible";
    case State::Target:return "Target visible · mode unverified";
    case State::External:return "Unexpected row or mode";
    default:return "Insufficient evidence";
    }
}
struct Conditions{
    bool authorized=true,owner=true,identity=true,ac=true,sensors=true,continuous=true;
    bool valid()const{return authorized&&owner&&identity&&ac&&sensors&&continuous;}
};
struct Observation{
    Table table{};
    int sequence=0;
    bool pending=false,modeChanged=false,timely=true;
};
struct Fake{
    Table visible{},pending{};
    bool isolated=false,dirty=false,modeChanged=false;
    int serial=0;
    Observation observe(){return {visible,++serial,dirty,modeChanged,true};}
    void replace(int i,Point p){
        if(isolated){pending[i]=p;dirty=true;}else visible[i]=p;
    }
    void publish(){if(dirty){visible=pending;dirty=false;}}
};
inline QByteArray ticket(const Table& a,const Table& b,Leg leg,const Conditions& c){
    if(!c.valid() || a==b || !ordered(a) || !ordered(b))return {};
    return QJsonDocument(seal({{"leg",leg==Leg::Trial?"trial":"return"},
        {"start",encodeTable(a)},{"target",encodeTable(b)}})).toJson(QJsonDocument::Compact);
}
// Reopen with just a saved mock ticket and two independent fake observations.
// A match never implies effective cooling or permits a retry.
inline State reconcile(const QByteArray& saved,const Conditions& c,Observation first,Observation second){
    auto envelope=QJsonDocument::fromJson(saved).object();
    const auto p=envelope.value("payload").toObject();
    Table a,b;
    if(!c.valid() || !verified(envelope) || p.size()!=3 || (p["leg"]!="trial"&&p["leg"]!="return") ||
       !readTable(p["start"].toArray(),a) || !readTable(p["target"].toArray(),b) || a==b ||
       first.sequence<=0 || second.sequence<=first.sequence || !first.timely || !second.timely ||
       first.table!=second.table || first.pending!=second.pending || first.modeChanged!=second.modeChanged)
        return State::Unknown;
    auto& t=second.table;
    if(second.modeChanged)return State::External;
    if(t==a)return second.pending?State::Staged:State::Starting;
    if(second.pending)return State::Unknown;
    if(t==b)return State::Target;
    for(int i=0;i<N;i++)if(t[i]!=a[i]&&t[i]!=b[i])return State::External;
    return State::Mixed;
}
struct Results{
    int passed=0,boundaries=0;
    QJsonArray rows;
    void record(QString test,QString scenario,State actual,State expected){
        passed+=actual==expected;
        rows<<QJsonObject{{"case",test},{"checkpoint",scenario},{"observed",describe(actual)},
            {"expected",describe(expected)},{"pass",actual==expected}};
    }
    QJsonObject json()const{
        return {{"fixture","In-memory synthetic controller. No hardware qualification."},
            {"passed",passed},{"count",int(rows.size())},{"row_boundaries",boundaries},{"checks",rows}};
    }
    void exercise(Table a,Table b,const QList<int>& order,Leg leg,bool buffered){
        const QString name=(buffered?QString("Buffered"):QString("Immediate"))+
            (leg==Leg::Trial?" / forward":" / restore");
        const auto saved=ticket(a,b,leg,{});
        Fake fake{a,a,buffered};
        auto cut=[&](QString label,State expected){
            auto first=fake.observe(),second=fake.observe();
            record(name,label,reconcile(saved,{},first,second),expected);
        };
        cut("Journal ready",State::Starting);
        State visible=State::Starting;
        for(int i:order){
            cut(QString("Before point %1").arg(i),visible);
            fake.replace(i-1,b[i-1]);
            visible=buffered?State::Staged:i==order.last()?State::Target:State::Mixed;
            cut(QString("After point %1").arg(i),visible);boundaries+=2;
        }
        cut("Before verification",visible);
        const auto checked=buffered?fake.pending:fake.visible;
        if(checked!=b){record(name,"Verification",State::Unknown,State::Target);return;}
        cut("After verification",visible);
        cut("Before activation",visible);
        fake.publish();
        cut("Activation accepted · reply lost",State::Target);
        cut("Before mode handoff",State::Target);
        fake.modeChanged=true;
        cut("After mode handoff",State::External);
    }
    explicit Results(bool synthetic=true){
        if(!synthetic)return;
        Table a,b;QList<int> order,back;
        for(int i=0;i<N;i++){
            a[i]={6*i,30+10*i};b[i]={6*i,31+10*i};order<<i+1;back.prepend(i+1);
        }
        for(bool buffered:{true,false}){
            exercise(a,b,order,Leg::Trial,buffered);
            exercise(b,a,back,Leg::Return,buffered);
        }
        const auto saved=ticket(a,b,Leg::Trial,{});
        auto fault=[&](QString name,State expected,auto mutate){
            Fake fake{a,a,false};
            auto key=saved;Conditions c;
            auto first=fake.observe(),second=fake.observe();
            mutate(key,c,first,second);
            record("Fault injection",name,reconcile(key,c,first,second),expected);
        };
        using S=State;
        fault("Interrupted journal",S::Unknown,[](auto& key,auto&,auto&,auto&){key.chop(3);});
        fault("Corrupted journal",S::Unknown,[](auto& key,auto&,auto&,auto&){key.replace("trial","other");});
        fault("Stale echo",S::Unknown,[](auto&,auto&,auto& x,auto& y){y=x;});
        fault("Delayed read",S::Unknown,[](auto&,auto&,auto&,auto& y){y.timely=false;});
        fault("Changing table",S::Unknown,[&](auto&,auto&,auto&,auto& y){y.table=b;});
        fault("Rejected point",S::Starting,[](auto&,auto&,auto&,auto&){});
        fault("Partial acceptance",S::Mixed,[&](auto&,auto&,auto& x,auto& y){x.table[5]=y.table[5]=b[5];});
        fault("External row edit",S::External,[](auto&,auto&,auto& x,auto& y){x.table[2].raw=y.table[2].raw=52;});
        fault("Competing mode",S::External,[](auto&,auto&,auto& x,auto& y){x.modeChanged=y.modeChanged=true;});
        for(auto pair:{std::pair{"Unauthorized",&Conditions::authorized},{"Conflicting owner",&Conditions::owner},
                {"Wrong firmware",&Conditions::identity},{"AC loss",&Conditions::ac},{"Sensors unavailable",&Conditions::sensors},
                {"Resume or gap",&Conditions::continuous}}){
            Conditions c;c.*pair.second=false;
            record("Entry checks",pair.first,ticket(a,b,Leg::Trial,c).isEmpty()?S::Unknown:S::Starting,S::Unknown);
            fault(pair.first,S::Unknown,[&](auto&,auto& cfg,auto&,auto&){cfg=c;});
        }
    }
};
} // namespace curves::lab
