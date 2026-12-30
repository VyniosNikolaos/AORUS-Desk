// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "history.h"
#include "tray_status.h"
#include "zram.h"
namespace cooling {

class Details final:public QDialog{
#ifdef DESK_TEST
    friend struct CoolingTests;
#endif
    QTabWidget *tabs=new QTabWidget;
    QLabel *stamp=label("",10,muted);
    QList<QTableWidget*> tables;
    int pos=0;
    void put(QString title,QString value,QString note={}){
        auto t=tables.at(tabs->currentIndex());
        if(pos>=t->rowCount())t->setRowCount(pos+1);
        int column=0;
        for(auto &text:{title,value,note}){
            auto item=t->item(pos,column);
            if(!item){item=new QTableWidgetItem;t->setItem(pos,column,item);}
            item->setText(text);item->setToolTip(text);
            item->setForeground(column==2?muted:column==1?teal:textColor);
            column++;
        }
        pos++;
    }
public:
    explicit Details(QWidget *p):QDialog(p){
        setWindowTitle("AORUS Desk • Diagnostics");resize(874,590);
        auto v=new QVBoxLayout(this);v->setContentsMargins(18,16,18,16);
        auto h=new QHBoxLayout;h->addWidget(label("Diagnostics",15,textColor,true));h->addStretch();
        stamp->setMinimumWidth(225);stamp->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
        h->addWidget(stamp);v->addLayout(h);v->addWidget(tabs,1);tabs->setDocumentMode(true);
        for(QString name:{"Workload","CPU and power","Sensors","Fan driver"}){
            auto t=new QTableWidget(0,3);
            t->setHorizontalHeaderLabels({"Signal","Reading","Context"});
            t->verticalHeader()->hide();t->verticalHeader()->setDefaultSectionSize(32);
            t->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
            t->horizontalHeader()->setStretchLastSection(true);t->setColumnWidth(0,204);t->setColumnWidth(1,202);
            t->setEditTriggers(QAbstractItemView::NoEditTriggers);t->setSelectionBehavior(QAbstractItemView::SelectRows);
            t->setShowGrid(false);t->setWordWrap(false);t->setFrameShape(QFrame::NoFrame);
            t->setStyleSheet("QTableWidget {background:"+col(boxColor)+";} QHeaderView::section{background:"+col(subtle)+";color:"+col(textColor)+";padding:6px;border:0;}");
            tabs->addTab(t,name);tables<<t;
        }
        auto bottom=new QHBoxLayout;v->addLayout(bottom);
        auto monitor=button("Open System Monitor");bottom->addWidget(monitor);bottom->addStretch();
        bottom->addWidget(label("Read only   ·   Hover for full values",9,muted));
        auto close=button("Done",true);bottom->addWidget(close);
        connect(close,&QPushButton::clicked,this,&QDialog::accept);
        connect(monitor,&QPushButton::clicked,this,[this]{
            if(!QProcess::startDetached("/usr/bin/plasma-systemmonitor",{}))
                QMessageBox::information(this,"System Monitor","Plasma System Monitor could not be opened.");
        });
    }
    void onChange(std::function<void()> cb){connect(tabs,&QTabWidget::currentChanged,this,cb);}
    void fanTab(){tabs->setCurrentIndex(3);}
    void refresh(const QList<Reading>& rows,bool stale){
        if(!isVisible() || rows.empty())return;
        auto& s=rows.last();auto th=s["thermal"].toObject();auto count=s["package_throttle"].toObject();
        auto table=tables.at(tabs->currentIndex());table->setUpdatesEnabled(false);pos=0;
        Summary stats(rows);
        stamp->setText((stale?"Stale   ·   ":"Last sample   ·   ")+timeAt(s));
        switch(tabs->currentIndex()){
        case 0:{
            put("Recorded window",QString::number(stats.elapsed,'f',0)+" s",QString("%1 samples   ·   %2 gaps").arg(stats.count).arg(stats.gaps));
            put("CPU load",val(s["load_pct"],"%",1),"Across logical CPUs, excluding I/O wait");
            const auto mem=memoryFigures(s);
            put("RAM installed",gib(mem["ram_installed_gib"]),"Physical modules reported by firmware");
            put("RAM reserved",gib(mem["ram_reserved_gib"]),"Installed minus "+gib(mem["ram_total_gib"])+" usable by Linux");
            put("RAM used",gib(mem["ram_used_gib"]),"Usable minus available");
            put("RAM available",gib(mem["ram_available_gib"]),"Includes memory Linux can reclaim");
            put("Memory pressure",val(mem["some_avg10_pct"],"%",2),
                "Some tasks stalled   ·   "+val(mem["full_avg10_pct"],"% all stalled",2)+"   ·   10 s average");
            put("Swap used",gib(mem["swap_used_gib"]),gib(mem["swap_available_gib"])+" free   ·   "+gib(mem["swap_total_gib"])+" total");
            put("Package peak",metrics[0].format(stats.peak),"Highest sample in the selected window");
            put("Thermal events",stats.thermalSamples?QString::number(stats.events):"—","New package events in measured intervals");
            put("Thermal limiting",stats.thermalSamples?QString::number(stats.ms)+" ms":"—","New time in measured intervals");
            put("Since boot",val(count["count"]," events"),val(count["total_time_ms"]," ms total")+"   ·   "+val(count["max_time_ms"]," ms longest"));
            put("System suspends",val(s["suspends_since_boot"]),"Successful system sleeps since boot");
            put("I/O pressure",val(s["io_some_avg10_pct"],"%",2),"Some tasks stalled   ·   "+val(s["io_full_avg10_pct"],"% all stalled",2)+"   ·   10 s average");
            for(auto k:s["disks"].toObject().keys()){
                auto d=s["disks"][k];
                put(k,val(d["busy_pct"],"% active",1),val(d["read_mib_s"]," MiB/s read",1)+"   ·   "+val(d["write_mib_s"]," MiB/s written",1));
            }
            put("Recent events","Newest first","Gaps are excluded from thermal totals");
            for(int i=int(rows.size())-1;i>=0 && pos<55;i--){
                const auto &r=rows.at(i);
                if(r["new_suspends"].toInt()>0)put(timeAt(r),"System resumed",val(r["new_suspends"]," sleep event(s)"));
                else if(r["gap"].toBool())put(timeAt(r),"Sample gap","No interpolation");
                if(r["new_events"].toInt()||r["throttle_ms"].toInt())
                    put(timeAt(r),val(r["new_events"]," thermal events"),val(r["throttle_ms"]," ms")+"   ·   "+val(r["thermal"]["package_c"]," °C at sample"));
            }
            break;
        }
        case 1:{
            auto f=s["frequency"];
            put("Desktop profile",word(s["power_profile"]),word(s["cpu_driver"])+ageNote(s,"desktop_profile"));
            put("Turbo permitted",state(s["turbo_disabled"],true),"Permission to boost, independent of load");
            put("HWP dynamic boost",state(s["dynamic_boost"]),"Extra boost on I/O wake-up");
            put("Peak clock",val(f["peak_mhz"]," GHz",2,1000),val(f["above_base"])+" of "+val(f["compared"])+" policies above base at sample");
            put("Performance range",val(s["min_perf_pct"],"%")+" – "+val(s["max_perf_pct"],"%"),"Intel P-state");
            put("CPU package draw",val(s["package_w"]," W",1),
                s["energy_source"].toString("Average between energy counter samples")+ageNote(s,"energy"));
            put("RAM draw",val(s["ram_w"]," W",1),
                s["ram_w"].isDouble()?"Intel DRAM energy counter":"No separate DRAM energy reading available");
            for(auto k:s["package_limits_w"].toObject().keys()){
                auto domain=s["package_limits_w"][k];
                put(k,val(domain["long_term"]," W")+" / "+val(domain["short_term"]," W"),"Long / short limits   ·   "+state(domain["enabled"]));
            }
            for(auto v:s["policies"].toArray()){
                auto p=v.toObject();
                put("CPUs "+policyIds(p["policies"].toArray()),val(p["max_mhz"]," GHz cap",2,1000),
                    word(p["governor"])+"   ·   "+word(p["epp"]));
            }
            for(int i=0;i<32;i++){
                auto clock=f["mhz"][QString::number(i)];
                if(clock.isDouble())put("CPU "+QString::number(i),val(clock," MHz"),"Current sampled clock");
            }
            break;
        }
        case 2:{
            auto b=s["battery"];auto hot=th["hottest_core"].toObject();
            put("CPU package",val(th["package_c"]," °C"),val(th["critical_c"]," °C critical threshold"));
            put("Hottest core",val(hot["c"]," °C"),word(hot["label"]));
            put("NVIDIA GPU",word(s["gpu_runtime_after"]),"PCI runtime state only");
            put("GPU time active",val(s["gpu_active_ms"]," s",1,1000),val(s["gpu_suspended_ms"]," s suspended",1,1000));
            for(auto k:th["other_c"].toObject().keys())
                put(k,val(th["other_c"][k]," °C",1),k.startsWith("nvme/")?"NVMe composite temperature":"Memory module sensor"+ageNote(s,"ram_temperature"));
            for(auto k:s["archive_hdd"].toObject().keys()){
                auto hdd=s["archive_hdd"][k];
                put(word(hdd["label"])+" · "+k,archiveTemp(hdd),"WD SMART   ·   "+archiveRate(hdd)+" while active   ·   Idle drives skipped");
            }
            put("Battery",val(b["percent"],"%"),word(b["status"]));
            put("Battery flow",val(b["flow_w"]," W",2),val(b["voltage_v"]," V",2)+"   ·   "+val(b["current_a"]," A",2)+"   ·   Magnitude at pack");
            put("Charge now",val(b["now_uah"]," mAh",0,1000),"Charge reported by the battery gauge");
            put("Full / design capacity",val(b["full_uah"],"",0,1000)+" / "+val(b["design_uah"]," mAh",0,1000),"Gauge estimates, charge policy may affect them");
            for(auto k:th["cores_c"].toObject().keys())put(k,val(th["cores_c"][k]," °C"),"coretemp");
            break;
        }
        case 3:{
            put("Model",word(s["model"]),"BIOS "+word(s["bios"]));
            put("Kernel",word(s["kernel"]),"Running kernel");
            for(auto m:{"WMBC","WMBD"})put(m,s["wmi_guids"][m].toBool()?"Present":"Unavailable","Gigabyte firmware method identifier");
            const bool desk=s["sensor_module"].toBool();
            const auto absent=s["bios"]!="FF2" || s["model"]!="AORUS 16X ASG"?"Hardware or BIOS has not been validated":
                s["kernel"].toString().endsWith("-lts")?"LTS fallback skips automatic loading":
                "Check aorus-desk-sensors.service on the main kernel";
            put("AORUS module",word(s["driver_version"]),desk?"aorus_desk_sensors   ·   Read only":
                s["driver_version"].isString()?"External driver":"Desk sensor module is absent on this kernel");
            put("Fan interface",s["fan_mode_node_present"].toBool()?"Present":"Unavailable",
                desk?"Driver has no fan or charge controls":absent);
            put("Reported mode",word(s["fan_mode"]),stale?"Stale sample":desk?(s["controller_age_s"].isDouble()?
                "Firmware read   ·   "+val(s["controller_age_s"]," s ago"):"Firmware read failed"):
                s["driver_version"].isString()?"External driver values may be cached":"No firmware reading");
            if(desk){
                put("FAN1 field",val(s["fan1_raw"]),"Raw request field   ·   Scale unverified");
                const auto flags=s["fan_flags"].toObject();
                QStringList active;
                for(auto name:flags.keys())if(flags[name].toInt())active<<name;
                put("FF2 flags",flags.isEmpty()?"—":active.isEmpty()?"None":active.join(" + "),"Exact cooling submode unverified");
            }
            put("Snapshot",s["snapshot_supported"].toBool()?"Available":"Unavailable",
                s["snapshot_supported"].toBool()?"Fan curve → Capture snapshot":"You can still open saved curves");
            auto rpm=th["rpm"].toObject();
            for(auto k:{"fan1","fan2","fan3","fan4"}){
                if(!rpm.contains(k)&&QString(k)>"fan2")continue;
                put(k,val(rpm[k]," RPM"),stale?"Stale sample":!rpm.contains(k)?"Channel absent":
                    !rpm[k].isDouble()?"Sensor read failed":QString(k)>"fan2"?"Extra channel, mapping unverified":
                    "Tachometer   ·   "+timeAt(s));
            }
            for(auto k:th["pwm_raw"].toObject().keys())put(k,val(th["pwm_raw"][k]),"Raw PWM reading, scale unverified");
            put("Charge mode",val(s["charge_mode"]),"Driver report only");
            put("Reported limit",val(s["charge_limit"],"%"),"Applies only in a compatible charge mode");
            break;
        }
        }
        table->setRowCount(pos);table->setUpdatesEnabled(true);
    }
};

static QByteArray encode(const Reading& s){return QJsonDocument(s).toJson(QJsonDocument::Compact)+'\n';}

class Page final:public QWidget{
    QPointer<ZramPage> swapView;
    QProcess reader,energy;
    QTimer ticker;
    int refreshMs=1000,requestedMs=1000;
    QLabel *sampling=label("Read only   ·   1 s sampling",9,muted);
    QFile recording;
    int recorded=0;
    QList<Reading> history;
    Chart *top,*bottom;
    Details *details;
    QComboBox *range;
    QPushButton *record,*save,*watts,*charts;
    QLabel *stamp,*foot,*fan,*fanNote,*package,*gpu,*ram,*ramSize,*usable,*ramTemp,*ssd,*hot,*cap,*clock,*battery;
    bool pending=false,stale=true,ending=false;
    double requested=0,wattTime=-100,wattsValue=0;
    std::function<void(const deskTray::Display&)> trayUpdate;
    std::function<deskTray::Reference(const QJsonObject&,bool)> statusCheck;
    QList<Reading> visibleRows()const{
        if(history.empty())return {};
        const qint64 first=qRound64(history.constLast()["boot_s"].toDouble()*1000)-range->currentData().toInt()*1000;
        qsizetype i=0;
        while(i<history.size() && qRound64(history.at(i)["boot_s"].toDouble()*1000)<first)i++;
        return history.mid(i);
    }
    void render(){
        auto data=visibleRows();if(data.empty())return;
        const auto& s=data.constLast();Summary stats(data);
        if(isVisible()){top->render(data,stats);bottom->render(data,stats);}
        stamp->setText((stale?"Stale   ·   ":"Live   ·   ")+timeAt(s));
        stamp->setStyleSheet("color:"+col(stale?warn:teal));
        bool pair=s["thermal"]["rpm"]["fan1"].isDouble() && s["thermal"]["rpm"]["fan2"].isDouble();
        fan->setText(fanText(s));fan->setStyleSheet("color:"+col(!pair || stale?warn:teal));
        fanNote->setText(stale?"Stale readings   ·   "+timeAt(s):s["fan_mode_node_present"].toBool()?
              (pair?"Driver mode   ·   "+word(s["fan_mode"])+"   ·   Read only":"Missing RPM reading   ·   See Driver"):
              "No fan interface detected. The fans may still be spinning.");
        const auto runtime=s["gpu_runtime_after"].toString();
        const QString power=gpuState(s);
        gpu->setText(power);
        gpu->setToolTip("RTX PCI runtime state   ·   "+runtime+"\nThis state applies only to the graphics card.");
        hot->setText(val(s["thermal"]["hottest_core"]["c"]," °C"));
        const auto mem=memoryFigures(s);
        ramSize->setText(val(mem["ram_installed_gib"],"",2)+" / "+gib(mem["ram_reserved_gib"]));
        ram->setText(val(mem["ram_used_gib"],"",2)+" / "+gib(mem["ram_available_gib"]));
        usable->setText(gib(mem["ram_total_gib"])+" usable RAM");
        ram->setToolTip(gib(mem["ram_total_gib"])+" usable   ·   "+val(mem["some_avg10_pct"],"% memory pressure",2));
        ramTemp->setToolTip("DDR5 modules"+ageNote(s,"ram_temperature"));
        ramTemp->setText(temps(s,"spd5118"));ssd->setText(temps(s,"nvme"));
        cap->setText(limits(s));
        clock->setText(val(s["frequency"]["peak_mhz"]," GHz",2,1000)+"  ·  Turbo "+state(s["turbo_disabled"],true).toLower());
        battery->setText(val(s["battery"]["percent"],"%")+(s["ac_online"].isDouble()?(s["ac_online"].toInt()?"  ·  AC":"  ·  Battery"):""));
        bool direct=s["energy_readable"].toBool();
        package->setText(val(s["package_w"]," W",1));
        package->setToolTip(s["energy_source"].toString("Intel package energy counter")+ageNote(s,"energy"));
        watts->setVisible(!direct || energy.state()!=QProcess::NotRunning);
        foot->setText(recording.isOpen()?QString("Recording   ·   %1 samples saved   ·   %2").arg(recorded).arg(stats.status()):
            QString("%1 samples   ·   %2   ·   %3 suspends since boot").arg(stats.count).arg(stats.status()).arg(val(s["suspends_since_boot"])));
        foot->setStyleSheet("color:"+col(stats.events||stats.ms?warn:muted));
        details->refresh(data,stale);save->setEnabled(true);
        const auto reference=statusCheck?statusCheck(s,stale):deskTray::Reference{};
        if(trayUpdate){
            const auto readings=val(s["thermal"]["package_c"]," °C")+"   ·   "+val(s["load_pct"],"% CPU")+
                "   ·   "+fanText(s);
            trayUpdate(deskTray::format(s,stale,readings,stats.status(),power,reference));
        }
    }
    void markStale(){
        if(swapView)swapView->markStale();
        if(!stale){stale=true;render();}
        if(history.empty())stamp->setText("Reader unavailable");
    }
    void request(){
        double t=bootSeconds();
        if(!history.empty() && t-history.last()["boot_s"].toDouble()>5.5)markStale();
        if(pending){
            if(t-requested>4.5){markStale();reader.kill();pending=false;}
            return;
        }
        pending=true;requested=t;requestedMs=refreshMs;
        if(reader.state()==QProcess::NotRunning)
            reader.start("/usr/bin/python3",{"-I","-B","-u",assets()+"telemetry.py","--pipe"});
        if(reader.write(swapView&&swapView->wantsGroups()?"sample-groups\n":"sample\n")<0){pending=false;markStale();reader.kill();}
    }
    void accept(Reading s){
        double t=s["boot_s"].toDouble();
        if(!valid(s) || (!history.empty() && t<=history.last()["boot_s"].toDouble())){markStale();return;}
        if(!history.empty() && (stale || t-history.last()["boot_s"].toDouble()>5.5 || s["gap"].toBool())){
            s["gap"]=true;
            for(auto key:{"interval_s","load_pct","new_events","throttle_ms","package_w","ram_w","platform_w","swap_in_mib_s","swap_out_mib_s"})s[key]=QJsonValue::Null;
            auto ages=s["source_age_s"].toObject();ages.remove("energy");s["source_age_s"]=ages;
            s["disks"]=QJsonObject();
        }
        if(!s["gap"].toBool() && !s["energy_readable"].toBool() && t-wattTime>=0 && t-wattTime<3.5){
            s["package_w"]=wattsValue;
            s["energy_source"]="Session energy reader";
            auto ages=s["source_age_s"].toObject();ages["energy"]=t-wattTime;s["source_age_s"]=ages;
        }
        stale=false;
        // 900 seconds at the fastest supported rate, including both endpoints.
        const auto earliest=qRound64(1000*t)-900000;
        while(!history.empty() && (history.size()>=4501 || qRound64(1000*history.constFirst()["boot_s"].toDouble())<earliest))
            history.removeFirst();
        // Names belong to this live view only. Strip before history, replay or disk writes.
        const auto groups=s.take("swap_groups");
        if(swapView)swapView->observe(s,groups);
        history<<s;
        if(recording.isOpen()){
            auto line=encode(s);
            if(recording.write(line)!=line.size() || !recording.flush()){
                auto reason=recording.errorString();stopRecording();
                QMessageBox::warning(this,"Recording interrupted",reason);
            }else recorded++;
        }
        render();
    }
    void stopRecording(){
        recording.close();record->setText("Record");record->setToolTip("Save new readings continuously as JSON lines");
    }
    void startRecording(QString path){
        if(!path.endsWith(".jsonl",Qt::CaseInsensitive))path+=".jsonl";
        recording.setFileName(path);
        if(!recording.open(QIODevice::WriteOnly|QIODevice::NewOnly)){
            QMessageBox::warning(this,"Choose a new recording file",recording.errorString());return;
        }
        recorded=0;record->setText("Stop recording");record->setToolTip(path);
    }
    void exportRows(QString path,const QList<Reading>& rows){
        QSaveFile out(path);
        if(!out.open(QIODevice::WriteOnly)){QMessageBox::warning(this,"Export failed",out.errorString());return;}
        for(auto& row:rows){
            auto line=encode(row);
            if(out.write(line)!=line.size()){QMessageBox::warning(this,"Export failed",out.errorString());return;}
        }
        if(!out.commit())QMessageBox::warning(this,"Export failed",out.errorString());
        else {save->setToolTip("Saved "+path);QToolTip::showText(save->mapToGlobal(QPoint(0,save->height())),"History saved",save);}
    }
    void setupEnergy(){
        connect(watts,&QPushButton::clicked,this,[this]{
            if(energy.state()!=QProcess::NotRunning){
                ending=true;energy.closeWriteChannel();watts->setEnabled(false);return;
            }
            if(QMessageBox::question(this,"Read CPU package watts",
                "Authorize a read-only Intel energy counter for up to 30 minutes? "
                "The helper drops privileges after opening the counter. Power limits stay unchanged.",
                QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
            ending=false;watts->setText("Stop");
            energy.start("/usr/bin/pkexec",{"--disable-internal-agent",assets()+"aorus-energy"});
        });
        connect(&energy,&QProcess::readyReadStandardOutput,this,[this]{
            while(energy.canReadLine()){
                auto parts=energy.readLine().trimmed().split(' ');if(parts.size()!=2)continue;
                bool ok=false,ok2=false;double t=parts.first().toDouble(&ok),w=parts.last().toDouble(&ok2);
                if(ok&&ok2&&w>=0&&w<500){wattTime=t;wattsValue=w;}
            }
        });
        connect(&energy,&QProcess::finished,this,[this](int rc,QProcess::ExitStatus){
            watts->setText("Read watts");watts->setEnabled(true);wattTime=-100;
            if(!ending && rc && rc!=126)
                QMessageBox::information(this,"Energy counter unavailable","No power settings were changed. Live watts require authorization and a readable Intel package counter.");
        });
        connect(&energy,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){
            if(e==QProcess::FailedToStart){watts->setText("Read watts");watts->setEnabled(true);watts->setToolTip("KDE authorization unavailable");}
        });
    }
public:
    void showEvent(QShowEvent *e)override{
        QWidget::showEvent(e);
        const auto data=visibleRows();
        if(!data.isEmpty()){Summary stats(data);top->render(data,stats);bottom->render(data,stats);}
    }
    bool capturing()const{return recording.isOpen();}
    void setRefresh(int ms){
        if(ms!=200 && ms!=500 && ms!=1000 && ms!=2000 && ms!=5000)return;
        refreshMs=ms;
        sampling->setText("Read only   ·   "+QString::number(ms/1000.,'g',2)+" s sampling");
        if(ticker.isActive()){
            // Schedule from the last request so a switch to 5 s never adds
            // a full 5 s to an already partially elapsed interval.
            int elapsed=qRound(std::clamp(bootSeconds()-requested,0.,6.)*1000);
            ticker.start(std::max(1,ms-elapsed));
        }
    }
    explicit Page(bool live=true,int initialMs=1000){
        setRefresh(initialMs);
        auto v=new QVBoxLayout(this);v->setContentsMargins(0,13,0,0);v->setSpacing(12);
        auto controls=new QHBoxLayout;controls->setSpacing(9);v->addLayout(controls);
        stamp=label("Reading sensors…",10,teal,true);controls->addWidget(stamp);
        controls->addStretch();
        range=new QComboBox;range->setAccessibleName("History length");
        for(int m:{1,5,15})range->addItem(QString("%1 min").arg(m),m*60);
        controls->addWidget(range);record=button("Record");save=button("Export");save->setEnabled(false);
        stopRecording();save->setToolTip("Save the selected history window as JSON lines");
        auto info=button("Diagnostics",true);
        for(auto b:{record,save,info})controls->addWidget(b);
        auto content=new QHBoxLayout;v->addLayout(content,1);content->setSpacing(14);
        auto left=new QVBoxLayout;left->setSpacing(12);content->addLayout(left,60);
        auto right=new QVBoxLayout;right->setSpacing(12);content->addLayout(right,40);
        top=new Chart(left,teal,0);bottom=new Chart(left,blue,1);
        auto row=[](QVBoxLayout* c, QString key, QColor tone){
            auto l=new QHBoxLayout;l->addWidget(label(key,10,muted));l->addStretch();
            auto out=label("—",10,tone,true);l->addWidget(out);c->addLayout(l);return out;
        };
        auto a=panel(right);
        auto fanHead=new QHBoxLayout;fanHead->addWidget(label("Internal fans",12,textColor,true));fanHead->addStretch();
        auto driver=button("Driver");charts=button("Charts");
        charts->setToolTip("Show both fan RPM charts. Click again to return to the previous metrics.");
        for(auto b:{charts,driver}){
            b->setStyleSheet("QPushButton {padding:3px 9px;font-size:9pt;}");fanHead->addWidget(b);
        }
        a->addLayout(fanHead);
        connect(charts,&QPushButton::clicked,this,[this,first=0,second=1]()mutable{
            if(top->choice->currentIndex()==7 && bottom->choice->currentIndex()==8){
                top->choice->setCurrentIndex(first);bottom->choice->setCurrentIndex(second);
            }else{
                first=top->choice->currentIndex();second=bottom->choice->currentIndex();
                top->choice->setCurrentIndex(7);bottom->choice->setCurrentIndex(8);
            }
        });
        fan=row(a,"Fan 1 / Fan 2",warn);fanNote=label("Detecting sensor channels…",9,muted);fanNote->setWordWrap(true);a->addWidget(fanNote);
        auto b=panel(right,1);auto heading=new QHBoxLayout;b->addLayout(heading);
        heading->addWidget(label("Other sensors",12,textColor,true));heading->addStretch();
        usable=label("",9,muted);heading->addWidget(usable);
        gpu=row(b,"NVIDIA GPU",teal);hot=row(b,"Hottest CPU core",textColor);
        ramSize=row(b,"RAM installed / reserved",textColor);
        ram=row(b,"RAM used / available",textColor);ramTemp=row(b,"RAM temperature",textColor);
        ssd=row(b,"NVMe drives",textColor);
        auto c=panel(right,1);c->addWidget(label("Power and boost",12,textColor,true));
        clock=row(c,"Peak clock",textColor);cap=row(c,"CPU limits",textColor);
        auto flow=new QHBoxLayout;c->addLayout(flow);flow->addWidget(label("CPU draw",10,muted));flow->addStretch();
        package=label("—",10,teal,true);flow->addWidget(package);
        watts=button("Read watts");watts->setToolTip("Optional read-only session with desktop authorization");
        watts->setStyleSheet("QPushButton {padding:3px 9px;font-size:9pt;}");flow->addWidget(watts);
        battery=row(c,"Battery",textColor);
        auto footer=new QHBoxLayout;v->addLayout(footer);foot=label("Waiting for data",9,muted);
        footer->addWidget(foot);footer->addStretch();footer->addWidget(sampling);
        details=new Details(this);
        auto refresh=[this]{render();};
        details->onChange(refresh);
        connect(info,&QPushButton::clicked,this,[this]{details->show();details->raise();render();});
        connect(driver,&QPushButton::clicked,this,[this]{details->fanTab();details->show();details->raise();render();});
        for(auto box:{top->choice,bottom->choice,range})connect(box,&QComboBox::currentIndexChanged,this,refresh);
        auto filename=[](QString tag){return QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
            .filePath("AORUS-"+tag+"-"+QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss")+".jsonl");};
        connect(record,&QPushButton::clicked,this,[this,filename]{
            if(recording.isOpen())stopRecording();
            else{
                auto path=QFileDialog::getSaveFileName(this,"New recording",filename("run"),"JSON lines (*.jsonl)",nullptr,QFileDialog::DontConfirmOverwrite);
                if(!path.isEmpty())startRecording(path);
            }
            render();
        });
        connect(save,&QPushButton::clicked,this,[this,filename]{
            auto rows=visibleRows();
            auto path=QFileDialog::getSaveFileName(this,"Export selected history",filename("history"),"JSON lines (*.jsonl)");
            if(path.isEmpty())return;
            if(recording.isOpen() && QFileInfo(path)==QFileInfo(recording.fileName())){
                QMessageBox::information(this,"Recording active","Choose a different export file.");return;
            }
            exportRows(path,rows);
        });
        setupEnergy();
        connect(&reader,&QProcess::readyReadStandardOutput,this,[this]{
            while(reader.canReadLine()){
                auto s=QJsonDocument::fromJson(reader.readLine()).object();
                pending=false;
                if(std::abs(bootSeconds()-s["boot_s"].toDouble())>4.5){markStale();continue;}
                s["refresh_ms"]=requestedMs;
                accept(s);
            }
        });
        connect(&reader,&QProcess::finished,this,[this]{pending=false;markStale();});
        connect(&reader,&QProcess::errorOccurred,this,[this]{pending=false;markStale();});
        connect(&ticker,&QTimer::timeout,this,[this]{
            if(ticker.interval()!=refreshMs)ticker.setInterval(refreshMs);
            request();
        });
        if(live){ticker.setTimerType(Qt::PreciseTimer);ticker.start(refreshMs);QTimer::singleShot(0,this,[this]{request();});}
    }
    void setTray(std::function<void(const deskTray::Display&)> notify){trayUpdate=std::move(notify);}
    void setInspector(std::function<void(Reading)> open){
        top->graph->link(bottom->graph,open);bottom->graph->link(top->graph,std::move(open));
    }
    void setSwapView(ZramPage* view){swapView=view;}
    void setObserver(std::function<deskTray::Reference(const QJsonObject&,bool)> notify){statusCheck=std::move(notify);}
    QList<Reading> recentSamples()const{return history;}
    ~Page()override{
        ticker.stop();recording.close();
        for(auto p:{&reader,&energy}){
            p->disconnect(this);
            if(p->state()==QProcess::NotRunning)continue;
            p->closeWriteChannel();
            if(!p->waitForFinished(450)){p->kill();p->waitForFinished(300);}
        }
        delete top;delete bottom;
    }
#ifdef DESK_TEST
    friend struct CoolingTests;
#endif
};
} // namespace cooling
