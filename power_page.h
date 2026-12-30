// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "power_editor.h"
#include "power_default.h"

namespace powerplan {
class Page final:public QWidget{
    Records records{home()+"Power profiles"};
    std::array<Card*,profileCount> cards{};
    int chosen=automaticSlot(1);
    QProcess process;
    std::optional<Plan> active,returnPlan,pending;
    std::optional<State> live,entry;
    long long deadline=0;
    int requestedMinutes=0;
    int ac=-1,marker=-1;
    bool explicitPreview=false;
    QByteArray reviewed;
    bool stopping=false,stale=true,confirmedExit=false;
    bool reviewComfortWhenReady=false;
    QLabel *status,*effective,*sensors,*preview,*message;
    QPushButton *apply,*restore,*edit,*trial;
    QComboBox *duration,*view;
    QTableWidget *table;
    QTimer tick;
    std::function<void(QString,bool)> tray;
    struct Group {Summary summary;QString profile,detail;};
    QMap<QString,Group> aggregate;
    Summary allProfiles;
    QString lastKey,currentName,currentDetail,matchingName;
    double lastTime=0;
    QString trialName,trialKey,trialStamp;
    double trialStart=0,trialFirst=0;
    Summary measured;
    bool waiting()const{return pending.has_value()||stopping;}
    bool running()const{return process.state()!=QProcess::NotRunning;}
    bool fresh(double maxAge=5.5)const{return live&&!stale&&cooling::bootSeconds()-lastTime<=maxAge;}
    bool automatic()const{return !active && fresh() && knownDefault(*live,ac,marker);}
    QString issue()const{
#ifndef DESK_TEST
        if(!deskplatform::board().verified()||!supportedBins)
            return "Monitoring only. CPU control requires the verified ASG firmware and 32-thread layout.";
        if(!QFileInfo::exists("/usr/bin/pkexec"))return "Install polkit to authorize a power session.";
#endif
        if(!records.planIssue.isEmpty())return records.planIssue;
        if(!fresh())return "Awaiting live Intel policies. Check Cooling → Diagnostics.";
        const State& initial=entry?*entry:*live;
        if(!supportedBins)return "Unrecognized CPU layout. Power control is unavailable.";
        for(int i=0;i<16;i++)if(protectedCpu(i)&&initial[i].mhz>ceiling(i))
            return "Protected P-cores exceed base frequency. Check the optional base-cap service.";
        if(!allowedByEntry(initial,records.plans[chosen],knownDefault(initial,ac,marker)))
            return "Preset exceeds an existing CPU ceiling. Lower the preset to continue.";
        return {};
    }
    void note(const QString& text,bool alert=false){
        message->setText(fontMetrics().elidedText(text,Qt::ElideRight,std::max(width()-60,600)));
        message->setToolTip(text);message->setStyleSheet("color:"+col(alert?warn:muted));
    }
    void refresh(){
        QString state=fresh()?(matchingName.isEmpty()?"Custom / External":matchingName+"   ·   Matching limits"):"Reading CPU policies…";
        if(automatic())state=title(automaticSlot(ac))+"   ·   Default   ·   Verified";
        if(active)state=title(active->slot)+(fresh()&&*live==active->cpu?"   ·   Verified":"   ·   Checking");
        if(stopping)state="Restoring CPU limits…";
        else if(pending)state=active?"Changing profile…":"Waiting for authorization…";
        else if(deadline && active){
            int secs=std::max(0,int(deadline-cooling::bootSeconds()));
            state+=QString("   ·   %1:%2 remaining").arg(secs/60).arg(secs%60,2,10,QChar('0'));
        }
        status->setText(state);
        if(tray)tray(state,running()&&!stopping);
        const auto& p=records.plans[chosen];
        auto text=limits(p.cpu)+"    ·    "+prefText(commonHint(p.cpu));
        preview->setText(text);preview->setToolTip(text);
        if(!fresh()){
            effective->setText("Waiting for CPU policies");
            sensors->setText("Waiting for telemetry");
        }
        auto problem=issue();
        apply->setText("Apply "+title(chosen)+"…");
        apply->setEnabled(!waiting() && problem.isEmpty() && trialName.isEmpty() &&
                          (!active||(fresh()&&*live==active->cpu)));
        apply->setToolTip(problem.isEmpty()?"Review the CPU settings before applying":problem);
        edit->setEnabled(!waiting()&&records.planIssue.isEmpty());
        restore->setEnabled(running()&&!stopping);
        restore->setText(pending&&!active?"Cancel":(entry&&knownDefault(*entry,ac,marker))?
                         "Return to "+title(automaticSlot(ac)):"Restore system");
        trial->setEnabled(!trialName.isEmpty()||(fresh()&&!waiting()&&!lastKey.isEmpty()&&
            (!active||*live==active->cpu)&&records.historyIssue.isEmpty()));
        trial->setText(trialName.isEmpty()?"Start trial…":"Finish trial   ·   "+timeText(cooling::bootSeconds()-trialStart));
    }
    void select(int slot){
        chosen=slot;
        for(int j=0;j<profileCount;j++)cards[j]->setChecked(j==slot);
        duration->clear();
        if(!defaultMinutes(slot))duration->addItem("Until restored or quit",0);
        for(int n:{1,5,10,15,30,60,120})duration->addItem(QString("%1 min").arg(n),n);
        duration->setCurrentIndex(duration->findData(defaultMinutes(slot)));
        auto msg=issue();
        if(msg.isEmpty())note(defaultMinutes(slot)?title(slot)+" returns to your prior profile when the timer ends.":
            "Review the limits before applying a temporary override.");
        else note(msg,true);
        refresh();
    }
    void configure(){
        Editor dialog(this,records.plans[chosen]);
        if(dialog.exec()!=QDialog::Accepted)return;
        auto error=records.savePlan(dialog.resultPlan());
        if(!error.isEmpty()){note(error,true);return;}
        cards[chosen]->refresh(records.plans[chosen]);
        refresh();note("Saved for manual use. Automatic defaults still use the built-in limits.");
    }
    void cancelTrial(QString reason){
        if(trialName.isEmpty())return;
        trialName.clear();note(reason,true);
    }
    void saveTrial(){
        if(!trialName.isEmpty()){
            if(!measured.intervals){note("Wait for the first complete sample interval.",true);return;}
            auto row=measured.data();
            row["profile"]=currentName;row["task"]=trialName;row["time"]=trialStamp;
            row["elapsed"]=cooling::bootSeconds()-trialStart;
            row["key"]=trialKey;row["details"]=currentDetail;
            auto error=records.add(row);
            if(!error.isEmpty()){note(error,true);return;}
            trialName.clear();view->setCurrentIndex(1);draw();refresh();note("Trial saved. Compare runs of the same workload.");
            return;
        }
        bool ok=false;
        auto name=QInputDialog::getText(this,"Time a workload","Workload name   ·   begin timing with OK",
                                        QLineEdit::Normal,QString(),&ok).simplified();
        if(!ok||name.isEmpty()||!trial->isEnabled())return;
        trialName=name.left(60);trialKey=lastKey;measured={};trialStart=cooling::bootSeconds();
        trialStamp=QDateTime::currentDateTime().toString(Qt::ISODate);
        trialFirst=0;refresh();note("Timing "+trialName+". Finish when your workload completes.");
    }
    void draw(){
        int n=0;
        bool showRamPower=false,showTemp=false;
        auto row=[&](const QString& name,const QJsonObject& data,const QString& detail,bool total=false){
            if(data["seconds"].toDouble()<=0 || data["intervals"].toInt(-1)==0)return;
            if(n>=table->rowCount())table->insertRow(n);
            auto number=[&](QString k,int prec=0){return cooling::val(data[k],"",prec);};
            const auto time=timeText(data["elapsed"].toDouble(data["seconds"].toDouble()));
            showRamPower|=data["ram_w"].isDouble();
            showTemp|=data["dimm_mean_c"].isDouble();
            QStringList cells={name,time,number("mean",1)+" / "+number("peak"),number("fan1")+" / "+number("fan2"),
                              number("ms_min",1),number("watts",1),
                              number("ram_mean_gib",1)+" / "+number("ram_peak_gib",1),number("ram_w",1),
                              number("dimm_mean_c",1)+" / "+number("dimm_peak_c",1),number("cpu_wh",3),"—"};
            auto domain=[&](QString key,QString coverage){
                if(!data[key].isDouble()||data["seconds"].toDouble()<=0)return QString("—");
                return number(key,3)+" / "+QString::number(100*data[coverage].toDouble()/data["seconds"].toDouble(),'f',1)+"%";
            };
            cells[9]=domain("cpu_wh","watts_s");
            cells<<domain("ram_wh","ram_w_s")<<domain("battery_wh","battery_s")<<domain("gpu_wh","gpu_s")<<domain("platform_wh","platform_s")
                 <<domain("cores_wh","cores_s")<<domain("igpu_wh","igpu_s");
            // Normalize to the measured CPU seconds in this row. Only compare matching sources.
            QString src=name.section("  /  ",0,0).section(" · ",-1);
            double reference=-1;
            if(!total && !name.startsWith("Work · ") && data["watts"].isDouble()){
                if(view->currentIndex()==1&&!data["task"].toString().isEmpty()){
                    for(QJsonValue other:records.history)if(other["profile"].toString()=="Work · "+src &&
                       other["task"]==data["task"] && other["watts"].isDouble()){
                        reference=other["watts"].toDouble();break;
                    }
                }
                if(reference>=0 && data["watts_s"].toDouble()>0)
                    cells[10]=QString::number((reference-data["watts"].toDouble())*data["watts_s"].toDouble()/3600,'f',3);
            }
            const QString tip=name+"\n"+detail+"\n"+number("seconds",2)+" s sampled   ·   "+
                number("thermal_s",1)+" s throttle coverage\nCPU power "+number("watts_s",1)+" s   ·   RAM usage "+
                number("ram_s",1)+" s\nRAM power "+number("ram_w_s",1)+" s   ·   RAM temperature "+
                number("dimm_s",1)+" s";
            for(int j=0;j<cells.size();j++){
                auto item=table->item(n,j);
                if(!item){item=new QTableWidgetItem;table->setItem(n,j,item);}
                item->setText(cells[j]);
                item->setTextAlignment(j?Qt::AlignCenter:Qt::AlignVCenter|Qt::AlignLeft);
                item->setToolTip(tip);
                item->setBackground(total?QBrush(subtle):QBrush());
                item->setForeground(total?QBrush(teal):QBrush());
                auto font=table->font();font.setBold(total);item->setFont(font);
            }
            n++;
        };
        if(view->currentIndex()==0){
            auto keys=aggregate.keys();
            if(keys.removeOne(lastKey))keys.prepend(lastKey);
            for(const auto& key:keys){
                const auto it=aggregate.constFind(key);
                const auto& g=it.value();
                row(g.profile,g.summary.data(),g.detail);
            }
            row("All profiles",allProfiles.data(),"Time-weighted across AC and battery. Gaps and transitions excluded.",true);
        }else for(auto item:records.history){
            auto data=item.toObject();
            auto name=data["profile"].toString();
            if(name.startsWith("System · "))name.replace(0,6,"Custom / External");
            row(name+"  /  "+data["task"].toString(),data,
                data["time"].toString()+"\n"+data["details"].toString());
        }
        table->setColumnHidden(7,!showRamPower);
        table->setColumnHidden(8,!showTemp);
        table->setRowCount(n);
    }
    void submit(){
        if(!pending||stopping)return;
        auto data=reviewed+QByteArray::number(requestedMinutes)+" "+QByteArray::fromStdString(pending->encode())+"\n";
        if(process.write(data)!=data.size())stop();
    }
    void replies(){
        while(process.canReadLine()){
            auto msg=process.readLine().trimmed().split(' ');
            if(msg[0]=="READY" && pending && !stopping)submit();
            else if(msg[0]=="ACTIVE"&&msg.size()==3&&pending&&msg[1].toInt()==pending->slot){
                if(!requestedMinutes)returnPlan.reset();
                else if(!deadline)returnPlan=active;
                active=pending;pending.reset();deadline=msg[2].toLongLong();
                note("CPU readback passed. Restore system returns to the pre-session settings.");
            }else if(msg[0]=="RETURN" && returnPlan){
                active=returnPlan;returnPlan.reset();deadline=0;
                note("Timer finished. Previous profile restored.");
            }else if(msg[0]=="RESTORED")confirmedExit=true;
            refresh();
        }
    }
    void ended(int rc){
        replies();
        auto error=QString::fromUtf8(process.readAllStandardError()).simplified();
        bool hadControl=active.has_value();
        active.reset();returnPlan.reset();pending.reset();entry.reset();deadline=0;stopping=false;
        if(!rc&&confirmedExit)note("Original CPU limits and energy preferences restored.");
        else{
            if(error.isEmpty())error=hadControl?"Session interrupted. Check the CPU limits in Diagnostics.":
                                          "Authorization canceled or CPU helper unavailable.";
            note(error,true);
            if(hadControl||rc==1)QMessageBox::warning(this,"CPU session",error);
        }
        refresh();
    }
    void stop(){
        if(!running()||stopping)return;
        cancelTrial("Trial stopped with CPU session.");
        stopping=true;
        process.closeWriteChannel();
        refresh();
    }
    void request(){
        if(!apply->isEnabled()||!issue().isEmpty())return;
        const auto p=records.plans[chosen];
        const int minutes=duration->currentData().toInt();
        const auto snapshot=live;
        const auto source=ac;
        const auto before=active;
        const auto& base=entry?*entry:*snapshot;
        const auto back=knownDefault(base,ac,marker)?title(automaticSlot(ac)):QString("the pre-session settings");
        const QString end=minutes?QString("Return after %1 min to %2.").arg(minutes).arg(
            (deadline?returnPlan:active)?title((deadline?returnPlan:active)->slot):back):
            "Keep this profile until you return to "+back+" or quit Desk.";
        QMessageBox dlg(QMessageBox::Question,"Review CPU limits","Apply "+title(chosen)+"?",
                        QMessageBox::Apply|QMessageBox::Cancel,this);
        dlg.setDefaultButton(QMessageBox::Cancel);
        dlg.setInformativeText(limits(p.cpu)+"\n"+prefText(commonHint(p.cpu))+
            "\n\n"+end+"\nClosing Desk ends the entire session. A change to AC power or external CPU settings also ends it."
            "\n\nOnly CPU frequency ceilings and energy preferences are requested. Fans and package power limits stay under their existing control.");
        QStringList details;
        for(int i=0;i<count;i++){
            const Policy a=(*live)[i],b=p.cpu[i];
            details<<QString("CPU %1    %2 → %3 MHz    %4 → %5").arg(i).arg(a.mhz).arg(b.mhz).arg(hints[a.epp],hints[b.epp]);
        }
        dlg.setDetailedText(details.join('\n'));
        if(dlg.exec()!=QMessageBox::Apply)return;
        if(!apply->isEnabled()||!fresh(5)||live!=snapshot||before!=active||source!=ac){
            note("The live policy changed. Review again.",true);return;
        }
#ifndef DESK_TEST
        reviewed=QByteArray::number(source)+" "+QByteArray::fromStdString(Plan{0,*snapshot}.encode())+"|";
        requestedMinutes=minutes;pending=p;
        if(running())submit();
        else{
            confirmedExit=false;entry=live;
            process.start("/usr/bin/pkexec",{"--disable-internal-agent",assets()+"aorus-power","--session"});
        }
        refresh();
#endif
    }
public:
    void showEvent(QShowEvent *event)override{QWidget::showEvent(event);draw();}
    bool timingTrial()const{return !trialName.isEmpty();}
    // A one-time review for a new instance. Always use the normal confirmation
    // dialog and KDE authorization. Do not trigger if the user moved elsewhere.
    void reviewComfort(){reviewComfortWhenReady=true;presentPlan(1);}
    QString measuredProfile(const Reading& s)const{
        return !lastKey.isEmpty()?currentName:s["power_profile"].toString("Unknown");
    }
    void observe(const Reading& s,bool missing){
        const double t=s["boot_s"].toDouble();
        stale=missing;
        if(missing||!(live=decodePolicies(s))){
            cancelTrial("Trial interrupted. CPU policy unavailable.");
            lastKey.clear();refresh();return;
        }
        if(t==lastTime&&!lastKey.isEmpty())return;
        const int oldSource=ac;
        ac=s["ac_online"].toInt(-1);
        marker=readDefaultSource();
        if(oldSource!=ac && (oldSource>=0||!explicitPreview) && !waiting()){
            explicitPreview=false;
            select(automaticSlot(ac));
        }
        const QString source=ac?"AC":"Battery";
        // The current reading was validated above. fresh() uses the previous
        // timestamp until the end of observe(), including at startup/resume.
        // A name match is display-only, never authorization to raise a limit.
        int slot=-1;
        if(active && *live==active->cpu)slot=active->slot;
        else if(knownDefault(*live,ac,marker))slot=automaticSlot(ac);
        else for(int i=0;i<profileCount;i++){
            if(*live==records.plans[i].cpu || *live==defaults(i).cpu){slot=i;break;}
        }
        matchingName=slot>=0?title(slot):QString();
        currentName=(slot>=0?matchingName:QString("Custom / External"))+" · "+source;
        auto signature=policyId(*live);
        const auto key=currentName+signature;
        currentDetail=limits(*live)+"   ·   "+prefText(commonHint(*live))+"   ·   "+signature.left(8);
        effective->setText(limits(*live)+"    ·    "+source+"    ·    KDE "+s["power_profile"].toString("—"));
        effective->setToolTip(currentDetail);
        const auto th=s["thermal"].toObject();
        sensors->setText(cooling::timeAt(s)+"   ·   "+cooling::val(th["package_c"]," °C")+"     "+cooling::val(th["rpm"]["fan1"],"")+
                         " / "+cooling::val(th["rpm"]["fan2"]," RPM"));
        sensors->setToolTip("Live CPU temperature and fans. Workload rows summarize complete intervals.");
        const double dt=t-lastTime;
        const bool contiguous=key==lastKey&&!s["gap"].toBool()&&dt>=0.05&&dt<=5.5;
        if(contiguous){
            auto& current=aggregate[key];current.profile=currentName;current.detail=currentDetail;
            current.summary.append(s,dt);
            allProfiles.append(s,dt);
        }
        if(!trialName.isEmpty()){
            if(!contiguous||key!=trialKey)cancelTrial("Trial discarded after a policy change or sampling gap.");
            else if(t>=trialStart){
                if(trialFirst>0)measured.append(s,dt);
                trialFirst=t;
            }
        }
        bool first=lastTime==0;
        lastTime=t;lastKey=key;
        if(first||oldSource!=ac)note(issue().isEmpty()?
            "Review the limits before applying a temporary override.":issue(),!issue().isEmpty());
        refresh();
        if(isVisible()&&!window()->isMinimized())draw();
        if(reviewComfortWhenReady){
            reviewComfortWhenReady=false;
            QTimer::singleShot(0,this,[this]{
                if(isVisible() && chosen==1 && !running() && !waiting() && !QApplication::activeModalWidget()
                   && duration->currentData().toInt()==0 && records.plans[1]==defaults(1))request();
            });
        }
    }
    void presentPlan(int i){if(i>=0&&i<profileCount&&!waiting()){explicitPreview=true;select(i);}}
    void addMenu(QMenu& menu,std::function<void()> open){
        auto sub=menu.addMenu("Power profiles");
        auto info=sub->addAction("System settings");info->setEnabled(false);sub->addSeparator();
        for(int j=0;j<profileCount;j++)sub->addAction(title(j)+"…",this,[this,j,open]{open();presentPlan(j);});
        sub->addSeparator();auto end=sub->addAction("Restore system",this,[this]{stop();});
        tray=[info,end](QString s,bool enabled){info->setText(s);end->setEnabled(enabled);};
        refresh();
    }
    explicit Page(){
        auto v=new QVBoxLayout(this);v->setContentsMargins(0,12,0,0);v->setSpacing(10);
        auto readings=box();auto hv=new QVBoxLayout(readings);
        hv->setContentsMargins(17,12,17,12);hv->setSpacing(4);v->addWidget(readings);
        auto top=new QHBoxLayout;hv->addLayout(top);
        status=label("System settings",13,teal,true);top->addWidget(status);top->addStretch();
        sensors=label("",11,textColor,true);top->addWidget(sensors);
        effective=label("",10,muted);hv->addWidget(effective);
        auto heading=new QHBoxLayout;v->addLayout(heading);
        heading->addWidget(label("CPU profiles",12,textColor,true));heading->addStretch();
        heading->addWidget(label(QString("Optional defaults    ·    AC %1    /    Battery %2").arg(title(mainsPreset),title(batteryPreset)),9,muted));
        auto choices=new QHBoxLayout;choices->setSpacing(10);v->addLayout(choices);
        for(int j=0;j<profileCount;j++){
            cards[j]=new Card(records.plans[j]);choices->addWidget(cards[j],1);
            connect(cards[j],&QPushButton::clicked,this,[this,j]{presentPlan(j);});
        }
        auto options=box();v->addWidget(options);
        auto body=new QVBoxLayout(options);body->setContentsMargins(15,10,15,10);body->setSpacing(7);
        auto row=new QHBoxLayout;body->addLayout(row);
        row->addWidget(label("Preview",10,teal,true));preview=label("",10,textColor,true);
        row->addWidget(preview);row->addStretch();edit=button("Edit limits…");row->addWidget(edit);
        auto actions=new QHBoxLayout;body->addLayout(actions);
        actions->addWidget(label("Duration",10,muted));duration=new QComboBox;
        duration->setAccessibleName("Profile duration");actions->addWidget(duration);
        actions->addStretch();restore=button("Restore system");actions->addWidget(restore);
        apply=button("Apply…",true);actions->addWidget(apply);
        message=label("",9,muted);message->setMinimumWidth(0);
        message->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);body->addWidget(message);
        auto head=new QHBoxLayout;v->addLayout(head);
        head->addWidget(label("Compare workloads",12,textColor,true));head->addStretch();
        view=new QComboBox;view->addItems({"This session","Saved trials"});view->setAccessibleName("Measurement period");
        head->addWidget(view);trial=button("Start trial…");head->addWidget(trial);
        table=new QTableWidget(0,17);table->verticalHeader()->hide();
        table->setHorizontalHeaderLabels({"Profile / task","Duration","CPU °C","Fan 1 / 2 RPM","Limit ms/min","CPU W","RAM GiB","RAM W","RAM °C","CPU Wh / %","Δ CPU Wh","RAM Wh / %","Battery Wh / %","RTX Wh / %","PSys Wh / %","Cores Wh / %","iGPU Wh / %"});
        table->horizontalHeaderItem(9)->setToolTip("Package energy from measured CPU intervals only");
        table->horizontalHeaderItem(10)->setToolTip("Estimated CPU Wh saved vs the latest Work trial on the same power source with the same task name, at equal measured time. Negative means higher use.");
        table->horizontalHeaderItem(11)->setToolTip("DRAM energy and sampled time coverage");
        table->horizontalHeaderItem(12)->setToolTip("Unplugged discharge only. Includes other domains.");
        table->horizontalHeaderItem(13)->setToolTip("Estimate over fresh active RTX samples only. This table never wakes the GPU.");
        table->horizontalHeaderItem(14)->setToolTip("Intel platform estimate only during intervals passing the plausibility checks.");
        table->horizontalHeaderItem(15)->setToolTip("CPU cores inside package. Overlaps CPU Wh.");
        table->horizontalHeaderItem(16)->setToolTip("Intel graphics domain inside package. Overlaps CPU Wh.");
        table->horizontalHeaderItem(2)->setToolTip("CPU package temperature, average / peak");
        table->horizontalHeaderItem(6)->setToolTip("System RAM used, time-weighted average / sampled peak (GiB)");
        table->horizontalHeaderItem(7)->setToolTip("Average measured DRAM draw when supported");
        table->horizontalHeaderItem(8)->setToolTip("Hottest memory module at each sample, average / peak");
        table->setColumnHidden(7,true);table->setColumnHidden(8,true);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->setShowGrid(false);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        auto header=table->horizontalHeader();
        header->setSectionResizeMode(QHeaderView::Stretch);
        header->setSectionResizeMode(0,QHeaderView::Interactive);
        table->setColumnWidth(0,std::max(210,table->fontMetrics().horizontalAdvance("Custom / External · Battery")+20));
        header->setMinimumSectionSize(table->fontMetrics().horizontalAdvance("120h 00m 00s")+15);
        table->setStyleSheet("QHeaderView::section{background:"+col(subtle)+";color:"+col(textColor)+";padding:6px 2px;border:0;}");
        table->setMinimumHeight(104);v->addWidget(table,1);
        auto foot=label("Wh / % shows energy and time coverage. Domains can overlap. Δ compares matching saved trials against Work.",9,muted);
        foot->setWordWrap(true);v->addWidget(foot);
        if(!records.historyIssue.isEmpty())foot->setText(records.historyIssue);
        connect(view,&QComboBox::currentIndexChanged,this,[this]{draw();});
        connect(trial,&QPushButton::clicked,this,[this]{saveTrial();});
        connect(restore,&QPushButton::clicked,this,[this]{stop();});
        connect(edit,&QPushButton::clicked,this,[this]{configure();});
        connect(apply,&QPushButton::clicked,this,[this]{request();});
        connect(&process,&QProcess::readyReadStandardOutput,this,[this]{replies();});
        connect(&process,&QProcess::finished,this,[this](int rc,QProcess::ExitStatus exit){ended(exit==QProcess::NormalExit?rc:3);});
        connect(&process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){
            if(e==QProcess::FailedToStart)ended(2);
        });
        connect(&tick,&QTimer::timeout,this,[this]{refresh();});tick.start(1000);
        select(chosen);
    }
    ~Page()override{
        tick.stop();process.disconnect(this);
        if(running()){process.closeWriteChannel();process.waitForFinished(4000);}
    }
#ifdef DESK_TEST
    friend struct PowerTests;
#endif
};
} // namespace powerplan
