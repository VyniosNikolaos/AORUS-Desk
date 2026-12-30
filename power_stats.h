// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "power_plan.h"
#include <QtWidgets>

namespace powerplan {
using Reading=QJsonObject;
inline QString title(int i){return QString::fromLatin1(names.at(i));}
inline QString timeText(double seconds){
    if(seconds<0 || !std::isfinite(seconds))return "—";
    if(seconds<59.95)return QString::number(seconds,'f',1)+" s";
    const auto t=qRound64(seconds);
    if(t<3600)return QString("%1m %2s").arg(t/60).arg(t%60,2,10,QChar('0'));
    return QString("%1h %2m %3s").arg(t/3600).arg(t/60%60,2,10,QChar('0')).arg(t%60,2,10,QChar('0'));
}
inline QString prefText(int i){
    static const QStringList labels={"Power saving","Favor efficiency","Favor performance","Performance"};
    return labels.value(i,"Mixed");
}
inline QString ghz(int mhz){return QString::number(mhz/1000.,'f',1);}
inline QString range(const State& cpu,int group){
    int lo=6000,hi=0;
    for(int i=0;i<count;i++)if((protectedCpu(i)?1:i<16?0:2)==group){
        lo=std::min(lo,cpu[i].mhz);hi=std::max(hi,cpu[i].mhz);
    }
    if(!hi)return "—";
    return hi==lo?ghz(hi):ghz(lo)+"–"+ghz(hi);
}
inline QString limits(const State& cpu){
    return QString("P %1    ·    Guarded %2    ·    E %3 GHz").arg(range(cpu,0),range(cpu,1),range(cpu,2));
}
inline int commonHint(const State& cpu){
    for(auto c:cpu)if(c.epp!=cpu.front().epp)return -1;
    return cpu.front().epp;
}
inline QString policyId(const State& cpu){
    const auto bytes=QByteArray::fromStdString(Plan{0,cpu}.encode());
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}
inline std::optional<State> decodePolicies(const Reading& s){
    State state{};
    int n=0;
    if(s["model"]!="AORUS 16X ASG"||s["cpu_driver"]!="intel_pstate"||
       s["turbo_disabled"].toInt(-1)!=0 || (s["ac_online"].toInt(-1)!=1&&s["ac_online"].toInt(-1)!=0))return {};
    for(QJsonValue group:s["policies"].toArray()){
        if(group["governor"]!="powersave")return {};
        const int e=hint(group["epp"].toString().toStdString()),mhz=group["max_mhz"].toInt(-1);
        for(auto index:group["policies"].toArray()){
            const int i=index.toInt(-1);
            if(i<0||i>=count||state[i].mhz||e<0||mhz<800||mhz>hardware(i))return {};
            state[i]={mhz,e};n++;
        }
    }
    if(n!=count)return {};
    return state;
}
struct Summary {
    double seconds=0,thermalS=0,throttle=0,peak=-1,weighted=0,temps=0;
    double fans[2]{},fanS[2]{},power=0,powerS=0;
    double ram=0,ramS=0,ramPeak=-1,ramPower=0,ramPowerS=0;
    double dimm=0,dimmS=0,dimmPeak=-1;
    struct Energy{
        double joules=0,covered=0;
        void add(QJsonValue v,double dt){
            if(v.isDouble()&&v.toDouble()>=0){joules+=dt*v.toDouble();covered+=dt;}
        }
        QJsonValue wh()const{return covered>0?QJsonValue(joules/3600):QJsonValue();}
    };
    Energy discharge,graphics,platform,cores,igpu;
    int intervals=0;
    void append(const Reading& r,double dt){
        if(dt<0.05||dt>5.5||r["gap"].toBool())return;
        seconds+=dt;++intervals;
        const auto t=r["thermal"]["package_c"];
        if(t.isDouble()&&t.toDouble()>0){
            peak=std::max(peak,t.toDouble());weighted+=dt*t.toDouble();temps+=dt;
        }
        auto ms=r["throttle_ms"];
        if(ms.isDouble()&&ms.toDouble()>=0){thermalS+=dt;throttle+=ms.toDouble();}
        for(int i:{0,1}){
            auto rpm=r["thermal"]["rpm"][i?"fan2":"fan1"];
            if(rpm.isDouble()&&rpm.toDouble()>=0){fans[i]+=rpm.toDouble()*dt;fanS[i]+=dt;}
        }
        auto watts=r["package_w"];
        if(watts.isDouble()&&watts.toDouble()>=0){power+=watts.toDouble()*dt;powerS+=dt;}
        const auto used=r["memory"]["ram_used_gib"];
        if(used.isDouble() && used.toDouble()>=0){
            ram+=used.toDouble()*dt;ramS+=dt;ramPeak=std::max(ramPeak,used.toDouble());
        }
        const auto draw=r["ram_w"];
        if(draw.isDouble() && draw.toDouble()>=0){ramPower+=draw.toDouble()*dt;ramPowerS+=dt;}
        if(r["ac_online"].toInt(-1)==0&&r["battery"]["status"]=="Discharging")
            discharge.add(r["battery"]["flow_w"],dt);
        cores.add(r["cores_w"],dt);igpu.add(r["igpu_w"],dt);
        graphics.add(r["sampled_rtx_w"],dt);platform.add(r["platform_w"],dt);
        const auto hottest=r["thermal"]["spd5118_max_c"];
        if(hottest.isDouble() && hottest.toDouble()>0){
            dimm+=hottest.toDouble()*dt;dimmS+=dt;dimmPeak=std::max(dimmPeak,hottest.toDouble());
        }
    }
    QJsonObject data()const{
        auto mean=[](double sum,double n){return n>0?QJsonValue(sum/n):QJsonValue(QJsonValue::Null);};
        return {{"seconds",seconds},{"intervals",intervals},{"peak",peak>0?QJsonValue(peak):QJsonValue()},
                {"mean",mean(weighted,temps)},{"fan1",mean(fans[0],fanS[0])},{"fan2",mean(fans[1],fanS[1])},
                {"battery_wh",discharge.wh()},{"battery_s",discharge.covered},
                {"gpu_wh",graphics.wh()},{"gpu_s",graphics.covered},
                {"cores_wh",cores.wh()},{"cores_s",cores.covered},{"igpu_wh",igpu.wh()},{"igpu_s",igpu.covered},
                {"platform_wh",platform.wh()},{"platform_s",platform.covered},
                {"ram_wh",ramPowerS>0?QJsonValue(ramPower/3600):QJsonValue()},
                {"cpu_wh",powerS>0?QJsonValue(power/3600):QJsonValue(QJsonValue::Null)},
                {"ms_min",mean(60*throttle,thermalS)},{"watts",mean(power,powerS)},
                {"ram_mean_gib",mean(ram,ramS)},{"ram_peak_gib",ramS>0?QJsonValue(ramPeak):QJsonValue(QJsonValue::Null)},
                {"ram_s",ramS},{"ram_w",mean(ramPower,ramPowerS)},{"ram_w_s",ramPowerS},
                {"dimm_mean_c",mean(dimm,dimmS)},{"dimm_peak_c",dimmS>0?QJsonValue(dimmPeak):QJsonValue(QJsonValue::Null)},
                {"dimm_s",dimmS},
                {"thermal_s",thermalS},{"temp_s",temps},{"fan1_s",fanS[0]},{"fan2_s",fanS[1]},{"watts_s",powerS}};
    }
};
class Records {
    QString root;
    QString save(const QString& name,const QJsonObject& body){
        if(!QDir().mkpath(root,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner))
            return "Cannot create local power data folder.";
        const QString path=root+name;
        if(QFileInfo(path).isSymLink())return "Invalid power file.";
        QSaveFile f(path);
        auto bytes=QJsonDocument(curves::seal(body)).toJson();
        if(!f.open(QIODevice::WriteOnly)||!f.setPermissions(QFile::ReadOwner|QFile::WriteOwner)||
           f.write(bytes)!=bytes.size()||!f.commit())return "Could not save "+name+".";
        return {};
    }
    QString load(const QString& name,QJsonObject& body)const{
        QFile f(root+name);
        if(!f.exists())return {};
        if(QFileInfo(f).isSymLink()||!f.open(QIODevice::ReadOnly)||f.size()>1024*1024)return "Cannot read "+name;
        const auto obj=QJsonDocument::fromJson(f.readAll()).object();
        if(!curves::verified(obj))return "Checksum failed in "+name;
        body=obj["payload"].toObject();return {};
    }
public:
    using Collection=std::array<Plan,profileCount>;
    Collection plans{defaults(0),defaults(1),defaults(2),defaults(3),defaults(4)};
    QJsonArray history;
    QString planIssue,historyIssue;
    explicit Records(const QString& directory):root(directory+"/"){
        QJsonObject body;
        planIssue=load("profiles.json",body);
        if(!body.isEmpty()){
            auto list=body["plans"].toArray();
            Collection updated=plans;
            // Leave four-preset v1 files untouched until an explicit save.
            if(!((body["schema"]=="desk.power.v1"&&list.size()==4)||
                 (body["schema"]=="desk.power.v2"&&list.size()==profileCount)))planIssue="Invalid power profile list.";
            else for(int i=0;i<list.size();i++){
                auto p=Plan::parse(list[i].toString().toStdString());
                if(!p||p->slot!=i){planIssue="Invalid CPU limits. Profile loading blocked.";break;}
                updated[i]=*p;
            }
            if(planIssue.isEmpty())plans=updated;
        }
        body={};historyIssue=load("trials.json",body);
        if(!body.isEmpty()){
            if(body["schema"]!="desk.trials.v1"||!body["runs"].isArray())historyIssue="Invalid trial data.";
            else history=body["runs"].toArray();
        }
    }
    QString savePlan(const Plan& p){
        if(!p.valid()||!planIssue.isEmpty())return "Check the profile data.";
        Collection next=plans;next[p.slot]=p;
        QJsonArray rows;
        for(auto& a:next)rows<<QString::fromStdString(a.encode());
        auto error=save("profiles.json",{{"schema","desk.power.v2"},{"plans",rows}});
        if(error.isEmpty())plans=next;
        return error;
    }
    QString add(const QJsonObject& trial){
        if(!historyIssue.isEmpty())return historyIssue;
        auto list=history;
        list.prepend(trial);
        while(list.size()>200)list.removeLast();
        auto error=save("trials.json",{{"schema","desk.trials.v1"},{"runs",list}});
        if(error.isEmpty())history=list;
        return error;
    }
};
} // namespace powerplan
