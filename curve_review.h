// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "profiles.h"
#include "tray_status.h"
#include "rehearsal.h"

namespace curves {
static QStringList reasons(){
    return {"The active submode and temperature input are unresolved.",
        "No verified way to isolate an incomplete table or undo an interrupted change.",
        "Minimum spin-up duty, hot-end limits and the behavior of both fans need physical tests.",
        "Independent cooling recovery and exact restoration of the original mode remain unproven."};
}
static const lab::Results& fixtures(){static const lab::Results suite;return suite;}

struct Watch {
    Document seen;
    QString reason;
    bool historical=false;
    void reset(const Document& obs,bool old=false){
        seen=obs;reason.clear();historical=old;
    }
    void inspect(const QJsonObject& s,bool stale){
        if(!seen.loaded || !reason.isEmpty())return;
        const auto p=seen.payload(),id=p["identity"].toObject(),c=p["controller"].toObject();
        const auto evidence=p["evidence"].toObject(),ctx=p["context"].toObject();
        const auto around=evidence["status_observations"].toArray();
        // A sampler status cached before a manual comparison may describe the
        // previous state. Wait for its normal refresh to compare these fields.
        const bool older=!historical&&around.size()==2&&s["controller_observation"].isDouble()&&
            s["controller_observation"].toInteger()<around[1].toInteger()&&
            s["boot_s"].toDouble()*1000.-evidence["started_boot_ms"].toDouble()<40000.;
        auto differs=[&](const QJsonObject& src,QString key,QString target={}){
            auto v=src.value(key);
            return !v.isUndefined()&&!v.isNull() && v!=s[target.isEmpty()?key:target];
        };
        if(stale || s["gap"].toBool() || s["new_suspends"].toInt()>0)reason="Monitoring interrupted";
        else if(!s["sensor_module"].toBool() || !s["snapshot_supported"].toBool() ||
                !s["fan_flags"].isObject() || !s["controller_age_s"].isDouble() ||
                s["controller_age_s"].toInt(99)>35)reason="Status unavailable";
        else if(differs(id,"kernel")||differs(id,"product_name","model")||differs(id,"bios_version","bios")||
            differs(id,"version","driver_version")||differs(id,"srcversion","driver_srcversion")||
            differs(id,"ec_firmware_release")||differs(evidence,"boot_fingerprint")||
            differs(evidence,"suspends","suspends_since_boot"))reason="System or session changed";
        else if(!s["thermal"]["rpm"]["fan1"].isDouble()||!s["thermal"]["rpm"]["fan2"].isDouble()||
                !s["thermal"]["package_c"].isDouble())reason="Sensor missing";
        else if(!s["ac_online"].isDouble())reason="Power source unknown";
        else if(differs(ctx,"ac_online"))reason="Power source changed";
        else if(!older&&!legacy(seen) && (differs(c,"flags","fan_flags")||differs(c,"fan1_raw")))reason="Fan status changed";
        else if(!older&&(differs(c,"charge_mode_raw")||differs(c,"charge_limit")))reason="Charge status changed";
        else if(ctx["profile"].isString()&&!s["power_profile"].isString())reason="Power profile unavailable";
        else if(differs(ctx,"profile","power_profile")||differs(ctx,"turbo_disabled")||differs(ctx,"dynamic_boost")||
                differs(ctx,"max_perf_pct")||differs(ctx,"min_perf_pct")||differs(ctx,"policies")||
                differs(ctx,"package_limits_w"))reason="Power policy changed";
    }
    // A changed session invalidates comparisons. Keep that latch even when the
    // tray can explain the reference age without implying a thermal incident.
    deskTray::Reference trayReference(const QJsonObject& s)const{
        if(reason.isEmpty())return {};
        if(reason!="System or session changed"||!historical)return {reason,true};
        const auto p=seen.payload(),id=p["identity"].toObject(),proof=p["evidence"].toObject();
        auto differs=[&](QString key,QString live){
            return !id.value(key).isNull()&&id.contains(key)&&id.value(key)!=s[live];
        };
        if(differs("product_name","model")||differs("bios_version","bios")||
           differs("ec_firmware_release","ec_firmware_release")||differs("version","driver_version")||
           differs("srcversion","driver_srcversion"))return {"Device, firmware or driver differs",true};
        auto ctl=p["controller"].toObject();
        if(!s["sensor_module"].toBool()||!s["snapshot_supported"].toBool()||
           !s["fan_flags"].isObject()||s["controller_age_s"].toInt(99)>35)return {"Controller data unavailable",true};
        if(!s["thermal"]["rpm"]["fan1"].isDouble()||!s["thermal"]["rpm"]["fan2"].isDouble())
            return {"Fan reading missing",true};
        if(ctl.value("flags")!=s["fan_flags"]||ctl.value("fan1_raw")!=s["fan1_raw"])
            return {"Fan status differs from snapshot",true};
        if(ctl.value("charge_mode_raw")!=s["charge_mode_raw"]||ctl.value("charge_limit")!=s["charge_limit"])
            return {"Charge settings differ from snapshot",true};
        if(!s["kernel"].isString()||!s["boot_fingerprint"].isString()||!s["suspends_since_boot"].isDouble())
            return {"Session identity unavailable",true};
        if(differs("kernel","kernel"))return {"Snapshot from another kernel",false};
        if(proof.value("boot_fingerprint")!=s["boot_fingerprint"])return {"Snapshot from another boot",false};
        if(proof.value("suspends")!=s["suspends_since_boot"])return {"Snapshot predates resume",false};
        return {reason,true};
    }
    QString description()const{
        if(!seen.loaded)return "No table comparison yet. Use Compare now to request two readbacks.";
        auto time=QDateTime::fromString(seen.payload().value("captured_at").toString(),Qt::ISODate).toLocalTime();
        QString text=(historical?"Saved snapshot":"Last comparison")+QString("   ·   ")+time.toString("dd MMM yyyy, HH:mm:ss");
        if(!reason.isEmpty())text+="   ·   "+reason+"   ·   Recheck";
        return text;
    }
};

// This identifies file evidence only. No result or combination of results can
// authorize an operation. Firmware recovery requires independent validation.
struct Evidence {
    bool bracket=false,module=false,session=false,baseline=false;
    QStringList limits;
    Evidence(const Document& d,const Watch& w){
        const auto p=w.seen.payload(),ev=p["evidence"].toObject();
        const auto around=ev["status_observations"].toArray(),pair=p["observations"].toArray();
        bracket=ev["status_bracket_matches"]==true&&around.size()==2&&pair.size()==2&&
            around[0].toInteger()>0&&around[0].toInteger()<pair[0].toInteger()&&
            pair[1].toInteger()<around[1].toInteger()&&ev["elapsed_ms"].toInt(-1)>0&&
            ev["elapsed_ms"].toInt()<=12000;
        // A DKMS build varies with the kernel and local signing key.
        // Never label a local artifact as audited by this source release.
        module=false;
        session=ev["boot_fingerprint"].toString().size()==64&&ev["suspends"].toInteger(-1)>=0;
        if(!w.seen.loaded)limits<<"No firmware comparison.";
        else{
            const Comparison diff(d,w.seen);
            baseline=!legacy(d)&&!legacy(w.seen)&&diff.fields.isEmpty()&&diff.unknown.isEmpty()&&diff.tableMatch();
            if(!baseline)limits<<"Baseline differs or lacks comparable fields.";
            if(!module)limits<<"This build has no independently audited local kernel module.";
            if(!bracket||!session)limits<<"Incomplete capture or session evidence.";
            if(w.historical)limits<<"Saved file only.";
            if(!w.reason.isEmpty())limits<<w.reason;
            if(p["context"]["ac_online"].toInt()!=1)limits<<"AC not confirmed.";
            auto rpm=p["context"]["rpm"].toObject();
            if(rpm["fan1"].toInt()<=0||rpm["fan2"].toInt()<=0)limits<<"Both fans need positive RPM readings.";
        }
    }
    QJsonObject json()const{
        return {{"status_bracket",bracket},{"audited_file_ids",module},{"session_fields",session},
            {"comparable_fields_match",baseline},{"limitations",QJsonArray::fromStringList(limits)},
            {"active_submode_verified",false},{"recovery_verified",false},{"hardware_apply",false}};
    }
};

static QJsonObject report(const Document& d,const Review& r,const Watch& w){
    QJsonObject obj{{"schema","aorus-desk.review.v1"},{"created_at",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {"baseline_sha256",d.baseline["sha256"]},{"baseline",d.baseline},{"draft_points",encodeTable(d.draft)},
        {"review",r.json(d)},{"evidence",Evidence(d,w).json()},
        {"blockers",QJsonArray::fromStringList(reasons())},{"simulation",fixtures().json()},
        {"hardware_apply",false},{"comparison_status",w.description()}};
    if(w.seen.loaded){
        obj["observation"]=w.seen.baseline;
        obj["comparison"]=Comparison(d,w.seen).json();
        obj["historical"]=w.historical;
        obj["invalidated_by"]=w.reason;
    }
    if(!r.model.rows.isEmpty()&&r.model.possible()){
        lab::Results checked(false);
        for(bool buffered:{true,false}){
            checked.exercise(d.original,d.draft,r.model.forward,lab::Leg::Trial,buffered);
            checked.exercise(d.draft,d.original,r.model.reverse,lab::Leg::Return,buffered);
        }
        obj["selected_simulation"]=checked.json();
    }
    return seal(obj);
}

#ifndef DESK_TEST
static int offlineTool(const QStringList& args){
    auto error=[](const QString& why){fprintf(stderr,"%s\n",qPrintable(why));return 2;};
    bool archive=args.at(1)=="--archive-profile";
    if(archive?args.size()!=4:!(args.size()==3 || args.size()==5 || args.size()==7))
        return error("Use --review-file DRAFT [--compare-file SNAPSHOT] [--replay-file JSONL] or --archive-profile NAME DRAFT.");
    Document d;
    auto issue=d.open(args[archive?3:2]);if(!issue.isEmpty())return error(issue);
    if(archive){
        if(!d.isDraft)return error("Choose an existing offline draft.");
        ProfileStore store(home()+"Fan profiles");Version created;
        issue=store.commit(d,{},ProfileStore::Change::Create,created,args[2],true);
        if(!issue.isEmpty())return error(issue);
        if(!d.reference)store.remember(created);
        puts(qPrintable(created.path));return 0;
    }
    Watch w;
    Replay replay;
    for(int i=3;i<args.size();i+=2){
        if(args[i]=="--compare-file"&&!w.seen.loaded){
            Document observed;issue=observed.open(args[i+1]);
            if(!issue.isEmpty())return error(issue);
            if(observed.isDraft)return error("Compare against a saved snapshot.");
            w.reset(observed,true);
        }else if(args[i]=="--replay-file"&&replay.duration==0){
            QFile f(args[i+1]);
            if(!QFileInfo(f).isFile()||!f.open(QIODevice::ReadOnly))return error("Cannot open the workload.");
            const auto end=f.size();
            while(f.pos()<end){
                auto bytes=f.readLine(std::min<qint64>(262145,end-f.pos()+1));
                if(bytes.isEmpty()||bytes.size()>=262144)return error("Invalid recording.");
                replay.append(QJsonDocument::fromJson(bytes).object(),d.original,d.draft);
            }
            if(replay.duration<=0)return error("Insufficient replay data.");
        }else return error("Unknown or repeated offline option.");
    }
    auto file=report(d,Review(d),w);
    if(replay.duration>0){
        auto payload=file["payload"].toObject();payload["replay"]=replay.comparison(d.original,d.draft);
        file=seal(payload);
    }
    auto data=QJsonDocument(file).toJson();
    return fwrite(data.constData(),1,data.size(),stdout)==size_t(data.size())?0:1;
}
#endif
} // namespace curves
