// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "power_stats.h"

namespace powerplan {
class Card final:public QPushButton {
    Plan plan;
public:
    explicit Card(const Plan& p):plan(p){
        setCheckable(true);setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        setFixedHeight(104);setMinimumWidth(140);
        refresh(p);
    }
    void refresh(const Plan& p){
        plan=p;
        auto desc=title(p.slot)+"   ·   "+limits(p.cpu)+"   ·   "+prefText(commonHint(p.cpu));
        setAccessibleName(desc);setToolTip(desc);update();
    }
    QSize sizeHint()const override{return {188,104};}
    void paintEvent(QPaintEvent*)override{
        const bool selected=isChecked();
        QPainter q(this);q.setRenderHint(QPainter::Antialiasing);
        QRectF card=QRectF(rect()).adjusted(1.5,1.5,-1.5,-1.5);
        q.setBrush(selected||underMouse()?subtle:boxColor);
        q.setPen(QPen(hasFocus()?blue:selected?teal:lineColor,selected||hasFocus()?2:1));
        q.drawRoundedRect(card,12,12);
        auto draw=[&](QString text,int top,int size,bool bold,QColor color){
            auto f=font();f.setPointSize(size);f.setWeight(bold?QFont::DemiBold:QFont::Normal);
            q.setFont(f);q.setPen(color);
            auto caption=q.fontMetrics().elidedText(text,Qt::ElideRight,width()-30);
            q.drawText(QRect(15,top,width()-30,24),Qt::AlignVCenter|Qt::AlignLeft,caption);
        };
        draw(title(plan.slot),9,12,true,selected?teal:textColor);
        if(selected){
            q.setPen(Qt::NoPen);q.setBrush(teal);q.drawEllipse(QPoint(width()-21,21),5,5);
        }
        draw(range(plan.cpu,0)+" GHz",36,14,true,textColor);
        draw(QStringList{"Base clocks","Everyday use","Sustained work","Timed burst","Timed peak"}[plan.slot],65,9,false,muted);
        q.setPen(Qt::NoPen);q.setBrush(lineColor);
        q.drawRoundedRect(QRectF(15,93,width()-30,3),1.5,1.5);
        int mhz=0;for(int i=0;i<16;i++)if(!protectedCpu(i))mhz=std::max(mhz,plan.cpu[i].mhz);
        q.setBrush(selected?teal:blue);q.drawRoundedRect(QRectF(15,93,(width()-30)*mhz/5600.,3),1.5,1.5);
    }
};
class Editor final:public QDialog{
    Plan draft;
    struct Row {int first,last;QSpinBox* freq;QComboBox* epp;};
    QList<Row> rows;
    QTableWidget* table;
    void updateRows(){
        for(auto r:rows){
            r.freq->setValue(draft.cpu[r.first].mhz);r.epp->setCurrentIndex(draft.cpu[r.first].epp);
        }
    }
public:
    explicit Editor(QWidget* owner,Plan p):QDialog(owner),draft(p){
        setWindowTitle("Edit "+title(p.slot));resize(685,654);
        auto v=new QVBoxLayout(this);v->setContentsMargins(18,16,18,16);v->setSpacing(10);
        v->addWidget(label(title(p.slot)+"    /    CPU limits",14,textColor,true));
        auto explain=label("Sibling threads move together. Guarded P-cores cannot exceed their base clock. Saving changes the local preset only.",10,muted);
        explain->setWordWrap(true);v->addWidget(explain);
        auto tools=new QHBoxLayout;v->addLayout(tools);
        auto group=new QComboBox;
        group->addItems({"Regular P-cores","E-cores","Protected P-cores"});
        auto freq=new QSpinBox;freq->setSingleStep(100);freq->setSuffix(" MHz");
        auto epp=new QComboBox;
        for(int i=0;i<4;i++)epp->addItem(hints[i]);
        auto selectGroup=[=,this]{
            int i=0;
            if(group->currentIndex()==1)i=16;
            else{
                while(i<16 && protectedCpu(i)!=(group->currentIndex()==2))i+=2;
                if(i==16){freq->setEnabled(false);epp->setEnabled(false);return;}
            }
            freq->setEnabled(true);epp->setEnabled(true);
            freq->setRange(800,p.slot?ceiling(i):base(i));
            for(auto r:rows)if(r.first==i){
                freq->setValue(r.freq->value());epp->setCurrentIndex(r.epp->currentIndex());
            }
        };
        auto set=button("Fill group");
        for(auto w:QList<QWidget*>{group,freq,epp,set})tools->addWidget(w);
        table=new QTableWidget(24,4);table->verticalHeader()->hide();
        table->setHorizontalHeaderLabels({"Core","Logical CPUs","Ceiling","Energy preference"});
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionMode(QAbstractItemView::NoSelection);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Fixed);
        table->setColumnWidth(3,215);table->setShowGrid(false);table->setAlternatingRowColors(true);
        v->addWidget(table,1);
        for(int i=0;i<count;i+=i<16?2:1){
            auto n=rows.size();
            int last=i<16?i+1:i;
            auto f=new QSpinBox;
            f->setRange(800,p.slot?ceiling(i):base(i));f->setSingleStep(100);f->setSuffix(" MHz");
            auto h=new QComboBox;
            for(int j=0;j<4;j++)h->addItem(hints[j]);
            auto kind=new QTableWidgetItem(protectedCpu(i)?"Protected":i<16?"Performance":"Efficiency");
            if(protectedCpu(i))kind->setForeground(teal);
            table->setItem(n,0,kind);
            auto ids=last==i?QString::number(i):QString("%1–%2").arg(i).arg(last);
            table->setItem(n,1,new QTableWidgetItem(ids));
            f->setAccessibleName("Ceiling for CPUs "+ids);h->setAccessibleName("Preference for CPUs "+ids);
            table->setCellWidget(n,2,f);table->setCellWidget(n,3,h);table->setRowHeight(n,37);
            rows.append({i,last,f,h});
        }
        updateRows();selectGroup();
        connect(group,&QComboBox::currentIndexChanged,this,selectGroup);
        connect(set,&QPushButton::clicked,this,[=,this]{
            for(auto r:rows)if((protectedCpu(r.first)?2:r.first<16?0:1)==group->currentIndex()){
                r.freq->setValue(freq->value());r.epp->setCurrentIndex(epp->currentIndex());
            }
        });
        auto bottom=new QHBoxLayout;v->addLayout(bottom);
        auto reset=button("Preset defaults"),cancel=button("Cancel"),save=button("Save preset",true);
        bottom->addWidget(reset);bottom->addStretch();bottom->addWidget(cancel);bottom->addWidget(save);
        for(auto b:{set,reset,cancel,save})b->setAutoDefault(false);
        connect(reset,&QPushButton::clicked,this,[this,selectGroup]{draft=defaults(draft.slot);updateRows();selectGroup();});
        connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
        connect(save,&QPushButton::clicked,this,[this]{
            for(auto r:rows)for(int i=r.first;i<=r.last;i++)
                draft.cpu[i]={r.freq->value(),r.epp->currentIndex()};
            if(!draft.valid()){QMessageBox::warning(this,"CPU limits","Use multiples of 100 MHz.");return;}
            accept();
        });
    }
    Plan resultPlan()const{return draft;}
};
} // namespace powerplan
