// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "curve_data.h"

namespace curves {
static QString difference(double delta,int digits=0){
    return (delta>0?"+":"")+QString::number(delta,'f',digits);
}

class ReplayDialog final:public QDialog{
    const Table original,draft;
    const QList<QJsonObject> recent;
    QLabel *summary,*source,*footer,*motion,*share;
    QPushButton* exportReplay;
    std::array<QProgressBar*,Replay::bins> bars{};
    std::array<std::array<QLabel*,4>,Replay::bins> values{};
    QTimer tick;
    QFile file;
    Replay result;
    qint64 end=0;
    QString current;
    void showResult(){
        const auto& r=result;
        bool ok=r.duration>0;
        exportReplay->setEnabled(ok&&!tick.isActive());
        source->setText(fontMetrics().elidedText(current,Qt::ElideMiddle,550));
        source->setToolTip(current);
        summary->setText(ok?QString("%1 s observed    ·    %2 °C peak    ·    Mean raw duty   %3  →  %4   (%5)")
            .arg(r.duration,0,'f',1).arg(r.peak,0,'f',0)
            .arg(r.totalOld/r.duration,0,'f',1).arg(r.totalNew/r.duration,0,'f',1)
            .arg(difference((r.totalNew-r.totalOld)/r.duration,1))
            :"Choose a recording with consecutive CPU temperature readings.");
        footer->setText(QString("%1 valid samples   ·   %2 gaps skipped   ·   Weighted by time in each band").arg(r.count).arg(r.gaps));
        share->setText(ok?QString("Draft higher   %1 s      Lower   %2 s      At draft maximum   %3 s")
            .arg(r.more,0,'f',1).arg(r.less,0,'f',1).arg(r.atPeak,0,'f',1):"");
        motion->setText(ok?QString("Total raw movement   %1 → %2      Direction reversals   %3 → %4")
            .arg(r.travelOld,0,'f',1).arg(r.travelNew,0,'f',1).arg(r.turnsOld).arg(r.turnsNew):"");
        for(int i=0;i<Replay::bins;i++){
            auto s=r.seconds[i];
            bars[i]->setValue(ok?qRound(s/r.duration*1000):0);
            for(auto l:values[i])l->setText("—");
            if(s<=0)continue;
            values[i][0]->setText(QString::number(s,'f',1)+" s");
            values[i][1]->setText(QString::number(r.baseline[i]/s,'f',1));
            values[i][2]->setText(QString::number(r.draft[i]/s,'f',1));
            values[i][3]->setText(difference((r.draft[i]-r.baseline[i])/s,1));
        }
    }
    void stop(){tick.stop();file.close();}
    void batch(){
        for(int n=0;n<128 && file.pos()<end;n++){
            auto bytes=file.readLine(std::min<qint64>(262145,end-file.pos()+1));
            if(bytes.isEmpty() || bytes.size()>=262144){
                stop();result={};showResult();summary->setText("Unable to read this recording. Use a Desk JSON Lines file.");return;
            }
            result.append(QJsonDocument::fromJson(bytes).object(),original,draft);
        }
        if(file.pos()>=end){stop();showResult();}
        else source->setText(QString("Reading recording…   %1%").arg(int(100.0*file.pos()/end)));
    }
public:
    void load(const QString &path){
        stop();file.setFileName(path);
        if(!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)){
            result={};current.clear();showResult();
            source->setText("Cannot open this file. Select a saved Desk recording.");return;
        }
        current=QFileInfo(path).fileName();source->setToolTip(path);
        end=file.size();result={};showResult();summary->setText("Comparing curves…");tick.start(1);
    }
    void useHistory(){
        stop();result={};current="Recent Cooling history   ·   Up to 15 minutes";
        for(const auto& row:recent)result.append(row,original,draft);
        showResult();
    }
    ReplayDialog(QWidget *parent,const Document& doc,const QList<QJsonObject>& samples)
        :QDialog(parent),original(doc.original),draft(doc.draft),recent(samples){
        setWindowTitle("Replay a workload");resize(700,545);
        auto v=new QVBoxLayout(this);v->setContentsMargins(21,19,21,17);v->setSpacing(12);
        auto h=new QHBoxLayout;v->addLayout(h);
        h->addWidget(label("Curve replay",15,textColor,true));h->addStretch();
        auto history=button("Recent"),demo=button("5 min"),longer=button("10 min"),open=button("Open recording…",true);
        for(auto b:{history,demo,longer,open})h->addWidget(b);
        history->setEnabled(recent.size()>=2);
        auto path=assets()+"Examples/Short/Short example.jsonl";demo->setVisible(QFileInfo::exists(path));
        auto trial=assets()+"Examples/Long/Extended example.jsonl";longer->setVisible(QFileInfo::exists(trial));
        demo->setToolTip("Replay a synthetic five-minute workload.");
        longer->setToolTip("Replay a synthetic ten-minute workload.");
        source=label("",9,muted);v->addWidget(source);
        summary=label("",10,teal,true);v->addWidget(summary);
        auto f=box();auto grid=new QGridLayout(f);grid->setContentsMargins(17,12,17,12);grid->setHorizontalSpacing(19);
        v->addWidget(f,1);grid->setColumnStretch(1,1);
        QStringList heads={"CPU °C","Time share","Time","Original","Draft","Δ raw"};
        for(int j=0;j<heads.size();j++)grid->addWidget(label(heads.at(j),9,muted,true),0,j,j>=2?Qt::AlignRight:Qt::AlignLeft);
        for(int i=0;i<Replay::bins;i++){
            grid->addWidget(label(i==9?"90+":QString("%1 – %2").arg(i*10).arg(i*10+9),10,textColor),i+1,0);
            auto bar=bars[i]=new QProgressBar;bar->setTextVisible(false);bar->setRange(0,1000);bar->setFixedHeight(10);
            bar->setStyleSheet("QProgressBar{border:0;background:"+col(subtle)+";border-radius:4px;}"
                               "QProgressBar::chunk{background:"+col(teal)+";border-radius:4px;}");
            grid->addWidget(bar,i+1,1);
            for(int j=0;j<4;j++){
                auto l=values[i][j]=label("—",10,j==1?blue:j==2?teal:textColor,j==2);
                l->setMinimumWidth(54);l->setAlignment(Qt::AlignRight|Qt::AlignVCenter);grid->addWidget(l,i+1,j+2);
            }
        }
        share=label("",10,textColor,true);motion=label("",10,textColor);
        v->addWidget(share);v->addWidget(motion);
        footer=label("",9,muted);v->addWidget(footer);
        auto note=label("Linear preview using CPU package temperature only. Firmware may use other sensors and delays. "
                        "Actual RPM, noise and cooling cannot be predicted from this comparison.",9,muted);
        note->setWordWrap(true);v->addWidget(note);
        auto row=new QHBoxLayout;v->addLayout(row);
        exportReplay=button("Export comparison…");row->addWidget(exportReplay);row->addStretch();
        auto close=button("Close");row->addWidget(close);
        connect(exportReplay,&QPushButton::clicked,this,[this]{
            auto path=QFileDialog::getSaveFileName(this,"Export replay",home()+"Replay-"+
                QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss")+".json","Replay (*.json)",nullptr,QFileDialog::DontConfirmOverwrite);
            if(path.isEmpty())return;
            if(!path.endsWith(".json",Qt::CaseInsensitive))path+=".json";
            auto issue=writeNew(path,seal({{"schema","aorus-desk.replay.v1"},{"source",current},
                {"comparison",result.comparison(original,draft)}}),false);
            if(!issue.isEmpty())QMessageBox::warning(this,"Export replay",issue);
        });
        connect(&tick,&QTimer::timeout,this,[this]{batch();});
        connect(close,&QPushButton::clicked,this,&QDialog::accept);
        connect(history,&QPushButton::clicked,this,[this]{useHistory();});
        connect(demo,&QPushButton::clicked,this,[this,path]{load(path);});
        connect(longer,&QPushButton::clicked,this,[this,trial]{load(trial);});
        connect(open,&QPushButton::clicked,this,[this]{
            auto filename=QFileDialog::getOpenFileName(this,"Replay a Desk recording",
                QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),"Desk recordings (*.jsonl)");
            if(!filename.isEmpty())load(filename);
        });
        if(recent.size()<2 && QFileInfo::exists(path))load(path);else useHistory();
    }
#ifdef DESK_TEST
    friend struct CurveTests;
#endif
};
} // namespace curves
