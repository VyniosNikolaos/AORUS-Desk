// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Included after diagnostics.h. Computed on demand on a frozen copy of the active window.
namespace insights {
struct IncidentReport {
    struct Metric { QString key,title; double threshold=-1; bool minimum=false; };
    const QList<Metric> metrics{
        {"io","I/O full %",15},{"latency","Drive mean latency · ms",100},{"busy","Drive busy %"},
        {"lag","Desk delay · ms",250},{"kwin","KWin reply · ms"},{"plasma","Plasma reply · ms"},
        {"memory","Memory full %",2},{"ram","Available RAM · GiB",-1,true},{"faults","Major faults / s"},
        {"swap","Swap used · GiB"},{"peak_in","Swap in · MiB/s"},{"peak_out","Swap out · MiB/s"},
        {"cpu","CPU pressure %",25},{"load","CPU load %"},{"peak_temp","CPU temperature · °C"},
        {"throttle","Thermal limit · ms per sample",0.000001},{"power_limit","Power-limited samples %",0.000001},
        {"pl1","PL1 samples %"},{"pl2","PL2 / PL3 samples %"},{"peak_watts","CPU package · W"},
        {"cores_w","CPU cores · W"},{"igpu_w","Intel graphics · W"},{"platform_w","Screened PSys · W"},
        {"fan","Fan 1 · RPM"},{"fan2","Fan 2 · RPM"},{"charge","Battery %",-1,true},
        {"gpu_pct","RTX load %"},{"vram","RTX memory · MiB"},{"gpu_temp","RTX temperature · °C"},
        {"gpu_w","RTX power · W"},{"download","Download · MiB/s"},{"upload","Upload · MiB/s"},
        {"retrans_s","TCP retransmits / s"}};
    Obj values[3];
    QMap<QString,int> coverage;
    int count[3]{},gaps=0;
    QStringList signalsSeen;
    static QString fallback(QString key){
        if(key=="peak_temp")return "temp";
        if(key=="peak_watts")return "watts";
        if(key=="peak_in")return "swap_in";
        if(key=="peak_out")return "swap_out";
        return {};
    }
    IncidentReport(const Arr& rows,double trigger){
        for(V p:rows){
            if(!p["t"].isDouble())continue;
            double offset=p["t"].toDouble()-trigger;
            if(offset < -60||offset>30)continue;
            if(p["gap"].toBool()){++gaps;continue;}
            int zone=offset < -5?0:offset<=5?1:2;
            ++count[zone];
            for(const auto& m:metrics){
                auto v=p[m.key];
                if(!v.isDouble())v=p[fallback(m.key)];
                if(!v.isDouble())continue;
                ++coverage[m.key];
                auto old=values[zone].value(m.key);
                if(!old.isDouble()||(m.minimum?v.toDouble()<old.toDouble():v.toDouble()>old.toDouble()))
                    values[zone][m.key]=v;
            }
        }
        for(const auto& m:metrics)if(alert(m,1))signalsSeen<<m.title.section(" · ",0,0).remove(" %");
    }
    bool alert(const Metric& m,int zone)const{
        auto value=values[zone].value(m.key);
        if(!value.isDouble()||m.threshold<0)return false;
        return m.key=="lag"?value.toDouble()>m.threshold:value.toDouble()>=m.threshold;
    }
};
static void showIncident(QWidget *parent,const Arr& points,const Obj& trigger,QString title,const QStringList& evidence){
    const IncidentReport report(points,trigger["t"].toDouble());
    int total=report.count[0]+report.count[1]+report.count[2];
    QDialog dlg(parent);dlg.setWindowTitle("Incident analysis");dlg.resize(930,655);
    auto layout=new QVBoxLayout(&dlg);
    layout->setContentsMargins(18,16,18,14);layout->setSpacing(10);
    auto heading=label("",14,textColor,true);heading->setTextFormat(Qt::PlainText);
    heading->setText(title+"    ·    "+str(trigger["clock"]));layout->addWidget(heading);
    auto summary=label("",10,report.signalsSeen.isEmpty()?muted:warn,true);
    summary->setWordWrap(true);
    summary->setText(!report.count[1]?"No valid samples within five seconds of this event.":
        report.signalsSeen.isEmpty()?"No threshold crossing in the available readings near this event.":
        "Elevated near the event    ·    "+report.signalsSeen.join("    ·    "));
    layout->addWidget(summary);
    auto tabs=new QTabWidget;layout->addWidget(tabs,1);
    auto table=new QTableWidget(report.metrics.size(),5);
    table->setHorizontalHeaderLabels({"Measurement","Before","Within ±5 s","After","Coverage"});
    table->verticalHeader()->hide();table->setAlternatingRowColors(true);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Interactive);table->setColumnWidth(0,272);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    for(int i=0;i<report.metrics.size();i++){
        const auto& m=report.metrics.at(i);
        table->setItem(i,0,new QTableWidgetItem(m.title));
        for(int j=0;j<3;j++){
            auto cell=new QTableWidgetItem(f(report.values[j].value(m.key),2));
            cell->setTextAlignment(Qt::AlignCenter);
            if(report.alert(m,j))cell->setForeground(warn);
            table->setItem(i,j+1,cell);
        }
        auto cover=new QTableWidgetItem(QString("%1 / %2").arg(report.coverage.value(m.key)).arg(total));
        cover->setTextAlignment(Qt::AlignCenter);table->setItem(i,4,cover);
    }
    tabs->addTab(table,"Window comparison");
    auto text=new QPlainTextEdit;text->setReadOnly(true);text->setPlainText(evidence.join('\n'));
    tabs->addTab(text,"Trigger details");
    auto footer=label(QString("Valid samples    %1 before   ·   %2 near   ·   %3 after   ·   %4 gaps. "
        "Peaks over the available 60 s before and 30 s after, except minimum available RAM and battery charge. "
        "Coverage counts populated rows. A dash means unavailable. Concurrent changes alone cannot prove cause.")
        .arg(report.count[0]).arg(report.count[1]).arg(report.count[2]).arg(report.gaps),9,muted);
    footer->setWordWrap(true);layout->addWidget(footer);
    auto controls=new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(controls,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);layout->addWidget(controls);
    dlg.exec();
}
}
