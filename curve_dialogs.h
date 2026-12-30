// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "curve_review.h"

namespace curves {
static QLabel* paragraph(const QString& text,QColor color=muted){
    auto l=label(text,10,color);l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);return l;
}
static QTableWidget* gridView(QStringList headers,int rows,int stretch){
    auto t=new QTableWidget(rows,headers.size());t->setHorizontalHeaderLabels(headers);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->horizontalHeader()->setSectionResizeMode(stretch,QHeaderView::Stretch);
    t->horizontalHeader()->setHighlightSections(false);
    t->verticalHeader()->hide();t->verticalHeader()->setDefaultSectionSize(26);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setFrameShape(QFrame::NoFrame);t->setShowGrid(false);t->setWordWrap(false);
    t->setStyleSheet(QString("QTableWidget {background:%1;outline:none;} QHeaderView::section {color:%2;"
                    "background:%1;padding:6px;border:none;border-bottom:1px solid %3; font-size:9pt;}"
                    "QTableWidget::item:selected {background:%4;color:%5;}")
                    .arg(col(boxColor),col(muted),col(lineColor),col(subtle),col(teal)));
    return t;
}
static void cell(QTableWidget* t,int row,int column,const QString& text,QColor color=textColor){
    auto item=new QTableWidgetItem(text);item->setForeground(color);item->setToolTip(text);t->setItem(row,column,item);
}
class CheckDialog final:public QDialog{
#ifdef DESK_TEST
    friend struct CurveTests;
#endif
    Document doc;
    Review review;
    Watch& watch;
    QTableWidget *points,*fields;
    QLabel *device,*observed,*result,*context,*failure,*identity,*evidence;
    QPushButton *compare,*exportBtn;
    QTabWidget *tabs;
    QProcess reader;
    QTimer timeout,refresh;
    QString last;
    void refreshComparison(){
        last=watch.description();
        observed->setText(last);
        const auto& obs=watch.seen;
        fields->setRowCount(0);
        const Evidence info(doc,watch);
        identity->setText(obs.loaded?QString("Status around both reads   %1      Audited file IDs   %2      Session fields   %3")
            .arg(info.bracket?"Match":"Unknown",info.module?"Match":"Unverified",info.session?"Present":"Missing"):"No snapshot compared");
        evidence->setText(info.limits.isEmpty()?"Compared fields agree. Submode and recovery still require independent evidence.":info.limits.join("  "));
        for(int i=0;i<N;i++){
            const bool diff=obs.loaded && obs.original[i]!=doc.original[i];
            cell(points,i,3,obs.loaded?pairText(obs.original[i]):"—",diff?warn:muted);
        }
        if(!obs.loaded){
            device->setText("FF2 file only. Compare a snapshot to inspect the installed firmware.");
            result->setText("No readback available.");context->clear();return;
        }
        const Comparison diff(doc,obs);
        auto render=[](const QJsonValue& value){
            if(value.isString())return value.toString();
            if(value.isNull()||value.isUndefined())return QString("—");
            auto raw=QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
            return QString::fromUtf8(raw.mid(1,raw.size()-2));
        };
        fields->setRowCount(diff.details.size());
        int j=0;
        for(auto item:diff.details){
            const auto o=item.toObject();
            QString name=o["field"].toString();
            if(name=="dsdt_sha256_expected")name="DSDT reference";
            else if(name=="module_sha256")name="Signed file SHA-256";
            else if(name=="srcversion")name="Driver source ID";
            else if(name=="version")name="Driver version";
            else if(name=="policies")name="CPU policies";
            else if(name=="bios_date")name="BIOS date";
            else if(name=="bios_version")name="BIOS version";
            else if(name=="ac_online")name="AC connected";
            else if(name=="min_perf_pct")name="Min performance (%)";
            else if(name=="max_perf_pct")name="Max performance (%)";
            else if(name=="package_limits_w")name="Package limits (W)";
            else if(name=="charge_limit")name="Charge limit (%)";
            else if(name=="fan1_raw")name="FAN1 raw";
            else if(name=="boot_fingerprint")name="Boot fingerprint";
            else if(name=="ec_firmware_release")name="EC firmware";
            else name.replace('_',' ');
            name[0]=name[0].toUpper();
            cell(fields,j,0,name);cell(fields,j,1,render(o["original"]),muted);cell(fields,j,2,render(o["observed"]),textColor);
            auto status=o["status"].toString();
            cell(fields,j++,3,status,status=="Changed"?warn:status=="Match"?teal:muted);
        }
        const auto p=obs.payload(),c=p["controller"].toObject(),ev=p["evidence"].toObject();
        auto flags=flagNames(c["flags"].toObject()).join(" + ");
        if(flags.isEmpty())flags="No flags set";
        const bool changed=!watch.reason.isEmpty() || !diff.tableMatch();
        device->setText(QString("FF2   ·   %1 of 15 original points match the %2. %3")
            .arg(N-diff.baselineRows.size()).arg(watch.historical?"saved snapshot":"last readback",changed?"Recheck.":""));
        device->setStyleSheet("color:"+col(changed?warn:muted));
        result->setText(QString("%1 / 15 original     ·     %2 / 15 draft     ·     %3")
            .arg(N-diff.baselineRows.size()).arg(N-diff.draftRows.size())
            .arg(legacy(obs)?"Legacy mode unknown":c["mode"].toString()+"   /   "+flags));
        QStringList status;
        if(!diff.fields.isEmpty()||!diff.unknown.isEmpty())
            status<<QString("See Firmware for %1 changed and %2 unavailable fields.").arg(diff.fields.size()).arg(diff.unknown.size());
        if(status.isEmpty())status<<"Compared fields match. A matching table alone cannot establish the active mode.";
        context->setText(status.join("\n"));
        context->setToolTip(ev["status_bracket_matches"].toBool()?"Status matched on both sides of the two reads.":"No surrounding status evidence.");
    }
    void finished(bool ok,QString error={}){
        timeout.stop();compare->setEnabled(true);exportBtn->setEnabled(true);
        if(!ok){
            watch.reason="Readback failed";
            failure->setText(error.isEmpty()?"Readback failed. Previous data remains historical.":error.left(280));
            failure->show();
        }
        refreshComparison();
    }
    void readNow(){
        if(reader.state()!=QProcess::NotRunning)return;
        tabs->setCurrentIndex(1);compare->setEnabled(false);exportBtn->setEnabled(false);
        failure->hide();observed->setText("Reading twice and checking status…");timeout.start(15000);
        reader.start("/usr/bin/python3",{"-I","-B",assets()+"telemetry.py","--snapshot"});
    }
    void saveReport(){
        auto path=QFileDialog::getSaveFileName(this,"Export offline report",home()+"Curve review-"+
            QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss")+".json","Review (*.json)",nullptr,QFileDialog::DontConfirmOverwrite);
        if(path.isEmpty())return;
        if(!path.endsWith(".json",Qt::CaseInsensitive))path+=".json";
        auto issue=writeNew(path,report(doc,review,watch),false);
        if(!issue.isEmpty())QMessageBox::warning(this,"Report",issue);
    }
    QVBoxLayout* page(QString name){
        auto pane=new QWidget;tabs->addTab(pane,name);auto v=new QVBoxLayout(pane);
        v->setContentsMargins(10,14,10,6);v->setSpacing(9);return v;
    }
public:
    CheckDialog(QWidget* parent,const Document& d,Watch& state):QDialog(parent),doc(d),review(d),watch(state){
        setWindowTitle("Check for hardware use");resize(855,690);
        auto v=new QVBoxLayout(this);v->setContentsMargins(21,18,21,16);v->setSpacing(11);
        auto title=new QHBoxLayout;v->addLayout(title);
        title->addWidget(label("Curve review",15,textColor,true));title->addStretch();
        title->addWidget(label("2.4.4    /    Hardware Apply unavailable",10,warn,true));
        tabs=new QTabWidget;tabs->setDocumentMode(true);v->addWidget(tabs,1);
        auto overview=page("Readiness");
        auto info=new QGridLayout;info->setHorizontalSpacing(24);info->setVerticalSpacing(10);
        overview->addLayout(info);info->setColumnStretch(1,1);
        int row=0;
        auto section=[&](QString title,QString body,QColor color=muted){
            info->addWidget(label(title,10,textColor,true),row,0,Qt::AlignTop);
            auto text=paragraph(body,color);info->addWidget(text,row++,1);
            return text;
        };
        section("Source",legacy(d)?"Checksum verified   ·   Legacy 2.1.0 mode fields are unreliable.":
            "Snapshot checksum verified   ·   Original table preserved.",legacy(d)?warn:teal);
        device=section("Device","");
        auto& m=review.model;
        if(d.windows())section("Windows GCC",d.reference?"Original import   ·   Offline only":"Edited profile format   ·   Offline only",warn);
        else section("Draft",QString("%1 changed   ·   Within editor bounds   ·   Steepest ramp %2 → %3 raw / °C")
            .arg(m.rows.size()).arg(review.baseSlope,0,'f',1).arg(review.maxSlope,0,'f',1));
        section("Transition",m.rows.isEmpty()?"No points changed. No transition needed.":
            QString("%1 of %2 mixtures stay ordered. %3")
            .arg(m.orderedCount).arg(m.mixtures).arg(m.possible()?"A structural path exists in both directions.":"No ordered path in either direction."),
            m.possible()?muted:warn);
        section("Recovery",QString("%1 / %2 simulated checks passed. Physical recovery remains unverified.")
            .arg(fixtures().passed).arg(fixtures().rows.size()));
        overview->addWidget(line());
        auto notices=new QScrollArea;notices->setWidgetResizable(true);notices->setFrameShape(QFrame::NoFrame);
        auto area=new QWidget;auto list=new QVBoxLayout(area);list->setContentsMargins(0,4,8,2);list->setSpacing(6);
        if(!review.warnings.isEmpty()){
            list->addWidget(label("Review these points",11,warn,true));
            for(auto& text:review.warnings)if(!text.startsWith("The old mode"))list->addWidget(paragraph("•   "+text,textColor));
        }
        list->addWidget(label("Still needed for hardware use",11,textColor,true));
        for(auto& text:reasons())list->addWidget(paragraph("•   "+text));
        list->addStretch();notices->setWidget(area);overview->addWidget(notices,1);
        auto values=page("Compare points");
        observed=paragraph("",muted);values->addWidget(observed);result=label("",10,textColor,true);values->addWidget(result);
        points=gridView({"#","Original","Draft","Readback","Draft changes"},N,4);
        points->verticalHeader()->setMinimumSectionSize(20);
        points->verticalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        for(int i=0;i<N;i++){
            bool changed=d.draft[i]!=d.original[i];
            cell(points,i,0,QString::number(i+1),muted);
            cell(points,i,1,pairText(d.original[i]),blue);
            cell(points,i,2,pairText(d.draft[i]),changed?teal:muted);
            cell(points,i,4,review.notes[i].join("  ·  "),review.notes[i].contains("Ordering conflict")?warn:textColor);
        }
        values->addWidget(points,1);
        context=paragraph("");values->addWidget(context);
        auto firmware=page("Firmware");
        identity=label("",10,textColor,true);firmware->addWidget(identity);
        evidence=paragraph("");firmware->addWidget(evidence);
        fields=gridView({"Reported field","Original","Readback","Status"},0,2);
        fields->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
        fields->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        firmware->addWidget(fields,1);
        firmware->addWidget(paragraph("Hover for full values. File IDs compare the signed module on disk and the loader’s expected DSDT hash. Neither proves which curve is active."));
        auto sim=page("Recovery lab");
        sim->addWidget(label(QString("%1 of %2 passed    ·    %3 point boundaries").arg(fixtures().passed)
            .arg(fixtures().rows.size()).arg(fixtures().boundaries),12,textColor,true));
        sim->addWidget(paragraph("Synthetic tables in memory. Each interruption is classified from the saved simulation and two observations. No retry or hardware access."));
        auto checks=gridView({"Model","Interruption","Observed after reopening","Result"},fixtures().rows.size(),2);
        int i=0;
        for(auto record:fixtures().rows){
            const auto o=record.toObject();
            cell(checks,i,0,o["case"].toString(),muted);cell(checks,i,1,o["checkpoint"].toString());
            cell(checks,i,2,o["observed"].toString());bool pass=o["pass"].toBool();
            cell(checks,i++,3,pass?"Pass":"Fail",pass?teal:warn);
        }
        sim->addWidget(checks,1);
        sim->addWidget(paragraph(m.rows.isEmpty()?"Current draft is unchanged.":
            m.possible()?"Export includes both directions for this draft, simulated separately from the fixed tests.":
            "This draft has no ordered path. Only the synthetic tables were rehearsed.",m.possible()?muted:warn));
        failure=paragraph("",warn);failure->hide();v->addWidget(failure);
        v->addWidget(line());auto controls=new QHBoxLayout;v->addLayout(controls);
        compare=button("Compare now…");exportBtn=button("Export report…");auto done=button("Done",true);
        compare->setToolTip("Read status, query all 15 points twice and recheck status. Keep the editor and files unchanged.");
        controls->addWidget(compare);controls->addWidget(label("Reads firmware twice",9,muted));
        controls->addStretch();controls->addWidget(exportBtn);controls->addWidget(done);
        connect(done,&QPushButton::clicked,this,&QDialog::accept);
        connect(compare,&QPushButton::clicked,this,&CheckDialog::readNow);
        connect(exportBtn,&QPushButton::clicked,this,&CheckDialog::saveReport);
        connect(&reader,&QProcess::finished,this,[this](int code,QProcess::ExitStatus exit){
            auto raw=reader.readAllStandardOutput();auto err=QString::fromUtf8(reader.readAllStandardError()).trimmed();
            if(code || exit!=QProcess::NormalExit){finished(false,err);return;}
            Document observed;
            auto why=observed.decode(QJsonDocument::fromJson(raw).object(),{});
            if(!why.isEmpty() || observed.isDraft || legacy(observed)){finished(false,why);return;}
            watch.reset(observed);finished(true);
        });
        connect(&reader,&QProcess::errorOccurred,this,[this](auto err){
            if(err==QProcess::FailedToStart)finished(false,"The snapshot reader could not start.");
        });
        timeout.setSingleShot(true);connect(&timeout,&QTimer::timeout,this,[this]{reader.kill();});
        connect(&refresh,&QTimer::timeout,this,[this]{
            if(compare->isEnabled() && last!=watch.description())refreshComparison();
        });
        refresh.start(1500);refreshComparison();done->setDefault(true);
    }
    ~CheckDialog()override{
        reader.disconnect(this);
        if(reader.state()!=QProcess::NotRunning){reader.kill();reader.waitForFinished(600);}
    }
};

class LibraryDialog final:public QDialog{
#ifdef DESK_TEST
    friend struct CurveTests;
#endif
    const ProfileStore& store;
    QList<Version> profiles,history;
    QString problem;
    QListWidget* names;
    QTableWidget *versions;
    QPushButton *use,*copy,*restore,*create,*pin;
    QLabel *status,*note;
    QString startup;
    void markDefault(){
        startup=store.defaultId();
        for(int i=0;i<profiles.size();++i){
            const auto& item=profiles.at(i);
            names->item(i)->setText((item.id==startup?"★  ":"")+item.name);
            names->item(i)->setToolTip(item.name+(item.id==startup?"   ·   Editor default":""));
        }
    }
    void choose(int index){
        versions->setRowCount(0);history.clear();latest={};
        if(index<0 || index>=profiles.size()){select(-1);return;}
        problem=store.history(profiles[index].id,history);
        if(!history.empty())latest=history.last();
        versions->setRowCount(history.size());
        for(int i=0;i<history.size();i++){
            auto& v=history[history.size()-1-i];
            cell(versions,i,0,QString("v%1").arg(v.number),teal);
            cell(versions,i,1,QDateTime::fromString(v.when,Qt::ISODate).toLocalTime().toString("dd MMM yy, HH:mm:ss"),muted);
            cell(versions,i,2,v.reason);cell(versions,i,3,v.locked?"Locked":"Editable",v.locked?blue:muted);
        }
        if(!history.empty())versions->setCurrentCell(0,0);
        else select(-1);
    }
    void select(int i){
        selected=i>=0&&i<history.size()?history[history.size()-1-i]:Version{};
        bool ok=selected.exists() && problem.isEmpty();
        pin->setEnabled(ok&&i==0);
        pin->setText(ok&&latest.id==startup?"Use last opened":"Make default");
        pin->setToolTip(ok&&latest.id==startup?"Clear the pinned editor profile. On startup, reopen the last profile you viewed.":
            "Always open this profile in the editor at startup. This only changes Desk.");
        use->setEnabled(ok&&i==0);copy->setEnabled(selected.exists());
        restore->setEnabled(ok&&i>0&&!latest.locked);
        if(!selected.exists()){note->clear();return;}
        int changed=0;
        for(int k=0;k<N;k++)if(selected.doc.draft[k]!=latest.doc.draft[k])changed++;
        note->setText(!problem.isEmpty()?"Only verified versions can be copied. "+problem:
            selected.doc.reference?"Original Windows GCC import. Make a copy or unlock the latest version to edit it.":
            i==0?(latest.locked?"Locked against edits. Open to unlock or make an editable copy.":"The most recent version is selected."):
            QString("%1 %2 from v%3. ").arg(changed).arg(changed==1?"point differs":"points differ").arg(latest.number)+
            (latest.locked?"Unlock the profile before restoring.":"Restore creates a new version and keeps the full history."));
        note->setToolTip(selected.path+"\n"+selected.hash);
    }
public:
    enum Result { Open=10,Restore,Copy,New };
    Version selected,latest;
    LibraryDialog(QWidget* parent,const ProfileStore& library,const Version& current,bool loaded):QDialog(parent),store(library){
        setWindowTitle("Offline fan profiles");resize(835,475);
        auto v=new QVBoxLayout(this);v->setContentsMargins(21,19,21,18);v->setSpacing(13);
        auto h=new QHBoxLayout;v->addLayout(h);h->addWidget(label("Fan profiles",15,textColor,true));h->addStretch();
        create=button("New from editor…",true);create->setEnabled(loaded);h->addWidget(create);
        connect(create,&QPushButton::clicked,this,[this]{done(New);});
        QStringList errors;profiles=store.list(errors);
        status=paragraph(!errors.isEmpty()?errors.join("\n").left(300):profiles.isEmpty()?
            "Create a named profile from the open curve. Each version includes the original firmware snapshot.":
            "★ marks the editor default. Opening a profile and changing the default leave the fans untouched.",errors.isEmpty()?muted:warn);
        v->addWidget(status);auto body=new QHBoxLayout;v->addLayout(body,1);
        names=new QListWidget;names->setSpacing(4);names->setTextElideMode(Qt::ElideRight);body->addWidget(names,2);
        versions=gridView({"Version","Saved","Change","Editing"},0,2);body->addWidget(versions,5);
        int start=0;
        for(const auto& item:profiles){
            if(item.id==current.id)start=names->count();
            names->addItem(item.name);
        }
        markDefault();
        note=paragraph("");v->addWidget(note);
        auto actions=new QHBoxLayout;v->addLayout(actions);
        copy=button("Make a copy…");restore=button("Restore version…");use=button("Open latest",true);
        auto cancel=button("Close");
        pin=button("Make default");pin->setAutoDefault(false);
        actions->addWidget(copy);actions->addWidget(restore);actions->addWidget(pin);actions->addStretch();actions->addWidget(cancel);actions->addWidget(use);
        connect(pin,&QPushButton::clicked,this,[this]{
            auto issue=store.setDefaultProfile(latest,latest.id!=startup);
            if(!issue.isEmpty()){QMessageBox::warning(this,"Editor default",issue);return;}
            markDefault();select(versions->currentRow());
        });
        connect(copy,&QPushButton::clicked,this,[this]{done(Copy);});
        connect(use,&QPushButton::clicked,this,[this]{done(Open);});
        connect(restore,&QPushButton::clicked,this,[this]{done(Restore);});
        connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
        connect(names,&QListWidget::currentRowChanged,this,&LibraryDialog::choose);
        connect(versions,&QTableWidget::currentCellChanged,this,[this](int i,int,int,int){select(i);});
        if(profiles.isEmpty())choose(-1);else names->setCurrentRow(start);
        use->setDefault(true);
    }
};
} // namespace curves
