// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace insights { struct ResourceTests; }
// Components are inventoried only while this dialog is open.
class DeskComponents final:public QDialog{
    QProcess reader;
    std::function<QString(double)> platformStatus;
    QTimer periodic,deadline;
    QLabel *statusLine=label("Checking installed readers…",10,muted);
    QLabel *details=label("",10,textColor);
    QTableWidget *table=new QTableWidget(0,6);
    QPushButton *refresh=button("Refresh");
    QJsonArray rows;
    QVBoxLayout *body;
    bool busy=false;
    QProcess worker,probe;
    QComboBox *action=new QComboBox;
    QPushButton *apply=button("Apply selected",true);
    QLabel *outcome=label("",10,textColor);
    QSet<QString> checked;
    void updateButtons(){
        bool auth=QFileInfo("/usr/bin/pkexec").isExecutable()&&
                  QFileInfo("/usr/lib/aorus-desk-management/manage").isExecutable();
        bool available=false;
        for(int i=0;i<rows.size();++i){
            auto d=rows.at(i).toObject();
            const auto op=action->currentData().toString();
            const bool active=d["state"]=="Active"||d["state"]=="Partial";
            bool allowed=op=="recover"?d["owner"]=="Pending":
                op=="activate"?(d["key"]=="sensors"&&d["state"]=="Available"):
                op=="install"?(d["owner"]=="Absent"&&d["state"]=="Available"):
                d["owner"]=="Managed"&&(op!="update"||d["upgrade"].toBool())&&
                (op!="restart"||active)&&(op!="test"||active)&&
                (op!="enable"||!active||d["startup"]!="enabled");
            auto cell=table->item(i,0);
            QSignalBlocker block(table);
            if(!allowed)checked.remove(d["key"].toString());
            cell->setFlags(allowed?cell->flags()|Qt::ItemIsUserCheckable:cell->flags()&~Qt::ItemIsUserCheckable);
            cell->setData(Qt::CheckStateRole,allowed?QVariant(int(checked.contains(d["key"].toString())?Qt::Checked:Qt::Unchecked)):QVariant());
            available|=allowed;
        }
        apply->setEnabled(!busy&&auth&&available&&!checked.isEmpty());
        if(!auth&&outcome->text().isEmpty())outcome->setText("Install the aorus-desk-monitoring package and a desktop authorization agent to manage services.");
    }
    void finished(){
        if(!busy)return;
        busy=false;table->setEnabled(true);refresh->setEnabled(true);action->setEnabled(true);
        auto data=QJsonDocument::fromJson(worker.readAllStandardOutput()).object();
        QStringList results;
        for(QJsonValue d:rows){
            auto key=d["key"].toString();
            if(!data.contains(key))continue;
            results<<d["name"].toString()+"   ·   "+data.value(key)["message"].toString();
            if(data.value(key)["ok"].toBool())checked.remove(key);
        }
        auto error=QString::fromUtf8(worker.readAllStandardError()).simplified().left(230);
        if(results.isEmpty())results<<(worker.exitCode()==126?"Authorization cancelled.":error.isEmpty()?
            "Authorization or component setup failed. Check your desktop agent.":error);
        outcome->setText(results.join('\n'));
        updateButtons();scan();
    }
    void launch(){
        if(busy||checked.isEmpty())return;
        QStringList args{"--disable-internal-agent","/usr/lib/aorus-desk-management/manage",action->currentData().toString()};
        QStringList names;
        bool decideStartup=false;
        for(QJsonValue d:rows)if(checked.contains(d["key"].toString())){
            args<<d["key"].toString();names<<d["name"].toString();
            decideStartup|=d["ask_startup"].toBool();
        }
        if(names.isEmpty())return;
        if(decideStartup&&args.at(2)=="repair"){
            auto pick=QMessageBox::question(this,"Missing startup preference",
                "Some older readers have no saved startup preference. Start those readers and enable them at startup? "
                "Choose No to leave them disabled. Known preferences stay unchanged.",
                QMessageBox::Yes|QMessageBox::No|QMessageBox::Cancel,QMessageBox::Cancel);
            if(pick==QMessageBox::Cancel)return;
            args[2]=pick==QMessageBox::Yes?"repair-on":"repair-off";
        }
        auto message=action->currentText()+"\n\n"+names.join("\n")+
            "\n\nCPU and energy readers monitor this machine. IP accounting covers this account. "+
            (action->currentData()=="install"?
              QString("Installation enables startup and automatic updates on package upgrades."):
              QString("Managed readers only. Removing a reader keeps your settings."));
        if(args.at(2)=="recover")message="Recover the previous files and service states?\n\n"+names.join("\n")+
            "\n\nRecovery checks ownership and file contents first. It may restart these readers.";
        if(checked.contains("hdd"))message+="\nWD monitoring uses two pinned drives and skips idle devices.";
        if(checked.contains("sensors"))message="Verify and load the locally signed fan monitoring driver for this boot? "
            "Kernel modules can remain loaded until reboot. Startup settings stay unchanged.";
        if(QMessageBox::question(this,"Confirm monitoring changes",message,QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
        busy=true;table->setEnabled(false);action->setEnabled(false);refresh->setEnabled(false);apply->setEnabled(false);
        outcome->setText("Waiting for authorization and service checks…");
        worker.start("/usr/bin/pkexec",args);
    }
    void reject()override{if(!busy)QDialog::reject();}
    void controls(){
        auto row=new QHBoxLayout;body->addLayout(row);row->addWidget(action);
        action->addItem("Install and enable","install");
        action->addItem("Enable and start","enable");
        action->addItem("Disable and stop","disable");
        action->addItem("Restart","restart");
        action->addItem("Test live samples","test");
        action->addItem("Repair","repair");
        action->addItem("Recover interrupted change","recover");
        action->addItem("Update","update");
        action->addItem("Remove","remove");
        action->addItem("Verify and start fan monitoring","activate");
        auto info=button("Diagnostics");
        row->addWidget(info);
        auto ip=button("Test local IP");
        row->addWidget(ip);
        ip->setToolTip("Send 4 KiB each via TCP and UDP to loopback and check this group’s counters.");
        connect(ip,&QPushButton::clicked,this,[this,ip]{
            if(busy||probe.state()!=QProcess::NotRunning)return;
            ip->setEnabled(false);outcome->setText("Checking local TCP and UDP traffic…");
            probe.start("/usr/bin/python3",{"-IB",assets()+"components.py","--test-ip"});
        });
        connect(&probe,&QProcess::finished,this,[this,ip]{
            ip->setEnabled(true);
            auto text=QString::fromUtf8(probe.readAllStandardOutput()).trimmed();
            if(!busy)outcome->setText(text.isEmpty()?"IP test unavailable.":text);
        });
        connect(&probe,&QProcess::errorOccurred,this,[this,ip]{ip->setEnabled(true);if(!busy)outcome->setText("IP test unavailable.");});
        connect(info,&QPushButton::clicked,this,[this]{
            QStringList summary;
            for(QJsonValue d:rows)
                summary<<d["unit"].toString()+"   ·   "+d["owner"].toString()+"   ·   "+d["state"].toString()+
                    "   ·   "+d["startup"].toString()+"   ·   "+d["version"].toString()+
                    "\n"+d["detail"].toString()+"   ·   "+d["error"].toString()+"\n"+d["access"].toString();
            QMessageBox box(QMessageBox::Information,"Reader diagnostics","",QMessageBox::Ok,this);
            box.setTextFormat(Qt::PlainText);box.setText(summary.join("\n\n"));box.exec();
        });
        row->addStretch();row->addWidget(apply);apply->setEnabled(false);
        outcome->setTextFormat(Qt::PlainText);details->setTextFormat(Qt::PlainText);outcome->setWordWrap(true);body->addWidget(outcome);
        connect(table,&QTableWidget::itemChanged,this,[this](QTableWidgetItem *item){
            if(item->column()!=0||item->row()>=rows.size())return;
            auto key=rows.at(item->row())["key"].toString();
            if(item->checkState()==Qt::Checked)checked.insert(key);else checked.remove(key);
            updateButtons();
        });
        connect(action,&QComboBox::currentIndexChanged,this,[this]{checked.clear();updateButtons();});
        connect(apply,&QPushButton::clicked,this,[this]{launch();});
        connect(&worker,&QProcess::finished,this,[this]{finished();});
        connect(&worker,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){if(e==QProcess::FailedToStart)finished();});
    }

    void describe(){
        int n=table->currentRow();
        if(n<0||n>=rows.size())return;
        auto d=rows.at(n).toObject();
        details->setText(d["access"].toString()+"\n"+d["detail"].toString()+"\n"+d["unit"].toString()+"   ·   "+d["owner"].toString()+
            "   ·   Version "+d["version"].toString()+(d["upgrade"].toBool()?" (update available)":"")+"   ·   Restarts "+d["restarts"].toString()+
            "   ·   Result "+d["error"].toString());
    }
    void render(QJsonArray data){
        if(data.isEmpty()){
            QSignalBlocker block(table);
            rows=QJsonArray();checked.clear();table->setRowCount(0);details->clear();apply->setEnabled(false);
            statusLine->setText("Reader inventory unavailable. Retry with Refresh.");return;
        }
        int selected=std::max(0,table->currentRow()),active=0;
        QSignalBlocker block(table);
        rows=data;
        table->setRowCount(rows.size());
        for(int i=0;i<rows.size();++i){
            auto d=rows.at(i).toObject();
            auto state=d["state"].toString();
            auto detail=d["detail"].toString();
            if(d["key"]=="energy"&&state=="Partial"&&platformStatus&&d["stamp"].isDouble()&&
               detail.contains(" · PSys Checking")){
                auto quality=platformStatus(d["stamp"].toDouble());
                if(!quality.isEmpty()){
                    const bool accepted=quality.startsWith("Plausible");
                    detail=detail.section(" · PSys ",0,0)+" · PSys "+quality;
                    if(accepted){
                        detail.remove(0,QString("Partial · ").size());
                        d["state"]=state="Active";
                    }
                    d["detail"]=detail;rows[i]=d;
                }
            }
            if(state=="Active"||state=="Partial")++active;
            if(d["key"]=="hdd"&&state=="Active"&&detail.contains(" idle"))
                d["name"]=d["name"].toString()+"   ·   "+detail.section(" · ",0,1);
            QStringList fields={d["name"].toString(),state,d["age"].isDouble()?QString::number(d["age"].toDouble(),'f',1)+" s":"—",
                d["cpu"].toString(),d["ram"].toString(),d["startup"].toString()};
            for(int j=0;j<fields.size();j++){
                auto item=table->item(i,j);
                if(!item){item=new QTableWidgetItem;table->setItem(i,j,item);}
                item->setText(fields.at(j));
                if(j==1)item->setForeground(state=="Active"?teal:state=="Available"?blue:
                    state=="Disabled"||state=="Unsupported"?muted:warn);
            }
        }
        table->selectRow(std::min(selected,int(rows.size()-1)));
        statusLine->setText(QString("%1 of %2 reporting   ·   CPU averaged since startup   ·   Refreshed %3")
            .arg(active).arg(rows.size()).arg(QTime::currentTime().toString("HH:mm:ss")));
        describe();updateButtons();
    }
    void scan(){
        if(busy||reader.state()!=QProcess::NotRunning)return;
        reader.start("/usr/bin/python3",{"-I","-B",assets()+"components.py"});
        deadline.start(16000);
    }
public:
    explicit DeskComponents(QWidget *parent,bool automatic=true,
                            std::function<QString(double)> energyStatus={}):QDialog(parent),platformStatus(std::move(energyStatus)){
        setWindowTitle("Optional components");resize(1000,635);
        body=new QVBoxLayout(this);body->setContentsMargins(20,18,20,16);body->setSpacing(12);
        auto top=new QHBoxLayout;top->addWidget(label("Optional components",16,textColor,true));
        top->addStretch();top->addWidget(refresh);body->addLayout(top);
        body->addWidget(statusLine);body->addWidget(table,1);
        table->setHorizontalHeaderLabels({"Reader","Status","Age","CPU","Memory","Startup"});
        table->verticalHeader()->hide();table->verticalHeader()->setDefaultSectionSize(38);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
        table->setColumnWidth(1,135);table->setColumnWidth(2,88);table->setColumnWidth(3,90);
        table->setColumnWidth(4,110);table->setColumnWidth(5,120);
        details->setWordWrap(true);details->setMinimumHeight(55);body->addWidget(details);
        auto note=label("External services remain under their existing owner. Monitoring does not change CPU or fan settings.",9,muted);
        note->setWordWrap(true);body->addWidget(note);
        controls();
        auto bar=new QDialogButtonBox(QDialogButtonBox::Close);body->addWidget(bar);
        connect(bar,&QDialogButtonBox::rejected,this,&QDialog::reject);
        connect(table,&QTableWidget::itemSelectionChanged,this,[this]{describe();});
        connect(refresh,&QPushButton::clicked,this,[this]{scan();});
        connect(&periodic,&QTimer::timeout,this,[this]{scan();});
        deadline.setSingleShot(true);
        connect(&deadline,&QTimer::timeout,this,[this]{reader.kill();});
        connect(&reader,&QProcess::errorOccurred,this,[this]{
            if(!busy)render(QJsonArray());
        });
        connect(&reader,&QProcess::finished,this,[this](int,QProcess::ExitStatus){
            deadline.stop();auto data=reader.readAllStandardOutput();reader.readAllStandardError();
            if(!busy)render(QJsonDocument::fromJson(data).array());
        });
        if(automatic){periodic.start(5000);scan();}
    }
    ~DeskComponents()override{
        probe.disconnect(this);
        if(probe.state()!=QProcess::NotRunning){probe.kill();probe.waitForFinished(500);}
        reader.disconnect(this);
        if(reader.state()!=QProcess::NotRunning){reader.kill();reader.waitForFinished(500);}
    }
#ifdef DESK_TEST
    friend struct insights::ResourceTests;
#endif
};
