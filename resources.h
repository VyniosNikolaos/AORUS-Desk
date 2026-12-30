// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "history.h"

// Resource samples are kept outside firmware snapshots, normal recordings and power trials.
// The reader is asynchronous. GPU queries are independent, finite child processes.
namespace insights {
using cooling::Reading;
using cooling::bootSeconds;
using cooling::val;
using cooling::gib;
using Obj=QJsonObject;
using Arr=QJsonArray;
using V=QJsonValue;
static QString f(V x,int n=1,QString u={}){return val(x,u,n);}
static QString str(V x){return x.isString()&&!x.toString().isEmpty()?x.toString():QString("—");}
static QString pct(V x,int n=1){return f(x,n,"%");}
static QString p2(V a,V b,int n=1){return f(a,n)+" / "+f(b,n);}
static QString secs(double t){
    if(t<0)return "—";
    return QString("%1h %2m %3s").arg(int(t)/3600).arg(int(t)/60%60).arg(int(t)%60);
}
static double sumOf(Arr rows,QString key){
    double total=0;int n=0;
    for(auto x:rows)if(x[key].isDouble()){total+=x[key].toDouble();++n;}
    return n?total:NAN;
}
static V sum(Arr rows,QString key){double n=sumOf(rows,key);return std::isfinite(n)?V(n):V();}
struct Column{QString key,title;int decimals=-1,width=100;};
class Cell:public QTableWidgetItem{
public:
    bool operator<(const QTableWidgetItem& b)const override{
        auto a=data(Qt::UserRole),bb=b.data(Qt::UserRole);
        if(!a.isValid()||!bb.isValid())return !a.isValid()&&bb.isValid();
        if(a.metaType().id()==QMetaType::Double && bb.metaType().id()==QMetaType::Double)return a.toDouble()<bb.toDouble();
        return QString::localeAwareCompare(text(),b.text())<0;
    }
};

class Trace:public QWidget{
    Arr rows;
    double marker=-1;
    QString key;
public:
    Trace(){setMinimumHeight(98);setMaximumHeight(145);setMouseTracking(true);}
    void display(Arr points,QString which,double t=-1){rows=points;key=which;marker=t;update();}
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        QRectF area=rect().adjusted(53,9,-9,-24);
        if(area.width()<10||rows.isEmpty())return;
        double hi=1;
        for(V r:rows)hi=std::max(hi,r[key].toDouble());
        if(QStringList{"io","cpu","memory","busy","load","gpu_pct"}.contains(key))hi=100;
        double start=rows.first()["t"].toDouble(),end=rows.last()["t"].toDouble();
        auto xpos=[&](double v){return area.left()+area.width()*(v-start)/std::max(1.,end-start);};
        for(int i=0;i<3;i++){
            double y=area.top()+i*area.height()/2.;
            p.setPen(lineColor);p.drawLine(QPointF(area.left(),y),QPointF(area.right(),y));
            p.setPen(muted);p.drawText(QRectF(0,y-9,46,18),Qt::AlignVCenter|Qt::AlignRight,QString::number(hi*(1-i*.5),'g',3));
        }
        p.drawText(QPointF(area.left(),height()-4),str(rows.first()["clock"]));
        p.drawText(QRectF(area.right()-110,height()-22,110,21),Qt::AlignRight|Qt::AlignVCenter,str(rows.last()["clock"]));
        QPainterPath path;bool connected=false;
        for(V r:rows){
            if(!r[key].isDouble()){connected=false;continue;}
            QPointF pt(xpos(r["t"].toDouble()),area.bottom()-area.height()*r[key].toDouble()/hi);
            if(!connected||r["gap"].toBool())path.moveTo(pt);else path.lineTo(pt);
            connected=true;p.setPen(teal);p.drawEllipse(pt,1.5,1.5);
        }
        p.setPen(QPen(teal,2));p.drawPath(path);
        if(marker>=start&&marker<=end){
            p.setPen(QPen(warn,2,Qt::DashLine));p.drawLine(QPointF(xpos(marker),area.top()),QPointF(xpos(marker),area.bottom()));
        }
    }
    void mouseMoveEvent(QMouseEvent *e)override{
        if(rows.isEmpty())return;
        double when=rows.first()["t"].toDouble()+(e->position().x()-53)/std::max(1,width()-62)*
            (rows.last()["t"].toDouble()-rows.first()["t"].toDouble());
        V closest=rows.first();
        for(V row:rows)if(std::abs(row["t"].toDouble()-when)<std::abs(closest["t"].toDouble()-when))closest=row;
        QToolTip::showText(e->globalPosition().toPoint(),str(closest["clock"])+"    "+f(closest[key],2),this);
    }
};
class CoreMap:public QWidget{
    Arr cores;
public:
    CoreMap(){setMinimumHeight(190);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);}
    void display(Arr measurements){cores=measurements;update();}
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        if(cores.isEmpty()){p.setPen(muted);p.drawText(rect(),Qt::AlignCenter,"Collecting per-thread readings…");return;}
        const int n=std::min(64,int(cores.size())),cols=std::min(8,n),lines=(n+cols-1)/cols;
        const double w=width()/double(cols),h=height()/double(lines);
        for(int i=0;i<n;++i){
            auto d=cores.at(i).toObject();QRectF tile(i%cols*w+3,i/cols*h+3,w-6,h-6);
            bool guard=d["guard"].toBool();QColor ink=guard?teal:d["kind"]=="E"?blue:textColor;
            p.setBrush(boxColor);p.setPen(guard?teal:lineColor);p.drawRoundedRect(tile,8,8);
            auto text=[&](double y,QString value,QColor c,int size){
                QFont ff=font();ff.setPointSize(size);ff.setBold(size>10);p.setFont(ff);p.setPen(c);
                p.drawText(QRectF(tile.left(),tile.top()+tile.height()*y-10,tile.width(),20),Qt::AlignCenter,value);
            };
            text(.18,str(d["kind"])+f(d["id"],0)+(guard?" · guard":""),ink,9);
            text(h>60?.43:.62,pct(d["load"],0),textColor,h>60?12:9);
            if(h>60)text(.71,f(d["avg"],0)+" MHz",muted,9);
            if(d["load"].isDouble()){
                auto bar=QRectF(tile.left()+8,tile.bottom()-8,tile.width()-16,4);
                p.setPen(Qt::NoPen);p.setBrush(subtle);p.drawRoundedRect(bar,2,2);
                bar.setWidth(bar.width()*std::clamp(d["load"].toDouble()/100.,0.,1.));
                p.setBrush(d["kind"]=="E"?blue:teal);p.drawRoundedRect(bar,2,2);
            }
        }
    }
};

 }
