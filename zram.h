// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "history.h"

namespace cooling {
class ZramPage final:public QWidget{
#ifdef DESK_TEST
    friend struct ZramTests;
#endif
    Reading latest;
    bool held=false,stale=true;
    double rankedAt=-1,renderedAt=-1;
    QJsonObject ranking;
    QLabel *stamp=label("Waiting for a sample",11,muted,true),*mode=label("",10,muted,true);
    QLabel *system=label("",10,muted),*detail=label("",9,muted);
    QLabel *logical,*allocated,*ratio,*saved,*in,*out,*some,*full;
    QLabel *rankStatus=label("",9,muted),*empty=label("",10,muted);
    QPushButton *hold=button("Hold snapshot");
    QTableWidget *table=new QTableWidget(0,8);

    static QLabel* addMetric(QHBoxLayout *layout,QString heading,QString hint,QColor color){
        auto col=new QVBoxLayout;col->setSpacing(2);layout->addLayout(col,1);
        auto key=label(heading,10,muted);auto value=label("—",15,color,true);
        key->setToolTip(hint);value->setToolTip(hint);col->addWidget(key);col->addWidget(value);
        return value;
    }
    static QString rate(const QJsonValue& value){
        if(!value.isDouble())return "—";
        double mib=value.toDouble();
        if(mib==0)return "0 KiB/s";
        if(mib<1./1024)return val(mib*1048576," B/s",1);
        if(mib<1)return val(mib*1024," KiB/s",1);
        return val(mib," MiB/s",2);
    }
    void renderGroups(){
        double age=latest["boot_s"].toDouble()-rankedAt;
        bool current=rankedAt>=0 && age>=0 && age<=groupSeconds()+7;
        auto rows=current?ranking["rows"].toArray():QJsonArray{};
        QString source=ranking["source"].toString();
        QString scope=source=="cgroup"?"Application groups":source=="process"?"Process estimates":"Unavailable";
        if(ranking["partial"].toBool())scope+=" (partial)";
        rankStatus->setText(current?scope+"   ·   "+QString::number(age,'f',1)+" s old":"Waiting for a live sample");
        if(rows.isEmpty()){
            table->hide();table->setRowCount(0);renderedAt=-1;
            empty->setText(!current?"Collecting swap usage…":source=="unavailable"?
                "Per-app accounting is unavailable.":"No visible applications are using swap.");
            empty->show();return;
        }
        empty->hide();table->show();
        if(renderedAt==rankedAt)return;
        renderedAt=rankedAt;
        const double total=ranking["total_gib"].toDouble()*1073741824.;
        table->setRowCount(rows.size());
        for(int i=0;i<rows.size();++i){
            auto item=rows.at(i).toObject();
            const auto name=item["name"].toString();
            const double mib=item["bytes"].toDouble()/1048576.;
            const auto amount=mib>=1024?val(mib/1024," GiB",2):mib>=1?
                val(mib," MiB",1):val(mib*1024," KiB",0);
            auto text=new QTableWidgetItem(name);table->setItem(i,0,text);
            auto number=new QTableWidgetItem(amount);
            number->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);table->setItem(i,1,number);
            auto change=new QTableWidgetItem(val(item["change"],"",3));
            change->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);table->setItem(i,3,change);
            int col=4;
            for(const auto& key:QStringList{"in_rate","out_rate","in_total","out_total"}){
                auto cell=new QTableWidgetItem(val(item[key],"",3));
                cell->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
                table->setItem(i,col++,cell);
            }
            auto bar=new QProgressBar;bar->setRange(0,1000);
            const double share=total>0?item["bytes"].toDouble()/total:0;
            bar->setValue(qBound(0,qRound(share*1000),1000));
            bar->setTextVisible(false);bar->setFixedHeight(10);
            auto cell=new QWidget;auto layout=new QHBoxLayout(cell);
            layout->setContentsMargins(10,0,10,0);
            auto percent=label(total>0?QString::number(share*100,'f',1)+"%":"—",9,textColor);
            percent->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
            percent->setFixedWidth(percent->fontMetrics().horizontalAdvance("100.0%")+4);
            layout->addWidget(bar,1);layout->addWidget(percent);
            bar->setAccessibleName(name+" share of total swap");
            table->setCellWidget(i,2,cell);
        }
    }
    void render(){
        if(latest.isEmpty())return;
        const auto z=latest["zram"].toObject(),m=memoryFigures(latest);
        stamp->setText((held?"Held   ·   ":stale?"Stale   ·   ":"Live   ·   ")+timeAt(latest));
        stamp->setStyleSheet("color:"+col(held?muted:stale?warn:teal));
        const int n=z["devices"].toInt(-1);
        const bool other=z["other_swap"].toBool();
        QStringList algorithms;
        for(auto v:z["algorithms"].toArray())algorithms<<v.toString();
        QString status=n<0?"Swap devices unavailable":n==0?(other?"Non-ZRAM swap":"Swap disabled"):
            z["backing"]=="enabled"?"ZRAM writeback configured":
            z["backing"]!="none"?"ZRAM backing unknown":other?"ZRAM":"ZRAM only   ·   RAM-backed";
        if(n>0&&other)status+="   ·   Other swap active";
        if(!algorithms.isEmpty())status+="   ·   "+algorithms.join(" + ");
        mode->setText(status);
        system->setText("All swap    "+gib(m["swap_used_gib"])+" used of "+gib(m["swap_total_gib"]));
        logical->setText(gib(z["used_gib"]));allocated->setText(gib(z["ram_gib"]));
        ratio->setText(val(z["ratio"],"×",2));saved->setText(gib(z["saved_gib"]));
        detail->setText(n<=0?"Activity, pressure and application usage cover the whole system.":
            !z["original_gib"].isDouble()?"Device statistics unavailable. No partial totals are shown.":
            gib(z["original_gib"])+" of data → "+gib(z["compressed_gib"])+" compressed    ·    "+
            (z["backing"]=="none"?"Overhead "+gib(z["overhead_gib"])+"    ·    Slot gap "+gib(z["gap_gib"]):"Savings require confirmed RAM-only backing."));
        in->setText(rate(latest["swap_in_mib_s"]));out->setText(rate(latest["swap_out_mib_s"]));
        some->setText(val(m["some_avg10_pct"],"%",2));full->setText(val(m["full_avg10_pct"],"%",2));
        renderGroups();
    }
    void showEvent(QShowEvent *event)override{QWidget::showEvent(event);if(!held)render();}
