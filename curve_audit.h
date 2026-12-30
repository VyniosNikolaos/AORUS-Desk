// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "curve_data.h"
#include <bit>
#include <vector>

namespace curves {
static QString pairText(const Point& p){return QString("%1 °C / %2").arg(p.c).arg(p.raw);}
static QStringList flagNames(const QJsonObject& flags){
    QStringList names;
    for(const auto& k:flags.keys())if(flags[k].toInt()==1)names<<k;
    return names;
}
static bool legacy(const Document& doc){return doc.payload().value("schema")=="aorus-desk.firmware.v1";}

// Pure model. Each bit selects an entire final row instead of the original.
// A path never traverses an unordered state. Reverse edges undo the same change.
struct Transition {
    QList<int> rows;
    QList<int> forward,reverse;
    int mixtures=0,orderedCount=0,reachable=0,reversible=0,firstConflict=-1;
    qint64 orders=0,returns=0;
    bool possible()const{return rows.isEmpty() || (orders>0 && returns>0);}
    explicit Transition(const Table& a,const Table& b){
        for(int i=0;i<N;i++)if(a[i]!=b[i])rows<<i;
        const int n=rows.size();
        mixtures=1<<n;
        std::vector<unsigned char> ok(mixtures,0);
        std::vector<qint64> paths(mixtures,0),undo(mixtures,0);
        const auto monotone=[](Point x,Point y){return x.c<=y.c && x.raw<=y.raw;};
        for(int i=0;i+1<N;i++)
            if(!monotone(b[i],a[i+1]) && !monotone(a[i],b[i+1])){
                firstConflict=i;break;
            }
        for(int m=0;m<mixtures;m++){
            Table t=a;
            for(unsigned bits=m;bits;bits&=bits-1){
                int i=rows.at(std::countr_zero(bits));t[i]=b[i];
            }
            if(!ordered(t))continue;
            ++orderedCount;ok[m]=1;
            if(m==0)paths[m]=1;
            for(unsigned bits=m;bits;bits&=bits-1)
                paths[m]+=paths[m^(bits & -bits)];
            if(paths[m])++reachable;
        }
        // Count legal ways back from each state independently of the forward choice.
        for(int m=0;m<mixtures;m++){
            if(!ok[m])continue;
            if(m==0)undo[m]=1;
            for(int j=0;j<n;j++)if(m&(1<<j))undo[m]+=undo[m^(1<<j)];
            if(paths[m] && undo[m])++reversible;
        }
        if(!n)return; // A no-op needs neither an update nor a rollback.
        orders=paths.back();returns=undo.back();
        if(!possible())return;
        int m=mixtures-1;
        while(m){
            for(int j=0;j<n;j++)if((m&(1<<j)) && paths[m^(1<<j)]){
                reverse<<rows[j]+1;
                forward.prepend(rows[j]+1);
                m^=1<<j;break;
            }
        }
    }
    QString conflictText(const Table& a,const Table& b)const{
        if(firstConflict<0)return possible()?"":"No order keeps both columns nondecreasing.";
        int i=firstConflict;
        auto invalid=[](Point left,Point right){
            return left.c>right.c?QString("%1 °C would precede %2 °C").arg(left.c).arg(right.c):
                QString("raw duty would fall from %1 to %2").arg(left.raw).arg(right.raw);
        };
        return QString("Points %1 and %2 conflict. With %1 first, %3. With %2 first, %4.")
            .arg(i+1).arg(i+2).arg(invalid(b[i],a[i+1]),invalid(a[i],b[i+1]));
    }
    QJsonObject json()const{
        QJsonArray f,r;for(int i:forward)f<<i;for(int i:reverse)r<<i;
        return {{"changed",int(rows.size())},{"mixtures",mixtures},{"ordered",orderedCount},
            {"reachable",reachable},{"reversible",reversible},{"forward_orders",orders},{"return_orders",returns},
            {"example_forward",f},{"example_return",r},{"conflict_at",firstConflict+1},
            {"model","Whole rows, one replacement each. Structural order only."}};
    }
};

struct Review {
    Transition model;
    QStringList warnings;
    std::array<QStringList,N> notes;
    double maxSlope=0,baseSlope=0;
    int belowUntil=-1,belowFrom=-1;
    bool repeat=false,hot=false,edge=false;
    explicit Review(const Document& d):model(d.original,d.draft){
        auto& a=d.original;auto& b=d.draft;
        for(int i=0;i<N;i++){
            if(i){
                if(b[i].c==b[i-1].c){
                    repeat=true;notes[i-1]<<"Repeated temperature";notes[i]<<"Repeated temperature";
                }else maxSlope=std::max(maxSlope,double(b[i].raw-b[i-1].raw)/(b[i].c-b[i-1].c));
                if(a[i].c!=a[i-1].c)
                    baseSlope=std::max(baseSlope,double(a[i].raw-a[i-1].raw)/(a[i].c-a[i-1].c));
            }
            if(i==model.firstConflict || (model.firstConflict>=0 && i==model.firstConflict+1))
                notes[i]<<"Ordering conflict";
            if(a[i]==b[i])continue;
            if(i==0 || i==N-1){edge=true;notes[i]<<"Endpoint";}
            if(a[i].c>=80 || b[i].c>=80){hot=true;notes[i]<<"Hot end";}
            if(b[i].raw<a.front().raw)notes[i]<<"Below original minimum";
            if(b[i].raw==MaxDuty)notes[i]<<"Upper limit";
            if(b[i].c<a[i].c)notes[i]<<"Earlier";
            if(b[i].c>a[i].c)notes[i]<<"Later";
            if(b[i].raw>a[i].raw)notes[i]<<"Higher raw";
            if(b[i].raw<a[i].raw)notes[i]<<"Lower raw";
        }
        // Both profiles are piecewise linear at integer temperatures. Also inspect
        // left limits so a repeated-temperature step cannot hide a decrease.
        for(int t=0;t<=100;t++){
            bool lower=estimate(b,t)<estimate(a,t)-1e-8;
            if(t>0)lower|=estimate(b,t-1e-6)<estimate(a,t-1e-6)-1e-8;
            if(lower){if(belowFrom<0)belowFrom=t;belowUntil=t;}
        }
        if(!model.possible())warnings<<model.conflictText(a,b);
        if(b.front().raw<a.front().raw)
            warnings<<QString("Minimum request falls from %1 to %2 raw. Fan restart margin is unverified.").arg(a.front().raw).arg(b.front().raw);
        else if(belowFrom>=0)warnings<<QString("The draft falls below the original near %1 °C.").arg(belowFrom);
        if(repeat)warnings<<"Repeated temperatures need a firmware-specific review.";
        if(edge || hot)warnings<<"Endpoints or protective high-temperature points have changed.";
        auto start=[](const Table& t){for(auto p:t)if(p.raw==MaxDuty)return p.c;return 101;};
        if(start(b)<start(a))warnings<<QString("The draft reaches %1 raw at %2 °C. That range has no sustained-duty qualification.")
            .arg(MaxDuty).arg(start(b));
        if(legacy(d))warnings<<"The old mode and PWM 2 fields are unreliable. Only compare the stored points.";
    }
    QJsonObject json(const Document& d)const{
        QJsonArray rows;
        for(int i=0;i<N;i++)rows<<QJsonObject{{"point",i+1},{"original_raw_word",d.original[i].word()},
            {"draft_raw_word",d.draft[i].word()},{"notes",QJsonArray::fromStringList(notes[i])}};
        return {{"transition",model.json()},{"warnings",QJsonArray::fromStringList(warnings)},
            {"rows",rows},{"original_steepest_raw_per_degree",baseSlope},
            {"draft_steepest_raw_per_degree",maxSlope},{"legacy_source",legacy(d)},
            {"nondecreasing",ordered(d.draft)},{"passes_editor_bounds",guarded(d.draft,d.original)},
            {"hardware_apply",false},{"qualification","Unavailable. Independent isolation, fallback and physical recovery unverified."}};
    }
};

struct Comparison {
    QStringList fields,unknown;
    QList<int> baselineRows,draftRows;
    QJsonArray rowData,details;
    bool tableMatch() const{return baselineRows.isEmpty();}
    Comparison(const Document& d,const Document& observed){
        for(int i=0;i<N;i++){
            if(d.original[i]!=observed.original[i])baselineRows<<i+1;
            if(d.draft[i]!=observed.original[i])draftRows<<i+1;
            rowData<<QJsonObject{{"point",i+1},{"stored",observed.original[i].word()},
                {"original",d.original[i].word()},{"draft",d.draft[i].word()}};
        }
        const auto first=d.payload(),last=observed.payload();
        auto detail=[&](const QString& name,const QJsonValue& a,const QJsonValue& b){
            bool missing=a.isNull()||a.isUndefined()||b.isNull()||b.isUndefined();
            if(missing)unknown<<name;
            else if(a!=b)fields<<name;
            details<<QJsonObject{{"field",name},{"original",a},{"observed",b},
                {"status",missing?"Unavailable":a!=b?"Changed":"Match"}};
        };
        auto compare=[&](QString section,QStringList keys){
            for(auto& k:keys){
                detail(k,first[section][k],last[section][k]);
            }
        };
        compare("identity",{"product_name","bios_version","bios_date","board_vendor","driver","kernel",
                            "version","srcversion","ec_firmware_release"});
        compare("controller",{"charge_mode_raw","charge_limit"});
        compare("context",{"ac_online","turbo_disabled","dynamic_boost","min_perf_pct","max_perf_pct",
                           "policies","profile","package_limits_w"});
        if(legacy(d)||legacy(observed))detail("legacy mode",QJsonValue(),QJsonValue());
        for(auto name:{"CRAF","FANB","TENF","ADJF","TFAN","GFAN"})
            detail(name,first["controller"]["flags"][name],last["controller"]["flags"][name]);
        compare("controller",{"fan1_raw"});
        compare("evidence",{"boot_fingerprint","suspends","module_sha256","dsdt_sha256_expected"});
    }
    QJsonObject json()const{
        return {{"changed_fields",QJsonArray::fromStringList(fields)},{"details",details},
            {"unavailable_fields",QJsonArray::fromStringList(unknown)},{"table",rowData},
            {"matches_original_points",tableMatch()},{"matches_draft_points",draftRows.isEmpty()}};
    }
};
} // namespace curves