#include "diagnostics.h"
#include "incident.h"
namespace insights {
// Consume each Desk sample once, even when a page change forces a Resources refresh.
class SampleWindow {
    Obj bucket;
    double last=-1;
public:
    void clear(){bucket={};last=-1;}
    void push(const Obj& s){
        double now=s["boot_s"].toDouble(-1);
        if(now<0||now==last)return;
        if(s["gap"].toBool()||now<last)clear();
        last=now;
        if(s["gap"].toBool())return;
        bucket["sensor_n"]=bucket.value("sensor_n").toInt()+1;
        auto peak=[&](QString k,V value){
            if(value.isDouble()&&(!bucket.value(k).isDouble()||value.toDouble()>bucket.value(k).toDouble()))bucket[k]=value;
        };
        peak("peak_temp",s["thermal"]["package_c"]);peak("peak_watts",s["package_w"]);
        peak("peak_in",s["swap_in_mib_s"]);peak("peak_out",s["swap_out_mib_s"]);
        if(s["throttle_ms"].isDouble())
            bucket["throttle"]=bucket.value("throttle").toDouble()+s["throttle_ms"].toDouble();
        if(s["new_events"].toDouble()>0)bucket["thermal_hit"]=true;
        if(s["interval_s"].isDouble())
            bucket["sensor_span"]=bucket.value("sensor_span").toDouble()+s["interval_s"].toDouble();
    }
    Obj take(){auto result=bucket;bucket={};return result;}
};

class Resources final:public QWidget{
#ifdef DESK_TEST
    friend struct ResourceTests;
#endif
    const QStringList pages={"timeline","memory","storage","gpu","cpu","battery","network","processes"};
    QTabBar *tabs=new QTabBar;
    QLabel *stamp=label("Waiting for data",9,muted),*note=label("",9,muted),*sub=label("",10,muted);
    QLabel *captions[4],*values[4];
    QComboBox *view=new QComboBox,*series=new QComboBox;
    QTableWidget *table=new QTableWidget;
    ProcessModel processesModel;
    ProcessHistory processLog;
    QSortFilterProxyModel proxy;
    QTableView *processTable=new QTableView;
    QPushButton *details=button("Inspect"),*archiveButton=button("History…");
    QCheckBox *follow=new QCheckBox("Follow active RTX"),*intelClients=new QCheckBox("Intel clients"),
              *desktopCheck=new QCheckBox("KDE reply time");
    Incidents incidents;
    QString settingsFile,archivePath;
    bool processRefresh=false,interrupted=false,resumed=false,armed=true,autoBurst=false;
    int manual=0;
    double releaseUntil=0,previousBoot=0,lastSave=-100,processTime=-1;
    Arr processRows;
    QLineEdit *filter=new QLineEdit;
    QPushButton *probe=button("Read RTX"),*burst=button("Live · 30 s"),*mark=button("Capture"),
        *fragment=button("File extents…"),*explain=button("Explain this spike"),*reset=button("Live"),*ping=button("Gateway ping"),*hold=button("Hold");
    Trace *trace=new Trace;
    CoreMap *coreMap=new CoreMap;
    QProcess reader,gpu;
    QTimer watchdog;
    Obj frame,base,submitted,graphics;
    Arr history;
    QString tableKey,latestProfile;
    double lastSent=-100,probeAt=-100,peak=-1,deadline=-1,started=-1,lagAt=0,maxLag=0;
    int eventId=-1;
    bool pending=false,paused=false,stale=true,needsRefresh=false;
    QString page()const{return isVisible()&&!window()->isMinimized()?pages.value(tabs->currentIndex()):QString();}
    void stat(int i,QString title,QString value,QColor c={}){
        captions[i]->setText(title);values[i]->setText(value);
        values[i]->setStyleSheet("color:"+col(c.isValid()?c:textColor));
    }
    void rowFilter(){
        auto pattern=filter->text().trimmed();
        if(page()=="processes"){proxy.setFilterFixedString(pattern);return;}
        for(int i=0;i<table->rowCount();++i){
            bool ok=pattern.isEmpty();
            for(int j=0;!ok&&j<table->columnCount();++j)
                if(auto item=table->item(i,j))ok=item->text().contains(pattern,Qt::CaseInsensitive);
            table->setRowHidden(i,!ok);
        }
    }
    void grid(const QList<Column>& cols,const Arr& rows,int sort=-1,QString empty="No data available for this view."){
        QString key=page()+QString::number(view->currentIndex());
        bool changed=tableKey!=key;tableKey=key;
        auto h=table->horizontalHeader();
        int column=changed?sort:h->sortIndicatorSection();
        auto order=changed?Qt::DescendingOrder:h->sortIndicatorOrder();
        if(column<0||column>=cols.size())column=-1;
        int scroll=table->verticalScrollBar()->value(),xscroll=table->horizontalScrollBar()->value();
        table->setUpdatesEnabled(false);table->setSortingEnabled(false);
        if(changed){
            table->clear();table->setColumnCount(cols.size());QStringList titles;
            int w=0;
            for(int j=0;j<cols.size();j++){
                titles<<cols[j].title;
                int width=std::max(cols[j].width,table->fontMetrics().horizontalAdvance(cols[j].title)+30);
                table->setColumnWidth(j,width);w+=width;
            }
            table->setHorizontalHeaderLabels(titles);
            h->setStretchLastSection(w<width()-40);
        }
        table->setRowCount(rows.size());
        for(int i=0;i<rows.size();++i){
            const auto o=rows.at(i).toObject();
            for(int j=0;j<cols.size();++j){
                const auto &c=cols[j];V data=o[c.key];
                auto item=table->item(i,j);
                if(!item){item=new Cell;table->setItem(i,j,item);}
                QString text=data.isDouble()?f(data,std::max(0,c.decimals)):str(data);
                item->setText(text);item->setData(Qt::UserRole,data.isDouble()?QVariant(data.toDouble()):data.toVariant());
                item->setData(Qt::UserRole+1,o["id"].toInt(-1));
                item->setTextAlignment((data.isDouble()||c.decimals>=0?Qt::AlignRight:Qt::AlignLeft)|Qt::AlignVCenter);
                item->setForeground(o["guard"].toBool()?teal:textColor);
                item->setToolTip(text.toHtmlEscaped());
            }
        }
        h->setSortIndicator(column,order);table->setSortingEnabled(true);
        table->clearSelection();
        if(eventId>=0&&page()=="timeline")for(int i=0;i<table->rowCount();i++)
            if(table->item(i,0)->data(Qt::UserRole+1).toInt()==eventId)table->selectRow(i);
        rowFilter();table->verticalScrollBar()->setValue(changed?0:scroll);
        table->horizontalScrollBar()->setValue(changed?0:xscroll);
        table->setUpdatesEnabled(true);
        if(rows.isEmpty())sub->setText(empty);
    }
    void facts(const QList<QPair<QString,QString>>& pairs){
        Arr rows;
        for(auto &it:pairs)rows<<Obj{{"name",it.first},{"value",it.second}};
        grid({{"name","Measurement",-1,306},{"value","Reading",-1,390}},rows);
    }
    void extents(){
        const auto path=QFileDialog::getOpenFileName(this,"Check a local file’s extents",{}, {},nullptr,
            QFileDialog::DontUseNativeDialog|QFileDialog::DontResolveSymlinks);
        if(path.isEmpty())return;
        auto child=new QProcess(this);fragment->setEnabled(false);
        connect(child,&QProcess::finished,this,[this,child](int,QProcess::ExitStatus){
            bool ok=false;auto n=child->readAllStandardOutput().trimmed().toULongLong(&ok);
            fragment->setEnabled(true);child->deleteLater();
            QMessageBox::information(this,"File extents",ok?
                QString("This file has %1 extents. A large count can reflect copy-on-write, sparse data or compression. Compare similar files and access patterns before drawing conclusions.").arg(n):
                "No count available. Select a readable regular file on Btrfs, ext3/4, XFS or F2FS. This check needs filefrag.");
        });
        connect(child,&QProcess::errorOccurred,this,[this,child](auto error){
            if(error==QProcess::FailedToStart){fragment->setEnabled(true);child->deleteLater();}
        });
        QTimer::singleShot(6000,child,[child]{if(child->state()!=QProcess::NotRunning)child->kill();});
        child->start("/usr/bin/python3",{"-I","-B",assets()+"resources.py","--extents"});
        child->write(QFile::encodeName(path));child->closeWriteChannel();
    }
    void historyOptions(){
        QDialog dlg(this);dlg.setWindowTitle("Event history");
        QVBoxLayout layout(&dlg);
        auto info=label("Keep up to 40 events across restarts. Saved charts include aggregate measurements, times and triggers. "
                        "Device and application details stay in memory. Turning saving off keeps the existing file.",10,textColor);
        info->setWordWrap(true);layout.addWidget(info);
        auto path=label(archivePath,9,muted);path->setTextFormat(Qt::PlainText);path->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout.addWidget(path);
        auto save=new QCheckBox("Save system charts locally");layout.addWidget(save);
        save->setChecked(incidents.enabled);
        auto clear=button("Clear events and saved file…");layout.addWidget(clear);clear->setEnabled(!incidents.enabled);
        connect(save,&QCheckBox::clicked,&dlg,[&](bool on){
            if(!incidents.archive(archivePath,on)){
                save->setChecked(false);QMessageBox::warning(&dlg,"Event history","Cannot load the existing file safely. It was left unchanged.");return;
            }
            QSettings pref(settingsFile,QSettings::IniFormat);pref.setValue("resources/archive",on);pref.sync();
            if(pref.status()!=QSettings::NoError)QMessageBox::warning(&dlg,"Event history","Preference could not be saved.");
            clear->setEnabled(!on);incidents.flush();render();
        });
        connect(clear,&QPushButton::clicked,&dlg,[&]{
            if(QMessageBox::question(&dlg,"Clear history","Remove all events and the saved chart file?",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
            if(!incidents.erase(archivePath)){QMessageBox::warning(&dlg,"Event history","Could not remove the saved file.");return;}
            eventId=-1;history={};processLog=ProcessHistory{};render();dlg.accept();
        });
        auto done=button("Done");layout.addWidget(done);connect(done,&QPushButton::clicked,&dlg,&QDialog::accept);
        dlg.resize(490,230);dlg.exec();
    }
    void timeline(){
        if(eventId>=0){
            auto e=incidents.find(eventId);
            if(e.isEmpty())eventId=-1;
            frame["event"]=e;
        }else frame.remove("event");
        auto ev=frame["event"].toObject();
        auto point=frame["point"].toObject();
        bool selected=eventId>=0&&ev["id"].toInt(-1)==eventId;
        if(selected){
            point=ev["point"].toObject();
            stamp->setText((ev["archived"].toBool()?"Saved event · ":ev["done"].toBool()?"Event · ":"Capturing · ")+str(point["clock"]));
        }
        stat(0,"I/O full · 10 s",pct(point["io"],2),point["io"].toDouble()>=15?warn:teal);
        stat(1,"Memory full · 10 s",pct(point["memory"],2));
        stat(2,"CPU some · 10 s",pct(point["cpu"],2));
        stat(3,"Desk delay",f(point["lag"],0," ms"));
        trace->display(selected?ev["points"].toArray():history,series->currentData().toString(),selected?ev["t"].toDouble():-1);
        sub->setText(selected?"Viewing "+str(ev["kind"])+"   ·   "+str(point["clock"])+"   ·   "+str(point["profile"]):
            "Session events   ·   Select a row to inspect the surrounding minute and 30 seconds after it.");
        reset->setEnabled(eventId>=0);explain->setEnabled(selected||!point.isEmpty());
        note->setText(incidents.writeFailed()?"Archive write failed. Events remain in memory.":QString(incidents.enabled?"System charts saved locally":"RAM only")+
            "   ·   "+f(point["sensor_n"],0)+" sensor samples over "+f(point["sensor_span"],1," s")+"   ·   Sensor age "+f(point["base_age"],1," s"));
        grid({{"time","Time",-1,211},{"kind","Trigger",-1,316},{"state","Window",-1,174}},
             incidents.list(),-1,"No events yet. Capture a window manually or wait for a detected stall.");
    }
    void explainPoint(){
        auto event=frame["event"].toObject();
        if(event["id"].toInt(-1)!=eventId)event={};
        auto p=event.isEmpty()?frame["point"].toObject():event["point"].toObject();
        QStringList lines;
        lines<<str(p["clock"])+"    "+(event.isEmpty()?QString("Latest reading"):str(event["kind"]));
        if(p["io"].toDouble()>=15)lines<<"I/O pressure was elevated. Compare drive queues and group pressure before attributing a freeze.";
        if(p["memory"].toDouble()>=2)lines<<"Memory stalls were elevated. Check direct reclaim and swap traffic.";
        if(p["cpu"].toDouble()>=25)lines<<"Runnable tasks waited for CPU time.";
        if(p["throttle"].toDouble()>0)lines<<"The CPU reported thermal limiting.";
        lines<<QString("I/O full %1    Memory full %2    CPU some %3").arg(pct(p["io"],2),pct(p["memory"],2),pct(p["cpu"],2))
             <<"Busiest drive    "+str(p["device"])+"    "+pct(p["busy"])
             <<"Highest drive mean latency    "+f(p["latency"],1," ms")
             <<"CPU    "+pct(p["load"])+"    "+f(p["temp"],1," °C")+"    "+f(p["watts"],1," W")
             <<"RTX    "+str(p["gpu"])+"    "+pct(p["gpu_pct"])+"    "+f(p["vram"],0," MiB")
             <<"Available RAM    "+gib(p["ram"])+"    Major faults    "+f(p["faults"],1,"/s")
             <<"Swap in / out    "+p2(p["swap_in"],p["swap_out"],2)+" MiB/s";
        for(V a:p.value("blocked").toArray())lines<<"Blocked   "+str(a["name"])+"   "+str(a["wait"]);
        for(V g:p.value("groups").toArray())if(g["desktop"].toBool()||g["io_some"].toDouble()>1)
            lines<<str(g["name"])+"   I/O some / full   "+p2(g["io_some"],g["io_full"],2)+" %";
        for(V a:p.value("apps").toArray())lines<<str(a["disk"])+"   "+str(a["name"])+"   "+f(a["ops"],0," IOPS");
        lines<<"Power-limited samples   "+pct(p["power_limit"],2)+"    PL1   "+pct(p["pl1"],2)+"    PL2 / PL3   "+pct(p["pl2"],2)
             <<"CPU cores / Intel graphics   "+p2(p["cores_w"],p["igpu_w"],2)+" W    Screened PSys   "+f(p["platform_w"],2," W")
             <<"Download / upload   "+p2(p["download"],p["upload"],2)+" MiB/s    TCP retransmits   "+f(p["retrans_s"],2,"/s");
        for(V g:p.value("traffic").toArray())
            lines<<"IP   "+str(g["name"])+"    ↓ / ↑   "+p2(g["down"],g["up"],3)+" MiB/s   ·   "+f(p["traffic_age"],1," s old");
        for(V d:p.value("drives").toArray())if(d["r_ms"].toDouble()>0||d["w_ms"].toDouble()>0)
            lines<<str(d["name"])+"   Read / write   "+p2(d["r_ms"],d["w_ms"],2)+" ms    Queue   "+f(d["queue"],0);
        lines<<"These readings coincided. They cannot establish a single cause.";
        auto points=event.isEmpty()?history:event.value("points").toArray();
        if(event.isEmpty())while(!points.isEmpty()&&points.last()["t"].toDouble()>p.value("t").toDouble())points.removeLast();
        showIncident(this,points,p,event.isEmpty()?(paused?"Held reading":"Latest reading"):str(event["kind"]),lines);
    }
    void memory(){
        auto m=frame["mem"].toObject(),psi=frame["psi"].toObject(),z=base["zram"].toObject();
        stat(0,"Available RAM",gib(m["MemAvailable"]),teal);stat(1,"ZRAM occupied",gib(z["ram_gib"]));
        stat(2,"RAM saved",gib(z["saved_gib"]));stat(3,"Major faults",f(m["pgmajfault_s"],1,"/s"));
        sub->setText("System memory   ·   Values can overlap. Use ZRAM for the live swap ranking.");
        note->setText("Some tracks any wait, full tracks concurrent stalls. Linux weights by active time. High I/O pressure alone cannot establish a desktop freeze.");
        if(view->currentIndex()==0){
            Arr rows;
            for(QString key:{"memory_some","memory_full","io_some","io_full","cpu_some"}){
                QString name=key.section('_',0,0);name=name=="memory"?"Memory":name=="io"?"I/O":"CPU";
                rows<<Obj{{"k",name+"   ·   "+key.section('_',1)},{"10",psi[key+"_10"]},{"60",psi[key+"_60"]},{"300",psi[key+"_300"]}};
            }
            grid({{"k","Pressure",-1,213},{"10","10 s  %",2,161},{"60","60 s  %",2,161},{"300","300 s  %",2,161}},rows);
        }else if(view->currentIndex()==1){
            facts({{"Anonymous pages",gib(m["AnonPages"])},{"File cache including shmem",gib(m["Cached"])},
                {"Shared memory",gib(m["Shmem"])},{"Buffers",gib(m["Buffers"])},{"Kernel slab",gib(m["Slab"])},
                {"Reclaimable slab",gib(m["SReclaimable"])},{"Unreclaimable slab",gib(m["SUnreclaim"])},
                {"Page tables",gib(m["PageTables"])},{"Kernel stacks",gib(m["KernelStack"])},
                {"Dirty pages",gib(m["Dirty"])},{"Writeback",gib(m["Writeback"])},{"Swap cache",gib(m["SwapCached"])},
                {"Unevictable",gib(m["Unevictable"])},{"Direct scan",f(m["pgscan_direct_s"],1," pages/s")},
                {"Background reclaim scan",f(m["pgscan_kswapd_s"],1," pages/s")},
                {"Anonymous refaults",f(m["workingset_refault_anon_s"],1,"/s")},{"OOM kills since boot",f(m["oom_kill"],0)}});
        }else{
            facts({{"Allocated ZRAM slots",gib(z["used_gib"])},{"Stored before compression",gib(z["original_gib"])},
                {"Slots beyond stored data",gib(z["gap_gib"])},{"Compressed payload",gib(z["compressed_gib"])},
                {"Allocation overhead",gib(z["overhead_gib"])},{"RAM occupied",gib(z["ram_gib"])},
                {"Device peak allocation",gib(z["peak_gib"])},{"Effective ratio",f(z["effective"],2,"×")},
                {"RAM saved",pct(z["saving_pct"])},{"Incompressible pages",f(z["huge"],0)},
                {"Same-value pages",f(z["same"],0)},{"Zero pages restored",f(m["swpin_zero_s"],1,"/s")},
                {"Zero pages marked",f(m["swpout_zero_s"],1,"/s")},{"Swap in / out",p2(base["swap_in_mib_s"],base["swap_out_mib_s"],3)+" MiB/s"}});
            note->setText("Stored data = occupied + saved. Linux can track zero pages without storing payloads. Counters can differ slightly.");
        }
    }

    void storage(){
        auto disks=frame["drives"].toArray();auto m=frame["mem"].toObject();
        auto p=frame["point"].toObject();
        stat(0,"Busiest · "+str(p["device"]),pct(p["busy"]),teal);
        stat(1,"Longest mean wait",f(p["latency"],1," ms"));stat(2,"Dirty",gib(m["Dirty"]));
        stat(3,"Writing back",gib(m["Writeback"]));
        sub->setText("Device counters   ·   "+f(frame["span"],2," s interval")+"   ·   Read and write latencies include queueing.");
        note->setText("Busy time and outstanding requests measure different things. A dash means no completions or no counter.");
        Arr data;
        for(V item:disks){
            auto d=item.toObject();
            auto ext=base.value("archive_hdd")[d["name"].toString()].toObject();
            if(ext["label"].isString())d["name"]=d["name"].toString()+" · "+str(ext["label"]);
            if(ext["state"].isString())d["state"]=str(ext["state"])+" · "+str(d["state"]);
            data<<d;
        }
        switch(view->currentIndex()){
        case 0:
            grid({{"name","Device",-1,143},{"busy","Busy %",1,83},{"r_ms","Read ms",2},{"w_ms","Write ms",2},
                  {"depth","Avg queue",2},{"queue","In flight",0,89},{"r_iops","Read IOPS",1},{"w_iops","Write IOPS",1}},data);break;
        case 1:
            grid({{"name","Device",-1,139},{"r_rate","Read MiB/s",2},{"w_rate","Write MiB/s",2},
                  {"r_size","Read KiB/op",1},{"w_size","Write KiB/op",1},{"scheduler","Scheduler"},
                  {"state","State",-1,150},{"scsi","Raw SCSI",0},{"timeouts","Timeouts",0}},data);
            note->setText("Raw SCSI status can rise during successful SMART reads. Check timeout, filesystem and kernel events separately.");break;
        case 2:
            sub->setText("Service and application groups   ·   "+f(frame["age"],1," s old"));
            grid({{"name","Application / service",-1,300},{"disk","Device"},{"read","Read MiB/s",2,135},{"write","Write MiB/s",2,135},{"ops","IOPS",1,115}},
                 frame["apps"].toArray(),4,"Waiting for per-device cgroup I/O. Only groups with measured activity are shown.");
            note->setText("Each service subtree is counted once. Kernel and unassigned requests may be absent.");break;
        case 4:
            sub->setText("Cgroup pressure   ·   10 s averages   ·   "+f(frame["age"],1," s old"));
            grid({{"name","Group",-1,205},{"io_some","I/O some %",2},{"io_full","I/O full %",2},
                  {"memory_some","RAM some %",2},{"memory_full","RAM full %",2},{"cpu_some","CPU some %",2},
                  {"cpu_full","CPU full %",2},{"unit","Unit",-1,300}},frame["groups"].toArray(),1,"No cgroup v2 pressure counters.");
            note->setText("Some means at least one task waited. Full means all non-idle tasks in that group stalled. Up to 256 groups.");break;
        case 5:{
            Arr services;
            for(V item:frame["groups"].toArray())if(item["desktop"].toBool()){
                auto d=item.toObject();
                QString key=str(item["unit"]).contains("kwin")?"kwin":"plasma";
                auto replies=frame["desktop"].toObject();
                d["reply"]=!desktopCheck->isChecked()?"Off":replies[key+"_timeout"].toBool()?">200 ms":f(replies[key],2," ms");
                services<<d;
            }
            sub->setText("Desktop services   ·   "+f(frame["age"],1," s old"));
            grid({{"name","Desktop",-1,222},{"io_some","I/O some %",2},{"io_full","I/O full %",2},
                  {"memory_some","RAM some %",2},{"cpu_some","CPU some %",2},{"reply","D-Bus reply",-1,132}},
                  services,-1,"KWin and Plasma service groups were not detected.");
            note->setText("Optional local D-Bus round trips measure service responsiveness, not frame rate. A dash means unavailable.");break;}
        case 6:
            sub->setText("Uninterruptible waits   ·   "+f(frame["age"],1," s old"));
            grid({{"name","Thread",-1,222},{"pid","PID",0},{"tid","TID",0},{"wait","Kernel wait channel",-1,292}},
                frame["blocked"].toArray(),-1,frame["scan"].toBool()?"No D-state threads observed in this scan.":"Waiting for the next thread scan…");
            note->setText(frame["limited"].toBool()?"Scan limit reached. Results are partial.":"D-state waits can include non-disk work. A dash means the wait channel was hidden.");break;
        case 7:
            sub->setText("Queue and USB transport   ·   Read only");
            grid({{"name","Device",-1,140},{"bus","USB driver",-1,146},{"protocol","Protocol"},{"speed","Link Mb/s",0},
                  {"uas","UAS support",-1,132},{"rotational","Rotating",0},{"depth_limit","SCSI depth",0},
                  {"requests","Requests",0},{"read_ahead","Ahead KiB",0},{"options","Available schedulers",-1,241}},data);
            note->setText("USB 50 = bulk-only, 62 = UAS. A dash means unverified. For seek-heavy builds, try SSD caches and lower the I/O priority of bulk jobs.");break;
        default:
            sub->setText("Local filesystems   ·   "+f(frame["fs_age"],1," s old")+"   ·   Btrfs allocations use logical GiB.");
            grid({{"device","Partition",-1,130},{"fs","Type",-1,80},{"size","Size GiB",1},{"free","Free GiB",1},
                  {"data_bytes_used","Data used",1},{"data_total_bytes","Allocated",1},
                  {"metadata_bytes_used","Meta used",2},{"metadata_total_bytes","Meta alloc.",2},{"metadata_pct","Meta %",1},{"errors","Btrfs errors",0}},frame["fs"].toArray());
            note->setText("Btrfs totals may span devices. Meta % measures allocated metadata in use. These figures cannot determine file fragmentation.");
        }
    }
    void graphicsPage(){
        auto g=graphics;auto integrated=frame["intel"].toObject();auto engines=integrated["engines"].toObject();
        auto age=bootSeconds()-probeAt;
        stat(0,"NVIDIA runtime",str(base["gpu_runtime_after"]),teal);
        stat(1,"VRAM used · MiB",f(g["used"],0));stat(2,"Peak sampled · MiB",peak<0?"—":QString::number(peak,'f',0));
        if(!integrated.value("watts").isDouble()&&base["igpu_w"].isDouble()){
            integrated["watts"]=base.value("igpu_w");integrated["power_source"]="Intel PP1 · energy service";
        }
        stat(3,"Intel clock",f(integrated["mhz"],0," MHz"));
        sub->setText(gpu.state()!=QProcess::NotRunning?"Reading NVIDIA counters…":g["error"].isString()?str(g["error"]):
            probeAt<0?"Read RTX wakes the GPU for one snapshot. Live stops after 30 seconds or when you leave.":
            str(g["model"])+"   ·   Last snapshot "+f(age,1," s ago")+"   ·   "+str(g["state"]));
        note->setText("NVIDIA readings are snapshots. Follow continues in the tray with 15 s bursts and at least 60 s released. Turn it off here.");
        switch(view->currentIndex()){
        case 0:
            facts({{"VRAM used / free",p2(g["used"],g["free"],0)+" MiB"},
                {"Total / driver reserved",p2(g["total"],g["reserved"],0)+" MiB"},
                {"GPU / memory controller",p2(g["gpu"],g["memory"],0)+" %"},
                {"Video encode / decode",p2(g["encoder"],g["decoder"],0)+" %"},
                {"GPU / hotspot",p2(g["temp"],g["hotspot"])+" °C"},{"VRAM temperature",f(g["memory_temp"],1," °C")},
                {"Core / memory clock",p2(g["graphics_clock"],g["mem_clock"],0)+" MHz"},
                {"Power / limit",p2(g["watts"],g["limit"])+" W"},{"Clock limit reasons",str(g["reasons"])},
                {"PCIe generation / maximum",p2(g["current_link_gen"],g["max_link_gen"],0)},
                {"PCIe lanes / maximum",p2(g["current_link_width"],g["max_link_width"],0)},
                {"Runtime active",secs(base["gpu_active_ms"].toDouble(-1000)/1000)},
                {"Runtime suspended",secs(base["gpu_suspended_ms"].toDouble(-1000)/1000)}});break;
        case 1:
            grid({{"name","NVIDIA client",-1,300},{"pid","PID"},{"kind","Context"},{"mib","VRAM MiB",1,140}},
                 g["apps"].toArray(),3,"No sampled NVIDIA processes. Use Read RTX for a new snapshot.");break;
        case 2:{
            auto apps=integrated["apps"].toArray();
            QList<QPair<QString,QString>> details={{"Current / maximum clock",p2(integrated["mhz"],integrated["max"],0)+" MHz"},
                {"GPU power",f(integrated["watts"],2," W")},{"Power source",str(integrated["power_source"])},{"Visible client memory",f(sum(apps,"total"),1," MiB")},
                {"Resident client memory",f(sum(apps,"resident"),1," MiB")}};
            for(QString key:{"render","video","video-enhance","copy","compute"})
                details<<qMakePair("Engine · "+key,pct(engines[key]));
            facts(details);break;}
        default:
            grid({{"name","Intel client",-1,185},{"pid","PID",0,71},{"resident","Resident MiB",1},{"total","Total MiB",1},
                  {"render","Render %",1},{"video","Video %",1},{"video-enhance","Enhance %",1},{"copy","Copy %",1}},
                 integrated["apps"].toArray(),4,"No readable Intel DRM clients.");
        }
        if(view->currentIndex()>=2)note->setText("Visible Intel clients only. Shared buffers may overlap. Engine totals can exceed 100% across parallel engines.");
    }
    void processors(){
        auto c=frame["cpu"].toObject(),idle=c["idle"].toObject();
        stat(0,"P-core load",pct(c["P_load"]),teal);stat(1,"E-core load",pct(c["E_load"]));
        stat(2,"Context switches",f(c["ctxt"],0,"/s"));stat(3,"Interrupts",f(c["intr"],0,"/s"));
        sub->setText("Logical CPUs   ·   Temperatures and thermal events are shared by siblings on a physical core.");
        note->setText("Active MHz uses the hardware average when available. Clock is the frequency readback. Limits are read only.");
        if(view->currentIndex()==3){
            auto d=frame["limits"].toObject();
            sub->setText(d.isEmpty()?"Package performance limits   ·   No fresh hardware sample":
                "Package   ·   "+f(d["n"],0)+" samples at "+f(d["hz"],0," Hz")+"   ·   "+f(d["age"],2," s old"));
            grid({{"name","Limit",-1,230},{"active","Latest",-1},{"history","Hardware log",-1,155},
                  {"hits","Affected samples",0,175},{"share","Share %",3,120}},d["rows"].toArray(),-1,
                  "Optional read-only limits service unavailable. PL1 and PL2 settings are in Limits & idle.");
            note->setText("Share covers samples since reader start. The log can predate Desk. Brief limits can occur between samples.");
            return;
        }
        if(view->currentIndex()!=1){
            Arr rows;
            for(V item:c["cores"].toArray()){
                auto d=item.toObject();int id=d["id"].toInt();
                bool guarded=base["model"]=="AORUS 16X ASG"&&guardedCpu(id);
                d["label"]=str(d["kind"])+QString::number(id)+(guarded?"  ·  guard":"");
                d["guard"]=guarded;
                d["clock"]=base.value("frequency")["mhz"][QString::number(id)];
                if(d["core"].isDouble())d["temp"]=base.value("thermal")["cores_c"]["Core "+f(d["core"],0)];
                rows<<d;
            }
            if(view->currentIndex()==2){
                coreMap->display(rows);
                sub->setText("Logical CPUs   ·   Per-thread load and average active clock    ·    Protected threads have a green border.");
                note->setText("Showing up to 64 threads. The per-thread table has temperature, ceiling and limit counters.");
                return;
            }
            grid({{"label","Thread",-1,119},{"core","Core",0,73},{"load","Load %",1,89},{"avg","Active MHz",0},
                  {"clock","Clock MHz",0},{"limit","Cap MHz",0},{"temp","Core °C",1},{"hits","Thermal",0},{"power_hits","Power hits",0}},rows);
        }else{
            QList<QPair<QString,QString>> details={{"CPU pressure · 10 s",pct(frame.value("psi")["cpu_some_10"],2)},
                {"Thermal limit time this interval",f(base["throttle_ms"],1," ms")},
                {"CPU package",f(base["package_w"],1," W")},{"Corrected / uncorrected EDAC",p2(c["ce_count"],c["ue_count"],0)},
                {"Recent kernel journal",frame["journal"].toBool()?"Readable":"No recent readable messages"}};
            auto limits=base["package_limits_w"].toObject();
            for(auto k:limits.keys())details<<qMakePair(k+"   ·   PL1 / PL2",p2(limits.value(k)["long_term"],limits.value(k)["short_term"])+" W");
            for(auto k:idle.keys())details<<qMakePair("Mean residency · "+k,pct(idle[k],2));
            facts(details);
            note->setText("A configured limit does not prove throttling. Unsupported power-limit events stay blank. See Timeline for hardware errors.");
        }
    }
    void batteryPage(){
        auto b=frame["battery"].toObject();
        stat(0,"Battery charge",pct(b["percent"],0),teal);stat(1,"Estimated health",pct(b["health"]));
        stat(2,"Battery flow",f(b["watts"],2," W"));stat(3,"CPU package",f(base["package_w"],1," W"));
        sub->setText(str(b["status"])+(b["on_ac_draw"].toBool()?"   ·   Discharging while AC is connected":"")+"   ·   "+str(frame.value("point")["profile"]));
        note->setText("Firmware estimate. Charge-based capacities use design voltage. Runtime assumes the present discharge rate.");
        facts({{"Original / full capacity",p2(b["design"],b["full"])+" Wh"},{"Estimated wear",pct(b["wear"])},
               {"Remaining energy",f(b["remaining"],2," Wh")},{"Discharge estimate",secs(b["runtime"].toDouble(-1)*3600)},
               {"Reported ceiling",pct(b["ceiling"].isDouble()?b["ceiling"]:base["charge_limit"],0)},
               {"Voltage",f(b["voltage"],3," V")},{"Cycles",f(b["cycles"],0)},{"Battery temperature",f(b["temp"],1," °C")},
               {"AC source",!base["ac_online"].isDouble()?"—":base["ac_online"].toInt()?"Connected":"Battery"},
               {"Package / CPU cores",p2(base["package_w"],base["cores_w"],2)+" W"},
               {"Intel graphics domain",f(base["igpu_w"],2," W")},
               {"Energy sample age",f(base.value("source_age_s")["energy"],2," s")},
               {"PSys quality",str(base["psys_status"])},
               {"Raw PSys / accepted estimate",p2(base["psys_raw_w"],base["platform_w"],2)+" W"},
               {"Profile comparison","Power → Compare workloads · CPU Wh and savings"},
               {"Plug and unplug history","Timeline → AC connected / Battery power"}});
    }

    void network(){
        auto n=frame["net"].toObject();auto rows=n["interfaces"].toArray();
        stat(0,"Download",f(sum(rows,"down"),2," MiB/s"),teal);stat(1,"Upload",f(sum(rows,"up"),2," MiB/s"));
        stat(2,"Retransmissions",f(n["retrans_s"],1,"/s"));stat(3,"Gateway RTT",ping->isChecked()?f(n["ping"],1," ms"):"Off");
        sub->setText("Session received / sent    "+p2(n["total_rx"],n["total_tx"],1)+" MiB   ·   Interface totals include virtual links.");
        note->setText("Gateway ping is off by default. When on, Desk sends one local IPv4 gateway probe per interval while visible.");
        if(view->currentIndex()==3){
            facts({{"TCP active / passive opens per second",p2(n["ActiveOpens"],n["PassiveOpens"],2)},
                   {"TCP resets per second",f(n["EstabResets"],2)},{"TCP retransmissions per second",f(n["retrans_s"],2)},
                   {"UDP in / out per second",p2(n["InDatagrams"],n["OutDatagrams"],2)},{"UDP errors per second",f(n["InErrors"],2)}});
            note->setText("IPv4 protocol counters cover the whole network namespace. Inspect the system timeline for changes.");
        }else if(view->currentIndex()==2){
            grid({{"name","Application group",-1,280},{"down","↓ MiB/s",3},{"up","↑ MiB/s",3},{"rx","Rx MiB",2},{"tx","Tx MiB",2}},
                n["units"].toArray(),2,"No IP totals yet. The optional group reader is required on most desktops. TCP processes is available separately.");
            if(n["accounting"].toBool()){
                sub->setText("IP traffic   ·   "+f(n["accounting_age"],1," s old")+"   ·   Session since reader baseline"+(n["unit_limit"].toBool()?"   ·   Partial":""));
                note->setText("Includes UDP, short connections and local traffic. Shared groups are combined. VPNs may count traffic twice.");
            }else note->setText(n["unit_limit"].toBool()?"A timeout or access limit interrupted collection.":"Existing systemd IP accounting only. Can include UDP and short connections. No accounting settings are changed.");
        }else if(view->currentIndex()==0)
            grid({{"name","Interface",-1,125},{"state","Link",-1,80},{"down","↓ MiB/s",3},{"up","↑ MiB/s",3},{"speed","Tx Mb/s",1},
                  {"receive","Rx Mb/s",1},{"signal","dBm",0,76},{"rx","Rx GiB",3},{"tx","Tx GiB",3},
                  {"drops","Drops",0},{"errors","Errors",0},{"drops_s","Drops/s",1},{"errors_s","Errors/s",1}},rows);
        else{
            grid({{"name","Application",-1,230},{"pid","PID",0},{"down","↓ MiB/s",3},{"up","↑ MiB/s",3},
                  {"received","Rx MiB",2},{"sent","Tx MiB",2},{"sockets","Open",0},{"opened","New",0},{"closed","Closed",0}},frame["processes"].toArray(),2,
                 "No readable established TCP sockets. Linux ss and process access are required.");
            note->setText("TCP rates use connections seen in both samples. Short connections and UDP are omitted. No addresses are retained.");
        }
    }
    QString selectedPid()const{
        auto idx=proxy.mapToSource(processTable->currentIndex());
        if(!idx.isValid())return {};
        auto row=processesModel.rows.at(idx.row());
        return f(row["pid"],0)+"/"+row["start"].toString();
    }
    void processUpdate(Obj& data){
        if(!data.contains("processes"))return;
        processTime=data.value("proc_at").toDouble();
        processRows=data.value("processes").toArray();
        if(data.value("page")!="processes")return;
        QHash<QString,Obj> clients;
        for(V r:data.value("intel")["apps"].toArray())if(r["start"].isString())
            clients[f(r["pid"],0)+"/"+r["start"].toString()]=r.toObject();
        if(probeAt>0&&bootSeconds()-probeAt<=rate("rtx")+1&&submitted.value("gpu_runtime_after")=="active")
            for(V r:graphics.value("apps").toArray())if(r["start"].isString())
                clients[r["pid"].toString()+"/"+r["start"].toString()]["vram"]=r["mib"];
        auto selected=selectedPid();
        auto point=data.value("point").toObject();auto top=point.value("processes").toArray();
        QSet<int> visible;
        for(V p:top)visible.insert(p["pid"].toInt());
        top={};
        int scroll=processTable->verticalScrollBar()->value(),selectedRow=-1;
        for(int i=0;i<processRows.size();i++){
            auto row=processRows.at(i).toObject();
            auto id=QString::number(row.value("pid").toInt())+"/"+row.value("start").toString();
            if(clients.contains(id)){
                auto gpuRow=clients.value(id);
                for(auto key:{"vram","render","resident","video"})row[key]=gpuRow.value(key);
                processRows[i]=row;
            }
            if(selected==id)selectedRow=i;
            if(selected==id||visible.contains(row.value("pid").toInt()))top.append(row);
        }
        point["processes"]=top;data["point"]=point;
        processLog.append(processTime,processRows);
        processesModel.replace(processRows);
        if(selectedRow>=0)processTable->selectRow(proxy.mapFromSource(processesModel.index(selectedRow,0)).row());
        processTable->verticalScrollBar()->setValue(scroll);
    }
    void processes(){
        const auto& rows=processesModel.rows;int waiting=0;
        for(V r:rows)if(r["state"]=="D")++waiting;
        stat(0,"Visible processes",QString::number(rows.size())+(frame["partial"].toBool()?"+":""),teal);
        stat(1,"Uninterruptible",QString::number(waiting));stat(2,"CPU load",pct(base["load_pct"]));
        stat(3,"Available RAM",gib(frame.value("mem")["MemAvailable"]));
        sub->setText("CPU 100% = one logical processor   ·   "+f(frame["age"],1," s old")+"   ·   Select a process to track it, then Inspect.");
        note->setText("RSS may include shared pages. Swap Δ is net change. RTX needs a fresh snapshot. Intel client scans are optional.");
    }
    void render(){
        if(!isVisible()||window()->isMinimized())return;
        const bool map=page()=="cpu"&&view->currentIndex()==2;
        coreMap->setVisible(map);table->setVisible(!map&&page()!="processes");processTable->setVisible(page()=="processes");
        desktopCheck->setVisible(page()=="storage"&&view->currentIndex()==5);
        fragment->setVisible(page()=="storage"&&view->currentIndex()==3);
        filter->setVisible(!map&&(page()=="processes"||page()=="storage"||page()=="network"||page()=="cpu"));
        if(paused)return;
        if(frame["page"]!=page()&&page()!="timeline"){
            stamp->setText("Collecting…");return;
        }
        stamp->setText((stale?"Stale   ·   ":"Live   ·   ")+str(frame.value("point")["clock"]));
        if(follow->isChecked()&&page()!="gpu")stamp->setText(stamp->text()+" · RTX follow");
        if(page()=="timeline")timeline();
        else if(page()=="storage")storage();
        else if(page()=="cpu")processors();
        else if(page()=="memory")memory();
        else if(page()=="battery")batteryPage();
        else if(page()=="network")network();
        else if(page()=="processes")processes();
        else graphicsPage();
    }
    void resetBurst(){
        if(autoBurst)releaseUntil=bootSeconds()+60;
        autoBurst=false;deadline=-1;burst->setText("Live · 30 s");
    }
    void requestGpu(){
        if(gpu.state()!=QProcess::NotRunning||(!autoBurst&&page()!="gpu")||paused)return;
        started=bootSeconds();
        gpu.start("/usr/bin/python3",{"-I","-B",assets()+"resources.py",autoBurst?"--gpu-active":"--gpu"});
        render();
    }
    void take(){
#ifndef DESK_TEST
        auto now=bootSeconds();
        if(pending)return;
        const bool missing=latest.isEmpty()||now-latest["boot_s"].toDouble()>6;
        if(missing){latest={};samples.clear();}
        auto requested=paused?QString():page();
        submitted=latest;
        auto t=latest["package_throttle"].toObject();
        Obj req{{"page",requested},{"base_missing",missing},{"base_age",missing?V():V(now-latest["boot_s"].toDouble())},
            {"blocked",requested=="storage"&&view->currentIndex()==6},{"resume",resumed},
            {"desktop",desktopCheck->isChecked()&&requested=="storage"&&view->currentIndex()==5},
            {"connections",requested=="network"&&view->currentIndex()==1},
            {"units",requested=="network"&&view->currentIndex()==2},{"process_refresh",processRefresh},{"intel_clients",intelClients->isChecked()},{"ping",ping->isChecked()&&requested=="network"},
            {"ac",latest["ac_online"]},{"gpu",latest["gpu_runtime_after"]},{"profile",latestProfile},
            {"load",latest["load_pct"]},{"temp",latest.value("thermal")["package_c"]},{"watts",latest["package_w"]},
            {"igpu_w",latest["igpu_w"]},{"cores_w",latest["cores_w"]},{"platform_w",latest["platform_w"]},
            {"fan2",latest.value("thermal")["rpm"]["fan2"]},{"fan",latest.value("thermal")["rpm"]["fan1"]},{"sleep",latest["suspends_since_boot"]},
            {"window",samples.take()},{"throttle_total",t["count"]},{"lag",maxLag},
            {"gap",lastGap},{"swap",latest.value("memory")["swap_used_gib"]},
            {"swap_in",latest["swap_in_mib_s"]},{"swap_out",latest["swap_out_mib_s"]},
            {"app_period",rate("io")},{"proc_period",rate("processes")},{"fs_period",rate("filesystems")},
            {"ping_period",rate("gateway")},{"gpu_period",rate("intel")}};
        if(probeAt>0&&now-probeAt<=rate("rtx")+1&&latest["gpu_runtime_after"]=="active"){
            req["gpu_pct"]=graphics["gpu"];req["gpu_w"]=graphics["watts"];
            req["vram"]=graphics["used"];req["gpu_temp"]=graphics["temp"];
        }
        if(reader.state()==QProcess::NotRunning)
            reader.start("/usr/bin/python3",{"-I","-B","-u",assets()+"resources.py","--pipe"});
        if(requested=="processes"||requested=="network")processRefresh=false;
        pending=true;maxLag=0;lastGap=false;resumed=false;lastSent=now;needsRefresh=false;
        if(reader.write(QJsonDocument(req).toJson(QJsonDocument::Compact)+'\n')<0)readerFailed();
#endif
    }
    void readerFailed(){
        pending=false;stale=true;lastGap=true;
        if(interrupted)return;
        interrupted=true;
        auto stampNow=QDateTime::currentDateTime();
        Obj p{{"t",bootSeconds()},{"day",stampNow.date().toString(Qt::ISODate)},{"clock",stampNow.time().toString("HH:mm:ss")},
              {"gap",true},{"lag",maxLag}};
        incidents.append(p,Arr{"Reader interrupted"},manual);manual=0;
        history<<p;if(!paused&&page()=="timeline")render();
    }
    void receive(Obj data){
        pending=false;
        if(!data["t"].isDouble()||data["error"].isString()){
            readerFailed();stamp->setText("Reader unavailable");return;
        }
        stale=false;interrupted=false;
        double now=data["t"].toDouble();
        if(!paused&&data["page"]==page()&&(page()=="processes"||page()=="network")){
            if(data.contains("processes"))processUpdate(data);
            else if(data.value("proc_at").toDouble(-2)==processTime&&page()=="network")data["processes"]=processRows;
        }
        auto p=data.value("point").toObject();p["seconds"]=data.value("span");
        incidents.append(p,data.value("triggers").toArray(),manual);manual=0;
        if(now-lastSave>=5){incidents.flush();lastSave=now;}
        history<<p;
        while(history.size()>901||(!history.isEmpty()&&now-history.first()["t"].toDouble()>900))history.removeFirst();
        if(paused)return;
        frame["point"]=p;
        if(data["page"]!=page()){needsRefresh=true;return;}
        frame=data;base=submitted;
        render();
    }
    void check(){
        double now=bootSeconds();
        timespec ts{};clock_gettime(CLOCK_MONOTONIC,&ts);
        const double mono=ts.tv_sec+ts.tv_nsec/1e9;
        if(lagAt>0){
            maxLag=std::max(maxLag,(mono-lagAt)*1000-250);
            if((now-previousBoot)-(mono-lagAt)>1){resumed=true;lastGap=true;resetBurst();}
        }
        lagAt=mono;previousBoot=now;
        if(pending&&now-lastSent>8&&!reader.canReadLine()){reader.kill();readerFailed();lastSent=now;}
        if((stale||now-lastSent>std::max(7,rate("resources")+3))&&!paused&&isVisible())stamp->setText("Stale · waiting for reader");
        if(gpu.state()!=QProcess::NotRunning&&now-started>9)gpu.kill();
        if(latest.value("gpu_runtime_after")=="suspended"&&deadline<0)armed=true;
        if(follow->isChecked()&&!paused&&deadline<0&&now>=releaseUntil&&(armed||releaseUntil>0)&&
           latest.value("gpu_runtime_after")=="active"&&now-latest.value("boot_s").toDouble()<5.5){
            autoBurst=true;armed=false;deadline=now+15;requestGpu();
        }
        if(deadline>0){
            if(now>=deadline||(!autoBurst&&page()!="gpu")||paused||(autoBurst&&latest.value("gpu_runtime_after")!="active"))resetBurst();
            else{
                burst->setText("Stop · "+QString::number(int(std::ceil(deadline-now)))+" s");
                if(now-started>=rate("rtx"))requestGpu();
            }
        }
        if((needsRefresh&&now-lastSent>=.4)||now-lastSent>=rate("resources")-.025)take();
    }
    void configure(){
        const auto key=pages.value(tabs->currentIndex());
        bool isGpu=key=="gpu",isTime=key=="timeline";
        if(!isGpu&&!autoBurst)resetBurst();
        processRefresh=key=="processes"||key=="network";
        if(key!="storage")desktopCheck->setChecked(false);
        if(key!="processes")intelClients->setChecked(false);
        details->setVisible(isTime||key=="processes");archiveButton->setVisible(isTime);
        follow->setVisible(isGpu);intelClients->setVisible(key=="processes");
        proxy.setFilterFixedString({});
        if(key!="network")ping->setChecked(false);
        ping->setVisible(key=="network");probe->setVisible(isGpu);burst->setVisible(isGpu);
        for(QWidget *b:QList<QWidget*>{mark,explain,series,trace,reset})b->setVisible(isTime);
        filter->setVisible(key=="processes"||key=="storage"||key=="network"||key=="cpu");
        filter->clear();
        const QMap<QString,QStringList> choices={
            {"memory",{"Pressure","RAM & reclaim","ZRAM accounting"}},{"storage",{"Latency & queue","Rates & state","Applications","Filesystems","Group pressure","Desktop","Blocked threads","Transport"}},
            {"gpu",{"NVIDIA","NVIDIA apps","Intel graphics","Intel apps"}},
            {"cpu",{"Per thread","Limits & idle","Core map","Performance limits"}},{"network",{"Interfaces","TCP processes","Application IP totals","Protocol activity"}}};
        QSignalBlocker block(view);view->clear();view->addItems(choices.value(key));view->setVisible(!choices.value(key).isEmpty());
        if(paused)hold->click();
        eventId=-1;
        tableKey.clear();table->clear();table->setRowCount(0);table->setColumnCount(0);
        for(int i=0;i<4;i++)stat(i,"","—");
        sub->setText("Collecting…");note->clear();needsRefresh=true;render();
    }
    void showEvent(QShowEvent *e)override{QWidget::showEvent(e);processRefresh=true;needsRefresh=true;render();}
    void hideEvent(QHideEvent *e)override{if(!autoBurst)resetBurst();desktopCheck->setChecked(false);ping->setChecked(false);QWidget::hideEvent(e);}
    SampleWindow samples;
    Obj latest;
    bool lastGap=false;
public:
    std::function<bool(int)> guardedCpu=[](int){return false;};
    std::function<int(QString)> rate=[](QString){return 1;};
    void observe(const Obj& s,bool missing,const QString& profile){
        if(missing){stale=true;latest={};samples.clear();lastGap=true;return;}
        samples.push(s);
        latest=s;latestProfile=profile;lastGap|=s["gap"].toBool();
    }
    void select(QString name){if(pages.contains(name))tabs->setCurrentIndex(pages.indexOf(name));}
    V sampledWatts(double now)const{
        return probeAt>0&&now>=probeAt&&now-probeAt<=rate("rtx")+1&&latest.value("gpu_runtime_after")=="active"?
            graphics.value("watts"):V();
    }
    explicit Resources(QString settings={}):settingsFile(settings){
        archivePath=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/session-events.json";
        if(!settings.isEmpty()&&QSettings(settings,QSettings::IniFormat).value("resources/archive",false).toBool()
           &&!incidents.archive(archivePath,true))
            archiveButton->setText("History error…");
        auto v=new QVBoxLayout(this);v->setContentsMargins(0,6,0,0);v->setSpacing(9);
        tabs->setExpanding(true);tabs->setDrawBase(false);tabs->setStyleSheet("QTabBar::tab{padding:7px 9px;}");
        for(auto s:{"Timeline","Memory","Storage","GPU","CPU","Battery","Network","Processes"})tabs->addTab(s);
        v->addWidget(tabs);
        auto controls=new QHBoxLayout;v->addLayout(controls);controls->addWidget(view);
        controls->addWidget(series);controls->addWidget(mark);controls->addWidget(explain);controls->addWidget(reset);
        controls->addWidget(probe);controls->addWidget(burst);controls->addWidget(ping);ping->setCheckable(true);
        for(QWidget *control:QList<QWidget*>{details,archiveButton,follow,desktopCheck,intelClients,fragment})controls->addWidget(control);
        follow->setToolTip("Session only. Continues in the tray. Recheck PCI runtime before each query, then release for 60 s. A race with suspension is possible.");
        intelClients->setToolTip("Include open Intel GPU client counters with new process rows. Scanning file descriptors costs extra CPU.");
        connect(follow,&QCheckBox::toggled,this,[this](bool on){if(!on&&autoBurst)resetBurst();});
        connect(fragment,&QPushButton::clicked,this,[this]{extents();});
        connect(intelClients,&QCheckBox::toggled,this,[this]{processRefresh=true;needsRefresh=true;});
        connect(archiveButton,&QPushButton::clicked,this,[this]{historyOptions();});
        connect(details,&QPushButton::clicked,this,[this]{
            auto e=incidents.find(eventId);auto rows=e.isEmpty()?history:e.value("points").toArray();
            if(paused)while(!rows.isEmpty()&&rows.last()["t"].toDouble()>frame.value("point")["t"].toDouble())rows.removeLast();
            auto id=page()=="processes"?selectedPid():QString();
            if(!id.isEmpty())rows=processLog.selected(rows,id);
            inspect(this,rows,e.value("t").toDouble(-1),id);
        });
        ping->setToolTip("Send one ICMP ping to the default IPv4 gateway at the selected interval. Stops on leaving this view.");
        auto palette=filter->palette();palette.setColor(QPalette::PlaceholderText,muted);filter->setPalette(palette);
        filter->setPlaceholderText("Filter rows…");filter->setClearButtonEnabled(true);filter->setMaximumWidth(195);
        filter->setStyleSheet("QLineEdit{padding:6px;border:1px solid "+col(lineColor)+";border-radius:5px;}");
        controls->addWidget(filter);controls->addStretch();controls->addWidget(stamp);controls->addWidget(hold);
        auto card=box();auto layout=new QHBoxLayout(card);layout->setContentsMargins(15,9,15,9);
        for(int i=0;i<4;i++){
            auto stack=new QVBoxLayout;stack->setSpacing(3);
            captions[i]=label("",10,muted);values[i]=label("—",14,textColor,true);
            stack->addWidget(captions[i]);stack->addWidget(values[i]);layout->addLayout(stack,1);
        }
        v->addWidget(card);v->addWidget(trace);v->addWidget(sub);sub->setWordWrap(true);
        v->addWidget(coreMap,1);coreMap->hide();v->addWidget(table,1);table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->verticalHeader()->hide();table->verticalHeader()->setDefaultSectionSize(27);
        table->setFrameShape(QFrame::NoFrame);table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        table->setShowGrid(false);table->setAlternatingRowColors(true);
        table->setStyleSheet("QTableWidget{alternate-background-color:"+col(subtle)+";border:1px solid "+col(lineColor)+
            ";border-radius:7px} QHeaderView::section{background:"+col(boxColor)+";padding:6px 2px;color:"+col(muted)+";border:none}");
        proxy.setSourceModel(&processesModel);proxy.setSortRole(Qt::UserRole);proxy.setFilterKeyColumn(-1);
        proxy.setFilterCaseSensitivity(Qt::CaseInsensitive);processTable->setModel(&proxy);
        processTable->setSortingEnabled(true);processTable->sortByColumn(3,Qt::DescendingOrder);
        processTable->verticalHeader()->hide();processTable->verticalHeader()->setDefaultSectionSize(27);
        processTable->setAlternatingRowColors(true);processTable->setShowGrid(false);
        processTable->setSelectionBehavior(QAbstractItemView::SelectRows);processTable->setSelectionMode(QAbstractItemView::SingleSelection);
        processTable->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        processTable->setStyleSheet(QString(table->styleSheet()).replace("QTableWidget","QTableView"));
        for(int j=0;j<processesModel.columns.size();j++){
            auto c=processesModel.columns.at(j);
            processTable->setColumnWidth(j,std::max(c.width,processTable->fontMetrics().horizontalAdvance(c.title)+36));
        }
        v->addWidget(processTable,1);processTable->hide();
        note->setWordWrap(true);v->addWidget(note);
        for(auto k:QStringList{"I/O full %|io","Memory full %|memory","CPU pressure %|cpu","Disk busy %|busy","Disk latency ms|latency",
            "Window delay ms|lag","CPU load %|load","CPU °C|temp","CPU watts|watts","Thermal limit ms|throttle","Fan 1 RPM|fan","Fan 2 RPM|fan2",
            "Available GiB|ram","Major faults/s|faults","Swap GiB|swap","Swap in MiB/s|swap_in","Swap out MiB/s|swap_out",
            "GPU load %|gpu_pct","VRAM MiB|vram","GPU °C|gpu_temp","GPU watts|gpu_w","Battery %|charge",
            "Download MiB/s|download","Upload MiB/s|upload","Peak CPU °C|peak_temp","Peak CPU W|peak_watts",
            "Peak swap in MiB/s|peak_in","Peak swap out MiB/s|peak_out","CPU power limited %|power_limit",
            "PL1 sampled %|pl1","PL2 / PL3 sampled %|pl2","CPU cores W|cores_w","Intel graphics W|igpu_w","Screened PSys W|platform_w"})series->addItem(k.section('|',0,0),k.section('|',1));
        connect(filter,&QLineEdit::textChanged,this,[this]{rowFilter();});
        connect(view,&QComboBox::currentIndexChanged,this,[this]{filter->clear();processRefresh=true;needsRefresh=true;render();});
        connect(series,&QComboBox::currentIndexChanged,this,[this]{render();});
        connect(tabs,&QTabBar::currentChanged,this,[this]{configure();});
        connect(hold,&QPushButton::clicked,this,[this]{
            paused=!paused;processRefresh=true;hold->setText(paused?"Resume":"Hold");resetBurst();ping->setChecked(false);
            for(QWidget* control:QList<QWidget*>{view,probe,burst,ping,mark,series,reset,follow,desktopCheck,intelClients,archiveButton})control->setEnabled(!paused);
            table->setEnabled(!paused||page()!="timeline");
            stamp->setText(paused?"Held · "+str(frame.value("point")["clock"]):"Collecting…");
            needsRefresh=true;
        });
        connect(mark,&QPushButton::clicked,this,[this]{manual=std::min(manual+1,40);needsRefresh=true;});
        connect(table,&QTableWidget::cellClicked,this,[this](int i,int){
            if(page()=="timeline"&&i>=0&&table->item(i,0)){
                eventId=table->item(i,0)->data(Qt::UserRole+1).toInt();needsRefresh=true;
                render();
            }
        });
        connect(reset,&QPushButton::clicked,this,[this]{eventId=-1;frame.remove("event");needsRefresh=true;render();});
        connect(explain,&QPushButton::clicked,this,[this]{explainPoint();});
        connect(probe,&QPushButton::clicked,this,[this]{armed=false;requestGpu();});
        connect(burst,&QPushButton::clicked,this,[this]{
            if(deadline>0){if(autoBurst)follow->setChecked(false);resetBurst();}
            else if(!paused){armed=false;deadline=bootSeconds()+30;requestGpu();}
        });
        connect(&gpu,&QProcess::finished,this,[this](int,QProcess::ExitStatus){
            graphics=QJsonDocument::fromJson(gpu.readAllStandardOutput()).object();
            if(graphics["skipped"].toBool()){resetBurst();probeAt=-100;render();return;}
            if(graphics.isEmpty())graphics["error"]="GPU reader unavailable";
            probeAt=bootSeconds();peak=std::max(peak,graphics["used"].toDouble(-1));
            if(graphics.contains("error"))resetBurst();
            needsRefresh=true;render();
        });
        connect(&reader,&QProcess::readyReadStandardOutput,this,[this]{
            while(reader.canReadLine())receive(QJsonDocument::fromJson(reader.readLine()).object());
        });
        connect(&reader,&QProcess::finished,this,[this]{readerFailed();});
        connect(&reader,&QProcess::errorOccurred,this,[this]{readerFailed();});
        connect(&watchdog,&QTimer::timeout,this,[this]{check();});
        watchdog.setTimerType(Qt::PreciseTimer);watchdog.start(250);configure();
    }
    ~Resources()override{
        watchdog.stop();
        for(auto child:{&gpu,&reader}){
            child->disconnect(this);child->closeWriteChannel();
            if(child->state()!=QProcess::NotRunning&&!child->waitForFinished(350)){
                child->kill();child->waitForFinished(500);
            }
        }
    }
};
} // namespace insights
