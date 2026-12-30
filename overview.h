// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "history.h"

namespace cooling {
class MemoryBar final:public QWidget{
    double reserved=0,used=0;
    bool complete=false;
public:
    MemoryBar(){setFixedHeight(8);}
    void showMemory(const QJsonObject& m){
        double size=m["ram_installed_gib"].toDouble();
        complete=size>0 && m["ram_reserved_gib"].isDouble() && m["ram_used_gib"].isDouble() && m["ram_available_gib"].isDouble();
        if(complete){
            reserved=m["ram_reserved_gib"].toDouble()/size;
            used=m["ram_used_gib"].toDouble()/size;
        }
        update();
    }
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;clip.addRoundedRect(QRectF(rect()),4,4);p.setClipPath(clip);
        p.fillRect(rect(),complete?teal:lineColor);
        if(complete){
            p.fillRect(0,0,qRound((reserved+used)*width()),height(),blue);
            p.fillRect(0,0,qRound(reserved*width()),height(),muted);
        }
    }
};

// A single consumer of the same accepted frame as Cooling and Power.
// Holding the view never blocks the sampler or the recording pipeline.
class Overview final:public QWidget{
#ifdef DESK_TEST
    friend struct OverviewTests;
    friend struct CoolingTests;
#endif
    Reading latest;
    bool stale=true,held=false;
    QLabel *stamp=label("Reading sensors…",11,teal,true),*timing=label("",9,muted);
    QPushButton *hold=button("Hold snapshot");
    MemoryBar *bar=new MemoryBar;
    QLabel *usable=label("",10,muted,true),*swap=label("",9,muted),*pressure=label("",9,muted);
    QLabel *installed,*reserved,*used,*available;
    QLabel *load,*package,*core,*clocks,*draw,*limited;
    QLabel *one,*two,*dimm1,*dimm2,*storage,*gpu;
    QLabel *source,*battery,*charge,*design,*electrical,*flow;
    QLabel *io=label("",9,muted);
    QTableWidget *disks=new QTableWidget(0,5);