public:
    std::function<int()> groupSeconds=[](){return 5;};
    bool wantsGroups()const{
        return isVisible()&&!window()->isMinimized()&&!held&&(rankedAt<0||bootSeconds()-rankedAt>=groupSeconds()-.05);
    }
    void markStale(){stale=true;if(isVisible()&&!held)render();}
    void observe(const Reading& s,const QJsonValue& groups){
        latest=s;stale=false;hold->setEnabled(true);
        if(s["gap"].toBool()){ranking={};rankedAt=-1;}
        if(groups.isObject()){
            const auto dt=s["boot_s"].toDouble()-rankedAt;
            QHash<QString,double> previous;
            if(rankedAt>=0&&dt>0&&dt<=groupSeconds()+6&&groups["source"]==ranking.value("source"))
                for(QJsonValue row:ranking.value("rows").toArray())previous[row["name"].toString()]=row["bytes"].toDouble();
            ranking=groups.toObject();rankedAt=s["boot_s"].toDouble();
            auto rows=ranking.value("rows").toArray();
            for(int i=0;i<rows.size();i++){
                auto row=rows.at(i).toObject();auto name=row.value("name").toString();
                if(previous.contains(name))row["change"]=(row.value("bytes").toDouble()-previous.value(name))/1048576./dt;
                rows[i]=row;
            }
            ranking["rows"]=rows;
            ranking["total_gib"]=s["memory"]["swap_used_gib"];
        }
        if(isVisible()&&!held)render();
    }
    ZramPage(){
        auto v=new QVBoxLayout(this);v->setContentsMargins(0,12,0,0);v->setSpacing(11);
        auto head=new QHBoxLayout;v->addLayout(head);head->addWidget(stamp);head->addSpacing(14);
        head->addWidget(mode);head->addStretch();head->addWidget(hold);hold->setEnabled(false);
        connect(hold,&QPushButton::clicked,this,[this]{
            held=!held;hold->setText(held?"Resume live":"Hold snapshot");
            render();
        });
        auto card=panel(v);auto header=new QHBoxLayout;card->addLayout(header);
        header->addWidget(label("ZRAM",12,textColor,true));
        system->setAlignment(Qt::AlignRight|Qt::AlignVCenter);header->addWidget(system,1);
        auto stats=new QHBoxLayout;card->addLayout(stats);
        logical=addMetric(stats,"Logical swap used","Swap slots in use on active ZRAM devices. Linux can account for zero pages without storing their payload. Other slots can be in transition.",textColor);
        allocated=addMetric(stats,"RAM occupied","Actual memory allocated to ZRAM, including allocator overhead.",blue);
        ratio=addMetric(stats,"Compression","Uncompressed bytes divided by compressed payload bytes.",textColor);
        saved=addMetric(stats,"RAM saved","Uncompressed data minus RAM occupied. A negative value means overhead exceeds savings.",teal);
        detail->setToolTip("Stored data = RAM occupied + RAM saved. The slot gap is allocated swap minus stored data. See Resources → Memory for details.");
        detail->setWordWrap(true);card->addWidget(detail);
        auto traffic=panel(v);auto rates=new QHBoxLayout;traffic->addLayout(rates);
        in=addMetric(rates,"Swap in","Across all swap devices, over the latest continuous interval.",textColor);
        out=addMetric(rates,"Swap out","Across all swap devices. ZRAM traffic alone does not mean disk writes.",textColor);
        some=addMetric(rates,"Pressure · some (10 s)","Memory pressure. At least one task was waiting for memory.",textColor);
        full=addMetric(rates,"Pressure · full (10 s)","Memory pressure. All non-idle tasks were waiting for memory at the same time.",textColor);
        auto consumers=panel(v,1);auto row=new QHBoxLayout;consumers->addLayout(row);
        row->addWidget(label("Swap by application",12,textColor,true));row->addStretch();row->addWidget(rankStatus);
        table->setHorizontalHeaderLabels({"Application","Occupied","Share","Net Δ","In/s","Out/s","In total","Out total"});
        table->verticalHeader()->hide();table->verticalHeader()->setDefaultSectionSize(qMax(26,table->fontMetrics().height()+8));
        table->setShowGrid(false);table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionMode(QAbstractItemView::NoSelection);table->setFocusPolicy(Qt::NoFocus);
        table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
        table->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Fixed);table->setColumnWidth(1,117);
        table->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Fixed);table->setColumnWidth(2,132);
        table->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Fixed);table->setColumnWidth(3,90);
        table->horizontalHeader()->setMinimumSectionSize(82);
        for(int i=4;i<8;i++){
            table->setColumnWidth(i,i<6?91:106);
            table->horizontalHeaderItem(i)->setToolTip(i<6?"Logical swap traffic, MiB/s":"Observed logical MiB for active groups this session. Gaps are omitted.");
        }
        table->horizontalHeaderItem(3)->setToolTip("Change in swap occupied by a named group present in both rankings. This can include allocations and releases.");
        table->setStyleSheet("QProgressBar {border:none;background:"+col(subtle)+";border-radius:4px;} QProgressBar::chunk {background:"+col(teal)+";border-radius:4px;}");
        consumers->addWidget(table,1);empty->setAlignment(Qt::AlignCenter);consumers->addWidget(empty,1);
        empty->hide();
        auto hint=label("Net Δ, In/s and Out/s in MiB/s   ·   Totals in MiB over observed intervals   ·   Names stay out of recordings.",9,muted);
        hint->setToolTip("Logical swap is charged to application groups, including services. Process estimates omit shared memory.");
        consumers->addWidget(hint);
    }
};
} // namespace cooling
