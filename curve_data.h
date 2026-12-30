// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include <array>
#include <cmath>

namespace curves {
constexpr int N=15, MaxDuty=229;
struct Point{
    int c=0,raw=0;
    bool operator==(const Point&)const=default;
    int word()const{return c+(raw<<8);}
};
using Table=std::array<Point,N>;
// Each GCC-format document carries its own seven anchors and repeated tail.
inline constexpr int gccPoints=7;
inline constexpr auto gccSchema="aorus-desk.gcc-reference.v1";
inline constexpr auto gccDraftSchema="aorus-desk.gcc-draft.v1";

static QString sha(const QJsonObject& p){
    return QString::fromLatin1(QCryptographicHash::hash(
        QJsonDocument(p).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex());
}
static QJsonObject seal(const QJsonObject& p){
    return {{"payload",p},{"sha256",sha(p)}};
}
static bool verified(const QJsonObject& d){
    return d["payload"].isObject() && d["sha256"].toString()==sha(d["payload"].toObject());
}
static QJsonArray encodeTable(const Table& t){
    QJsonArray a;
    for(int i=0;i<N;i++)
        a.append(QJsonObject{{"index",i},{"temperature_c",t[i].c},{"duty_raw",t[i].raw},{"raw",t[i].word()}});
    return a;
}
static bool ordered(const Table& t){
    for(int i=0;i<N;i++){
        auto [c,d]=t[i];
        if(c<0 || c>100 || d<0 || d>MaxDuty ||
           (i && (c<t[i-1].c || d<t[i-1].raw)))return false;
    }
    return t.back().raw>0;
}
static bool readTable(const QJsonArray& rows,Table& result){
    if(rows.size()!=N)return false;
    Table t;
    for(int i=0;i<N;i++){
        const auto row=rows.at(i).toObject();
        t[i]={row["temperature_c"].toInt(-1),row["duty_raw"].toInt(-1)};
        if(row["index"].toInt(-1)!=i || t[i].c<0 || t[i].c>100 ||
           t[i].raw<0 || t[i].raw>MaxDuty || row["raw"].toInt(-1)!=t[i].word())return false;
    }
    if(!ordered(t))return false;
    result=t;return true;
}
static bool guarded(const Table& t,const Table& base){
    if(!ordered(t))return false;
    for(int i=0;i<N;i++){
        if(base[i].c>=80 && (t[i].c>base[i].c || t[i].raw<base[i].raw))return false;
        if(t[i].raw==0 && base[i].raw>0)return false;
    }
    return true;
}
static bool validGccDraft(const Table& t){
    if(!ordered(t) || !t[1].raw)return false;
    for(int i=gccPoints;i<N;i++)if(t[i]!=t[gccPoints-1])return false;
    return true;
}
static std::pair<Point,Point> bounds(const Table& t,const Table& base,int i){
    Point lower=i?t[i-1]:Point{0,0};
    Point upper=i<N-1?t[i+1]:Point{100,MaxDuty};
    if(base[i].raw>0)lower.raw=std::max(lower.raw,1);
    if(base[i].c>=80){
        lower.raw=std::max(lower.raw,base[i].raw);
        upper.c=std::min(upper.c,base[i].c);
    }
    return {lower,upper};
}
static double estimate(const Table& t,double temperature){
    // CPU-only linear preview. At a vertical step use the higher request.
    if(temperature<t.front().c)return t.front().raw;
    for(int i=1;i<N;i++){
        if(temperature<t[i].c){
            const auto &a=t[i-1],&b=t[i];
            return a.raw+(temperature-a.c)*(b.raw-a.raw)/(b.c-a.c);
        }
    }
    return t.back().raw;
}
struct Document{
    QJsonObject baseline;
    Table original{},draft{},gccOriginal{};
    bool loaded=false;
    QString source;
    bool isDraft=false,reference=false,gccDraft=false;
    bool windows()const{return reference||gccDraft;}
    int rows()const{return windows()?gccPoints:N;}
    const Table& resetTable()const{return windows()?gccOriginal:original;}
    bool valid()const{
        if(windows()&&!validGccDraft(gccOriginal))return false;
        if(reference)return !gccDraft&&draft==gccOriginal;
        return gccDraft?validGccDraft(draft):guarded(draft,original);
    }
    std::pair<Point,Point> limits(int i)const{
        if(!windows())return bounds(draft,original,i);
        auto lo=i?draft[i-1]:Point{};
        if(i)lo.raw=std::max(lo.raw,1);
        return {lo,i+1<gccPoints?draft[i+1]:Point{100,MaxDuty}};
    }
    void setPoint(int i,Point p){
        if(i<0||i>=rows()||reference)return;
        const auto [lo,hi]=limits(i);
        draft[i]={std::clamp(p.c,lo.c,hi.c),std::clamp(p.raw,lo.raw,hi.raw)};
        if(gccDraft && i==gccPoints-1)std::fill(draft.begin()+gccPoints,draft.end(),draft[i]);
    }
    QJsonObject payload()const{return baseline["payload"].toObject();}
    QJsonObject draftFile()const{
        QJsonObject data{{"schema",reference?gccSchema:gccDraft?gccDraftSchema:"aorus-desk.draft.v1"},
            {"created_at",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
            {"baseline",baseline},{"points",encodeTable(draft)}};
        if(windows())data["gcc_original"]=encodeTable(gccOriginal);
        return seal(data);
    }
    QString decode(const QJsonObject& file,const QString& path){
        if(!verified(file))return "The file checksum does not match. The current draft is unchanged.";
        const auto body=file["payload"].toObject();
        const bool gcc=body["schema"]==gccSchema;
        const bool customGcc=body["schema"]==gccDraftSchema;
        const bool edited=gcc || customGcc || body["schema"]=="aorus-desk.draft.v1";
        const auto snap=edited?body["baseline"].toObject():file;
        if(!verified(snap))return "The original snapshot checksum is invalid.";
        const auto p=snap["payload"].toObject();
        const auto controller=p["controller"].toObject(),id=p["identity"].toObject();
        const auto ids=p["observations"].toArray();
        const bool legacy=p["schema"]=="aorus-desk.firmware.v1";
        const int mode=controller["mode_code"].toInt(-1);
        const int speed=controller[legacy?"auto_parameter_raw":"fan1_raw"].toInt(-1);
        const int cm=controller["charge_mode"].toInt(-1),limit=controller["charge_limit"].toInt(-1);
        const QStringList modes={"Normal","Silent","Gaming","Custom","Auto","Fixed","Custom family","Unresolved"};
        if(!legacy){
            const auto flags=controller["flags"].toObject();
            int packed=0,bit=1;
            for(auto name:{"CRAF","FANB","TENF","ADJF","TFAN","GFAN"}){
                int v=flags[name].toInt(-1);
                if(v!=0 && v!=1)return "Missing or invalid FF2 status flags.";
                packed|=bit*v;bit<<=1;
            }
            int reported=(packed&4) && !(packed&3)?6:packed==1?1:packed==2?2:7;
            if(p["schema"]!="aorus-desk.firmware.v2" || id["ec_firmware_release"]!="3.8" ||
               id["bios_date"]!="01/29/2026" || mode!=reported || controller["submode_verified"]!=false ||
               p["context"]["pwm_raw"].toObject().contains("pwm2"))
                return "This snapshot does not match the corrected FF2 sensor format.";
        }
        if((legacy && mode>5) || !p["matching_reads"].toBool() ||
           !QDateTime::fromString(p["captured_at"].toString(),Qt::ISODate).isValid() ||
           ids.size()!=2 || ids.at(0).toInteger()<=0 || ids.at(0).toInteger()>=ids.at(1).toInteger() ||
           id["board_vendor"]!="GIGABYTE" || id["product_name"]!="AORUS 16X ASG" ||
           id["bios_version"]!="FF2" || id["driver"]!="aorus_desk_sensors" ||
           id["version"]!=(legacy?"2.1.0":"2.1.1") || id["srcversion"].toString().isEmpty() ||
           id["upstream"]!="0fe01a8b836122b75479a0e20d579e7414be61b5" ||
           !p["context"].isObject() ||
           id["kernel"].toString().isEmpty() || id["bios_date"].toString().isEmpty() ||
           mode<0 || mode>=modes.size() || modes.at(mode)!=controller["mode"].toString() ||
           speed<0 || speed>255 || (cm!=0&&cm!=1) || limit<60 || limit>100 ||
           (controller["charge_mode_raw"].toInteger(-1)>>2)!=cm)
            return "This file lacks a matching 16X ASG / FF2 firmware snapshot.";
        Table base{},target{};
        if(!p["curve_valid"].toBool() || !readTable(controller["points"].toArray(),base))
            return "The 15 firmware points could not be validated. No values were corrected or substituted.";
        target=base;
        Table imported{};
        if(edited && !readTable(body["points"].toArray(),target))
            return "Invalid curve data.";
        if(gcc || customGcc){
            // A standalone reference can establish its own reset point. An
            // edited file must carry the original explicitly.
            if(gcc && !body.contains("gcc_original"))imported=target;
            else if(!readTable(body["gcc_original"].toArray(),imported))
                return "This draft needs the original seven-point GCC curve.";
            if(!validGccDraft(imported)||!validGccDraft(target)||(gcc&&target!=imported))
                return "Invalid GCC curve or modified reference.";
        }else if(edited&&!guarded(target,base))
            return "Invalid draft. Check all 15 points, their order and the protected high-temperature region.";
        gccOriginal=imported;
        baseline=snap;original=base;draft=target;loaded=true;source=path;isDraft=edited;reference=gcc;gccDraft=customGcc;
        return {};
    }
    QString open(const QString& path){
        QFile f(path);
        if(!QFileInfo(path).isFile() || !f.open(QIODevice::ReadOnly))return "Cannot open the selected file.";
        if(f.size()>262144)return "Select a snapshot or draft under 256 KiB. For sensor recordings use Replay.";
        return decode(QJsonDocument::fromJson(f.readAll()).object(),path);
    }
};
// Never overwrite a snapshot or a previous draft, including via a symlink.
static QString writeNew(const QString& path,const QJsonObject& object,bool snapshot){
    QFile file(path);
    if(!file.open(QIODevice::WriteOnly|QIODevice::NewOnly,QFileDevice::ReadOwner|QFileDevice::WriteOwner))
        return "Choose a new file name. "+file.errorString();
    auto bytes=QJsonDocument(object).toJson(QJsonDocument::Indented);
    if(file.write(bytes)!=bytes.size()||!file.flush()){
        file.remove();return "The file could not be written completely.";
    }
    file.close();
    if(!file.open(QIODevice::ReadOnly)||file.readAll()!=bytes)return "The saved file failed verification.";
    file.close();
    if(snapshot && !file.setPermissions(QFileDevice::ReadOwner))
        return "The snapshot was saved, but could not be marked read-only.";
    return {};
}
struct Replay{
    static constexpr int bins=10;
    std::array<double,bins> seconds{},baseline{},draft{};
    qint64 count=0,gaps=0;
    double duration=0,peak=-1,totalOld=0,totalNew=0;
    double more=0,less=0,atPeak=0,travelOld=0,travelNew=0;
    int directionOld=0,directionNew=0,turnsOld=0,turnsNew=0;
    static void movement(double delta,double& travel,int& direction,int& turns){
        if(std::abs(delta)<1e-8)return;
        int next=delta>0?1:-1;
        if(direction && direction!=next)++turns;
        direction=next;travel+=std::abs(delta);
    }
    double prev=NAN,prevC=NAN;
    QJsonObject comparison(const Table& a,const Table& b)const{
        if(duration<=0)return {};
        QJsonArray bands;
        for(int i=0;i<bins;i++){
            QJsonObject row{{"from_c",10*i},{"seconds",seconds[i]}};
            if(seconds[i]>0){
                row["original_raw"]=baseline[i]/seconds[i];row["draft_raw"]=draft[i]/seconds[i];
            }
            bands<<row;
        }
        return {{"model","CPU package temperature, linear interpolation, preceding sample weighted by time."},
            {"original",encodeTable(a)},{"draft",encodeTable(b)},{"samples",count},{"gaps",gaps},
            {"seconds",duration},{"peak_c",peak},{"time_higher_s",more},{"time_lower_s",less},{"time_at_draft_peak_s",atPeak},
            {"original_mean_raw",totalOld/duration},{"draft_mean_raw",totalNew/duration},
            {"original_movement",travelOld},{"draft_movement",travelNew},{"original_reversals",turnsOld},
            {"draft_reversals",turnsNew},{"bands",bands},{"hardware_apply",false}};
    }
    void append(const QJsonObject& row,const Table& a,const Table& b){
        double t=row["boot_s"].toDouble(NAN),c=row["thermal"]["package_c"].toDouble(NAN);
        if(!std::isfinite(t)){
            auto stamp=QDateTime::fromString(row["sample_time"].toString(),Qt::ISODate);
            if(stamp.isValid())t=stamp.toMSecsSinceEpoch()/1000.;
        }
        const double dt=t-prev;
        bool usable=std::isfinite(c)&&c>0&&c<=125&&std::isfinite(t);
        if(usable && std::isfinite(prevC) && dt>0 && dt<=5.5 && !row["gap"].toBool()){
            int k=std::clamp(int(prevC/10),0,bins-1);
            double orig=estimate(a,prevC),edit=estimate(b,prevC);
            seconds[k]+=dt;baseline[k]+=orig*dt;draft[k]+=edit*dt;
            totalOld+=orig*dt;totalNew+=edit*dt;duration+=dt;
            if(edit>orig)more+=dt;
            if(edit<orig)less+=dt;
            if(edit>=b.back().raw)atPeak+=dt;
            movement(estimate(a,c)-orig,travelOld,directionOld,turnsOld);
            movement(estimate(b,c)-edit,travelNew,directionNew,turnsNew);
        }else{
            if(std::isfinite(prevC))gaps++;
            directionOld=directionNew=0;
        }
        if(usable){count++;peak=std::max(peak,c);}
        prev=usable?t:NAN;prevC=usable?c:NAN;
    }
};
} // namespace curves
