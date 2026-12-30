// SPDX-License-Identifier: GPL-3.0-only
// Read-only chart and value helpers. Included after the Desk theme helpers.
#pragma once
#include <ctime>
#include <cmath>

namespace cooling {
using Reading=QJsonObject;
static double bootSeconds(){
    timespec t{};clock_gettime(CLOCK_BOOTTIME,&t);
    return t.tv_sec+1e-9*t.tv_nsec;
}
static QString val(QJsonValue v,QString unit={},int digits=0,double scale=1){
    return v.isDouble()?QString::number(v.toDouble()/scale,'f',digits)+unit:QStringLiteral("—");
}
static QString word(QJsonValue v){return v.toString("—");}
static QString state(QJsonValue v,bool reversed=false){
    if(!v.isDouble())return "Unavailable";
    return bool(v.toInt())!=reversed?"On":"Off";
}
static QString timeAt(const Reading& s){
    const bool fast=s["refresh_ms"].toInt(1000)<1000;
    return QDateTime::fromString(s["sample_time"].toString(),Qt::ISODate).toString(fast?"HH:mm:ss.zzz":"HH:mm:ss");
}
static QString archiveRate(QJsonValue drive){
    return QString::number(drive["poll_s"].toInt(30))+" s";
}
// Round the totals first, then allocate the remaining hundredths. The original
// reading stays at native precision for statistics and exported recordings.
static QJsonObject memoryFigures(const Reading& s){
    auto m=s["memory"].toObject();
    auto balance=[&](QString total,QString part,QString remainder){
        if(!m.value(total).isDouble() || !m.value(part).isDouble() || !m.value(remainder).isDouble())return;
        const auto whole=qRound64(100*m.value(total).toDouble()),used=qRound64(100*m.value(part).toDouble());
        m[total]=whole/100.;m[part]=used/100.;m[remainder]=(whole-used)/100.;
    };
    balance("ram_installed_gib","ram_total_gib","ram_reserved_gib");
    balance("ram_total_gib","ram_used_gib","ram_available_gib");
    balance("swap_total_gib","swap_used_gib","swap_available_gib");
    return m;
}
static QString gib(QJsonValue v){return val(v," GiB",2);}
static QString gpuState(const Reading &s){
    const auto runtime=s["gpu_runtime_after"].toString();
    return runtime=="suspended"?"Idle · power saving":runtime=="active"?"Active":
           runtime=="resuming"?"Waking up":runtime=="suspending"?"Entering idle":"Unknown";
}
static QString ageNote(const Reading &s,QString key){
    auto age=s["source_age_s"][key];
    return age.isDouble()?"   ·   "+val(age," s old",2):QString();
}
static QString archiveTemp(QJsonValue drive){
    const auto status=drive["state"].toString();
    if(status=="ok" && drive["c"].isDouble() && drive["age_s"].isDouble())
        return val(drive["c"]," °C")+"  ·  "+val(drive["age_s"]," s old");
    if(status=="idle")return "Idle · skipped";
    if(status=="low_power")return "Low power · skipped";
    if(status=="unknown")return "State unknown";
    if(status=="stale")return "Stale";
    if(status=="error")return "Read failed";
    return "Unavailable";
}
static QString policyIds(const QJsonArray& ids){
    QStringList parts;
    for(int i=0;i<ids.size();++i){
        int a=ids[i].toInt(),b=a;
        while(i+1<ids.size() && ids[i+1].toInt()==b+1){b++;i++;}
        parts<< (b==a?QString::number(a):QString("%1–%2").arg(a).arg(b));
    }
    return parts.join(", ");
}
static bool valid(const Reading& s){
    return s["boot_s"].isDouble() && s["thermal"].isObject() &&
        s["package_throttle"].isObject() && s["policies"].isArray() &&
        QDateTime::fromString(s["sample_time"].toString(),Qt::ISODate).isValid();
}
static QString fanText(const Reading& s){
    const auto rpm=s["thermal"]["rpm"].toObject();
    if(!rpm.contains("fan1") && !rpm.contains("fan2"))return "Unavailable";
    return val(rpm["fan1"])+" / "+val(rpm["fan2"])+" RPM";
}
static QString temps(const Reading& s,const QString& prefix){
    const auto rest=s["thermal"]["other_c"].toObject();QStringList parts;
    QStringList keys;
    for(auto k:rest.keys())if(k.startsWith(prefix+"/"))keys<<k;
    if(prefix=="spd5118" && (keys.contains("spd5118/1-0050") || keys.contains("spd5118/1-0052")))
        keys={"spd5118/1-0050","spd5118/1-0052"};
    for(auto k:keys)parts<<val(rest[k],"",1);
    return parts.isEmpty()?"Unavailable":parts.join(" / ")+" °C";
}
static QString limits(const Reading& s){
    auto domains=s["package_limits_w"].toObject();QStringList values;
    for(auto v:domains){
        auto d=v.toObject();
        if(d["enabled"].toInt()==1)
            values<<val(d["long_term"])+" / "+val(d["short_term"])+" W";
    }
    values.removeDuplicates();
    return values.isEmpty()?"Unavailable":values.size()>1?"See domains":values.first();
}
struct Metric{
    QString name,path,unit;
    int digits=0;
    double factor=1;
    double value(const Reading &s)const{
        if(path.startsWith("memory.") && path.endsWith("_gib"))
            return memoryFigures(s).value(path.mid(7)).toDouble(NAN);
        QJsonValue v(s);
        for(const auto& part:path.split('.'))v=v[part];
        return v.isDouble()?v.toDouble()/factor:NAN;
    }
    QString format(double v)const{return std::isfinite(v)?QString::number(v,'f',digits)+unit:"—";}
};
static const QList<Metric> metrics={
    {"CPU package","thermal.package_c"," °C"},
    {"I/O pressure","io_some_avg10_pct","%",2},
    {"CPU load","load_pct","%",1},
    {"Peak clock","frequency.peak_mhz"," GHz",2,1000},
    {"Hottest core","thermal.hottest_core.c"," °C"},
    {"CPU power","package_w"," W",1},
    {"Throttling","throttle_ms"," ms"},
    {"Fan 1","thermal.rpm.fan1"," RPM"},
    {"Fan 2","thermal.rpm.fan2"," RPM"},
    {"Battery","battery.percent","%"},
    {"NVMe peak","thermal.nvme_max_c"," °C",1},
    {"RAM temperature","thermal.spd5118_max_c"," °C",1},
    {"Above base","frequency.above_base"," CPUs"},
    {"RAM used","memory.ram_used_gib"," GiB",2},
    {"RAM available","memory.ram_available_gib"," GiB",2},
    {"Memory pressure","memory.some_avg10_pct","%",2},
    {"Swap used","memory.swap_used_gib"," GiB",2},
    {"RAM power","ram_w"," W",1},
    {"ZRAM occupied","zram.ram_gib"," GiB",2},
    {"ZRAM savings","zram.saved_gib"," GiB",2},
    {"Compression","zram.ratio","×",2},
    {"Swap in","swap_in_mib_s"," MiB/s",3},
    {"Swap out","swap_out_mib_s"," MiB/s",3}
};
struct Summary{
    int count=0,thermalSamples=0,gaps=0;
    qint64 events=0,ms=0;
    double peak=NAN,elapsed=0;
    int suspends=0;
    explicit Summary(const QList<Reading>& rows){
        count=int(rows.size());
        if(count>1)elapsed=rows.last()["boot_s"].toDouble()-rows.first()["boot_s"].toDouble();
        for(int i=0;i<count;i++){
            const auto &s=rows.at(i);
            double c=metrics[0].value(s);if(std::isfinite(c))peak=std::fmax(peak,c);
            if(i==0)continue;
            suspends+=s["new_suspends"].toInt();
            if(s["gap"].toBool()){gaps++;continue;}
            if(s["new_events"].isDouble() && s["throttle_ms"].isDouble()){
                events+=s["new_events"].toInteger();ms+=s["throttle_ms"].toInteger();thermalSamples++;
            }
        }
    }
    QString status()const{
        if(!thermalSamples)return "Waiting for thermal counters";
        if(!events && !ms)return "No new throttling";
        return QString("%1 thermal event%2  ·  %3 ms").arg(events).arg(events==1?"":"s").arg(ms);
    }
};
class Plot final:public QWidget{
#ifdef DESK_TEST
    friend struct CoolingTests;
#endif
    QList<Reading> rows;
    Metric metric=metrics[0];
    QColor accent;
    int hover=-1;
    QPointer<Plot> peer;
    std::function<void(Reading)> inspect;
    QRectF area;
    double x(int i)const{
        auto start=rows.first()["boot_s"].toDouble();
        double span=rows.last()["boot_s"].toDouble()-start;
        if(span<=0)return area.center().x();
        return area.left()+(rows.at(i)["boot_s"].toDouble()-start)/span*area.width();
    }
    int nearest(QPointF p)const{
        if(rows.isEmpty() || !area.contains(p))return -1;
        int k=0;
        for(int i=1;i<rows.size();i++)
            if(std::abs(x(i)-p.x())<std::abs(x(k)-p.x()))k=i;
        return k;
    }
    void cursorAt(int k){
        hover=k;update();
        if(peer){
            peer->hover=k>=0 && k<peer->rows.size() &&
                peer->rows.at(k)["boot_s"]==rows.at(k)["boot_s"]?k:-1;
            peer->update();
        }
        if(k<0)QToolTip::hideText();
    }
public:
    explicit Plot(QColor c):accent(c){
        setMinimumHeight(98);setMouseTracking(true);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    }
    void link(Plot* other,std::function<void(Reading)> open){
        peer=other;inspect=std::move(open);setCursor(Qt::CrossCursor);
    }
    void showRows(const QList<Reading>& data,int index){
        // Keep a hovered timestamp fixed as the history window advances.
        const double t=hover>=0?rows.at(hover)["boot_s"].toDouble():-1;
        rows=data;metric=metrics[index];hover=-1;
        if(t>=0){
            for(int i=0;i<rows.size();i++)if(rows.at(i)["boot_s"].toDouble()==t){hover=i;break;}
            if(hover<0)QToolTip::hideText();
        }
        setAccessibleName(metric.name+" history");update();
    }
    void mouseMoveEvent(QMouseEvent *e)override{
        const int k=nearest(e->position());cursorAt(k);if(k<0)return;
        const auto &s=rows.at(k);
        auto reading=[&](const Metric& m){return m.name+"    "+m.format(m.value(s));};
        QString tip=timeAt(s)+"\n"+reading(metric);
        if(peer && peer->hover==k)tip+="\n"+reading(peer->metric);
        if(inspect)tip+="\nClick to inspect this sample in Overview";
        QToolTip::showText(e->globalPosition().toPoint(),tip,this);
    }
    void mousePressEvent(QMouseEvent *e)override{
        if(!inspect || e->button()!=Qt::LeftButton)return;
        const int k=nearest(e->position());if(k<0)return;
        // A refresh can move the selected point a few pixels under a stationary mouse.
        const auto sample=rows.at(hover>=0?hover:k);
        cursorAt(-1);inspect(sample);
    }
    void leaveEvent(QEvent*)override{cursorAt(-1);}
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);QFont f=font();
        f.setPointSizeF(8.7);p.setFont(f);
        double lo=NAN,hi=NAN;
        for(auto& row:rows){double v=metric.value(row);lo=std::fmin(lo,v);hi=std::fmax(hi,v);}
        p.setPen(muted);
        if(!std::isfinite(hi)){
            area=QRectF();
            QString msg=rows.isEmpty()?"Reading sensors…":metric.path=="package_w"?
                "Waiting for CPU power readings":metric.path=="ram_w"?
                "No separate DRAM energy reading":metric.path=="thermal.spd5118_max_c"?
                "Memory temperature sensor unavailable":metric.path.contains("rpm")?
                "RPM channel unavailable":"Waiting for readings";
            p.drawText(rect(),Qt::AlignCenter,msg);return;
        }
        double step=metric.unit.contains("°")?10:metric.unit=="%"?20:metric.unit.contains("RPM")?500:
                    metric.unit.contains("GHz")?1:metric.unit.contains("ms")?5:10;
        lo=std::max(0.,floor((lo-.05*step)/step)*step);
        hi=std::max(lo+2*step,ceil((hi+.05*step)/step)*step);
        if(metric.unit=="%"){hi=std::min(hi,100.);lo=std::min(lo,hi-2*step);}
        area=QRectF(rect()).adjusted(48,10,-7,-24);
        auto y=[&](double v){return area.bottom()-(v-lo)/(hi-lo)*area.height();};
        for(int i=0;i<3;i++){
            auto v=hi-i*(hi-lo)/2.;auto h=y(v);
            p.setPen(QPen(lineColor,1));p.drawLine(QPointF(area.left(),h),QPointF(area.right(),h));
            p.setPen(muted);
            p.drawText(QRectF(0,h-10,40,20),Qt::AlignVCenter|Qt::AlignRight,
                QString::number(v,'g',5)+(metric.unit=="%"?"%":metric.unit.contains("°")?"°":""));
        }
        QLinearGradient g(area.topLeft(),area.bottomLeft());
        QColor a=accent;a.setAlpha(70);g.setColorAt(0,a);a.setAlpha(6);g.setColorAt(1,a);
        QPolygonF segment;
        auto draw=[&]{
            if(segment.empty())return;
            auto shape=segment;shape<<QPointF(segment.last().x(),area.bottom())<<QPointF(segment.first().x(),area.bottom());
            p.setPen(Qt::NoPen);p.setBrush(g);p.drawPolygon(shape);
            p.setPen(QPen(accent,2.4,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            p.drawPolyline(segment);p.setBrush(accent);p.drawEllipse(segment.last(),2.5,2.5);
            segment.clear();
        };
        for(int i=0;i<rows.size();i++){
            auto &s=rows.at(i);
            double v=metric.value(s);
            if(s["gap"].toBool() || !std::isfinite(v))draw();
            if(std::isfinite(v))segment<<QPointF(x(i),y(v));
            if(s["new_events"].toInt()>0){
                p.setPen(QPen(warn,1.5,Qt::DashLine));p.drawLine(QPointF(x(i),area.top()),QPointF(x(i),area.bottom()));
            }
        }
        draw();
        if(hover>=0 && hover<rows.size()){
            p.setPen(QPen(muted,1,Qt::DotLine));
            p.drawLine(QPointF(x(hover),area.top()),QPointF(x(hover),area.bottom()));
        }
        p.setPen(muted);auto lower=area.adjusted(0,area.height()+4,0,24);
        p.drawText(lower,Qt::AlignLeft|Qt::AlignVCenter,timeAt(rows.first()));
        if(rows.size()>1)p.drawText(lower,Qt::AlignRight|Qt::AlignVCenter,timeAt(rows.last()));
    }
};
static QVBoxLayout* panel(QVBoxLayout* parent,int weight=0){
    auto frame=box();auto v=new QVBoxLayout(frame);
    v->setContentsMargins(17,13,17,14);v->setSpacing(6);parent->addWidget(frame,weight);
    return v;
}
struct Chart{
    QComboBox *choice;
    Plot *graph;
    QLabel *value,*subtitle;
    Chart(QVBoxLayout* parent,QColor color,int index){
        auto v=panel(parent,1);auto row=new QHBoxLayout;v->addLayout(row);
        choice=new QComboBox;choice->setAccessibleName("Chart metric");
        for(auto m:metrics)choice->addItem(m.name);
        choice->setCurrentIndex(index);
        choice->setStyleSheet("QComboBox {padding:4px 8px; font-size:11pt; font-weight:600;}");
        row->addWidget(choice);row->addStretch();
        value=label("—",18,color,true);value->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
        value->setMinimumWidth(value->fontMetrics().horizontalAdvance("00000 RPM")+3);row->addWidget(value);
        graph=new Plot(color);v->addWidget(graph,1);
        subtitle=label("Waiting for data",9,muted);subtitle->setWordWrap(true);
        v->addWidget(subtitle);
    }
    void render(const QList<Reading>& rows,const Summary &stats){
        int i=choice->currentIndex();auto m=metrics.at(i);
        graph->showRows(rows,i);
        if(rows.empty())return;
        value->setText(m.format(m.value(rows.last())));
        double high=NAN,low=NAN;
        for(auto &s:rows){auto n=m.value(s);high=std::fmax(high,n);low=std::fmin(low,n);}
        QString info="Low "+m.format(low)+"   ·   Peak "+m.format(high);
        if(i==0)info=m.format(high)+" peak    ·    "+stats.status();
        if(i==1)info="Time with tasks waiting for I/O, averaged over 10 s";
        if(i==5&&!std::isfinite(high))info="Package draw requires the Intel energy counter";
        if(m.path=="memory.some_avg10_pct")info="Time with tasks stalled by memory pressure, averaged over 10 s";
        if(m.path=="memory.ram_used_gib")info+="   ·   Usable RAM minus available RAM";
        if(m.path=="ram_w"&&!std::isfinite(high))info="Requires a separate Intel DRAM energy counter";
        if((i==7 || i==8)&&!std::isfinite(high))info="A missing reading does not mean a stopped fan";
        if(i==6)info=stats.status()+"   ·   Dashed lines mark thermal events";
        subtitle->setText(info);
        subtitle->setStyleSheet("color:"+col((i==0||i==6)&&(stats.events||stats.ms)?warn:muted));
    }
};
} // namespace cooling