    static QVBoxLayout* section(QHBoxLayout *parent,QString name){
        auto card=box();auto v=new QVBoxLayout(card);parent->addWidget(card,1);
        v->setContentsMargins(15,12,15,12);v->setSpacing(6);
        v->addWidget(label(name,12,textColor,true));v->addSpacing(1);return v;
    }
    static QLabel* row(QVBoxLayout *v,QString key){
        auto h=new QHBoxLayout;v->addLayout(h);h->addWidget(label(key,10,muted));h->addStretch();
        auto out=label("—",10,textColor,true);h->addWidget(out);return out;
    }
    static QString peak(const QJsonObject& mhz,int first,int end){
        double maximum=0;
        for(int i=first;i<end;i++)maximum=std::max(maximum,mhz.value(QString::number(i)).toDouble());
        return maximum>0?val(maximum,"",2,1000):"—";
    }
    void showDisks(const Reading& s){
        io->setText("I/O stalls over 10 s     Some "+val(s["io_some_avg10_pct"],"%",2)+"     All "+val(s["io_full_avg10_pct"],"%",2));
        const auto drives=s["disks"].toObject();
        // A first reading or a gap still has device names and temperatures.
        // Only the rates require a previous, contiguous sample.
        QStringList names;
        for(const auto& name:s["disk_names"].toArray())names<<name.toString();
        if(names.isEmpty())names=drives.keys();
        disks->setRowCount(names.size());
        int r=0;
        for(const auto& key:names){
            auto d=drives[key];
            static const QRegularExpression nvme("^(nvme[0-9]+)n[0-9]+$");
            auto controller=nvme.match(key).captured(1);
            auto temp=s["thermal"]["other_c"]["nvme/"+controller];
            const auto hdd=s["archive_hdd"][key];
            const QString name=hdd.isObject()?hdd["label"].toString()+"  ·  "+key:key;
            QStringList fields{name,val(d["read_mib_s"]," MiB/s",2),val(d["write_mib_s"]," MiB/s",2),
                               val(d["busy_pct"],"%",1),hdd.isObject()?archiveTemp(hdd):val(temp," °C",1)};
            for(int c=0;c<fields.size();c++){
                auto item=disks->item(r,c);
                if(!item){item=new QTableWidgetItem;disks->setItem(r,c,item);}
                item->setText(fields[c]);
                item->setToolTip(c==4 && hdd.isObject()?
                    "WD SMART check every "+archiveRate(hdd)+" during activity. Last check "+val(hdd["age_s"]," s")+" before this sample.\nIdle drives are skipped.":fields[c]);
                item->setForeground(c==3 && d["busy_pct"].toDouble()>=90?warn:textColor);
            }
            ++r;
        }
    }
    void render(const Reading& s){
        if(s.isEmpty())return;
        hold->setEnabled(true);
        stamp->setText((held?"Held   ·   ":stale?"Stale   ·   ":"Live   ·   ")+timeAt(s));
        stamp->setStyleSheet("color:"+col(held||stale?warn:teal));
        stamp->setToolTip(s["sample_time"].toString());
        QStringList notes;
        notes<<(s["interval_s"].isDouble()?val(s["interval_s"]," s interval",2):
                s["gap"].toBool()?"Sample gap":"First sample");
        auto ages=s["source_age_s"].toObject();
        if(ages["energy"].isDouble())notes<<"CPU power "+val(ages["energy"]," s old",2);
        if(ages["ram_temperature"].isDouble())notes<<"DDR5 "+val(ages["ram_temperature"]," s old",2);
        timing->setText(notes.join("     ·     "));

        const auto m=memoryFigures(s);
        installed->setText(gib(m["ram_installed_gib"]));reserved->setText(gib(m["ram_reserved_gib"]));
        used->setText(gib(m["ram_used_gib"]));available->setText(gib(m["ram_available_gib"]));
        usable->setText(gib(m["ram_total_gib"])+" usable by Linux");
        bar->showMemory(m);
        swap->setText("Swap    "+gib(m["swap_used_gib"])+" used    ·    "+gib(m["swap_available_gib"])+" free    ·    "+gib(m["swap_total_gib"])+" total");
        pressure->setText("Memory stalls over 10 s     Some "+val(m["some_avg10_pct"],"%",2)+"     All "+val(m["full_avg10_pct"],"%",2));

        const auto th=s["thermal"].toObject(),mhz=s["frequency"]["mhz"].toObject();
        load->setText(val(s["load_pct"],"%",1));
        package->setText(val(th["package_c"]," °C"));core->setText(val(th["hottest_core"]["c"]," °C"));
        clocks->setText(peak(mhz,0,16)+" / "+peak(mhz,16,32)+" GHz");
        draw->setText(val(s["package_w"]," W",1));
        limited->setText(val(s["throttle_ms"]," ms"));
        one->setText(val(th["rpm"]["fan1"]," RPM"));two->setText(val(th["rpm"]["fan2"]," RPM"));
        dimm1->setText(val(th["other_c"]["spd5118/1-0050"]," °C",1));
        dimm2->setText(val(th["other_c"]["spd5118/1-0052"]," °C",1));
        storage->setText(val(th["nvme_max_c"]," °C",1));gpu->setText(gpuState(s));

        auto b=s["battery"].toObject();
        source->setText(s["ac_online"].isDouble()?(s["ac_online"].toInt()?"AC":"Battery"):"—");
        battery->setText(val(b["percent"],"%")+" · "+word(b["status"]));
        charge->setText(val(b["now_uah"],"",0,1000)+" / "+val(b["full_uah"]," mAh",0,1000));
        design->setText(val(b["design_uah"]," mAh",0,1000));
        electrical->setText(val(b["voltage_v"]," V",2)+" / "+val(b["current_a"]," A",2));
        flow->setText(val(b["flow_w"]," W",2));
        showDisks(s);
    }
public:
    void observe(const Reading& s,bool missing){
        latest=s;stale=missing;
        if(!held)render(latest);
    }
    void inspect(const Reading& s){
        held=true;hold->setText("Resume live");render(s);
    }
    Overview(){
        auto v=new QVBoxLayout(this);v->setContentsMargins(0,12,0,0);v->setSpacing(11);
        auto head=new QHBoxLayout;v->addLayout(head);
        head->addWidget(stamp);head->addSpacing(14);head->addWidget(timing);head->addStretch();head->addWidget(hold);
        timing->setToolTip("Load, thermal limiting and disk rates use the displayed interval. Meter ages are relative to the sample time.");
        hold->setEnabled(false);hold->setToolTip("Freeze Overview only. Cooling, recordings and workload statistics continue.");
        connect(hold,&QPushButton::clicked,this,[this]{
            if(!held){inspect(latest);return;}
            held=false;hold->setText("Hold snapshot");render(latest);
        });
        auto memory=panel(v);auto title=new QHBoxLayout;memory->addLayout(title);
        title->addWidget(label("Memory",12,textColor,true));title->addStretch();title->addWidget(usable);
        auto totals=new QHBoxLayout;memory->addLayout(totals);
        auto figure=[&](QString name,QColor color,QString hint){
            auto cell=new QVBoxLayout;cell->setSpacing(1);totals->addLayout(cell,1);
            auto l=label(name,10,muted);auto n=label("—",16,color,true);
            l->setToolTip(hint);n->setToolTip(hint);cell->addWidget(l);cell->addWidget(n);return n;
        };
        installed=figure("Installed",textColor,"Physical modules reported by firmware");
        reserved=figure("Reserved",muted,"Installed RAM outside the Linux usable total");
        used=figure("Used",blue,"Usable RAM minus available RAM");
        available=figure("Available",teal,"Linux estimate including reclaimable cache");
        memory->addWidget(bar);
        auto extra=new QHBoxLayout;memory->addLayout(extra);extra->addWidget(swap);extra->addStretch();extra->addWidget(pressure);
        auto columns=new QHBoxLayout;columns->setSpacing(11);v->addLayout(columns,1);
        auto cpu=section(columns,"CPU");
        load=row(cpu,"Load");clocks=row(cpu,"P / E peak");draw=row(cpu,"Package power");
        package=row(cpu,"Package");core=row(cpu,"Hottest core");limited=row(cpu,"Thermal limiting");
        clocks->setToolTip("Highest observed clock per group in this sample. P threads 0–15 and E cores 16–31.");
        auto fans=section(columns,"Cooling & graphics");
        one=row(fans,"Fan 1");two=row(fans,"Fan 2");dimm1=row(fans,"DDR5 1");dimm2=row(fans,"DDR5 2");
        storage=row(fans,"Hottest NVMe");gpu=row(fans,"NVIDIA GPU");
        gpu->setToolTip("PCI runtime state of the graphics card");
        auto power=section(columns,"Battery");
        source=row(power,"Source");battery=row(power,"Level");charge=row(power,"Now / full");
        design=row(power,"Design capacity");electrical=row(power,"Voltage / current");flow=row(power,"Battery flow");
        flow->setToolTip("Magnitude of battery current × voltage. The AC adapter can power the laptop independently.");
        auto disk=panel(v,1);auto top=new QHBoxLayout;disk->addLayout(top);
        top->addWidget(label("Disk activity",12,textColor,true));top->addStretch();top->addWidget(io);
        for(auto l:{pressure,io})l->setToolTip("Linux pressure averages over 10 seconds. Some means at least one task was stalled. All means all non-idle tasks were stalled.");
        disks->setHorizontalHeaderLabels({"Device","Read","Write","Busy","Temperature"});
        disks->verticalHeader()->hide();disks->verticalHeader()->setMinimumSectionSize(18);
        disks->verticalHeader()->setDefaultSectionSize(std::max(21,disks->fontMetrics().height()+4));
        disks->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        disks->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft|Qt::AlignVCenter);
        disks->setEditTriggers(QAbstractItemView::NoEditTriggers);disks->setSelectionMode(QAbstractItemView::NoSelection);
        disks->setFrameShape(QFrame::NoFrame);disks->setShowGrid(false);disks->setWordWrap(false);
        disks->setStyleSheet("QTableWidget {background:"+col(boxColor)+"; font-size:10pt;} QHeaderView::section{background:"+col(subtle)+";color:"+col(muted)+";padding:3px;border:0;font-size:9pt;}");
        disks->setMinimumHeight(4*disks->verticalHeader()->defaultSectionSize()+disks->horizontalHeader()->sizeHint().height());
        disk->addWidget(disks,1);
    }
};
}
