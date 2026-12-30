// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "curve_plot.h"
#include "replay.h"
#include "curve_dialogs.h"

namespace curves {
static QString snapshots(){return home()+"Firmware snapshots/";}
static QString drafts(){return home()+"Curve drafts/";}
static QString stamp(){return QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");}

class Page final:public QWidget{
#ifdef DESK_TEST
    friend struct CurveTests;
#endif
    Document doc;
    ProfileStore library{home()+"Fan profiles"};
    Version current;
    QString startup;
    Watch watch;
    using Change=ProfileStore::Change;
    int selected=7;
    bool dragging=false,reading=false;
    Table before{},saved{};
    QList<Table> past,future;
    const std::function<QList<QJsonObject>()> samples;
    QTableWidget *table;
    Plot *graph;
    QSpinBox *temperature,*duty;
    QLabel *status,*note,*point,*caption,*count,*fileLabel;
    QPushButton *save,*undo,*redo,*reset,*replay;
    QPushButton *profiles,*lock,*create,*check,*files;
    QLabel *tableHint,*drift,*pointsTitle,*originalLabel;
    QAction *exportDraft,*open,*capture,*details;
    QProcess reader;
    QTimer timeout;
    bool dirty()const{return doc.loaded && doc.draft!=saved;}
    void refresh(){
        const bool ready=doc.loaded && !reading;
        const bool editable=ready&&!current.locked&&!doc.reference;
        bool repeat=false;
        int changed=0;
        QSignalBlocker guard(table);
        table->setUpdatesEnabled(false);
        pointsTitle->setText(doc.windows()?"7 GCC points":"15 points");
        originalLabel->setText(doc.windows()?"┄  Windows import":"┄  Original");
        for(int i=0;i<N;i++){
            table->setRowHidden(i,i>=doc.rows());
            if(i>=doc.rows())continue;
            const auto p=doc.draft[i],o=doc.resetTable()[i];
            const bool diff=p!=o;
            if(diff)changed++;
            bool duplicate=doc.loaded && ((i && p.c==doc.draft[i-1].c) || (i+1<doc.rows() && p.c==doc.draft[i+1].c));
            repeat|=duplicate;
            auto shift=diff?difference(p.c-o.c)+" / "+difference(p.raw-o.raw):"—";
            auto desc=QString("Point %1   ·   Original %2 °C / %3 raw   ·   Change %4").arg(i+1).arg(o.c).arg(o.raw).arg(shift);
            if(duplicate)desc+="\nRepeated temperature. Replay uses the higher request at this step.";
            for(int j=0;j<4;j++){
                auto item=table->item(i,j);
                if(!doc.loaded){item->setText("—");continue;}
                if(j==3)item->setText(shift);
                else item->setData(Qt::EditRole,j==0?i+1:j==1?p.c:p.raw);
                item->setForeground(duplicate && j==1?warn:diff?teal:j==0||j==3?muted:textColor);
                item->setToolTip(desc);
            }
        }
        if(table->currentRow()!=selected)table->setCurrentCell(selected,1);
        table->setUpdatesEnabled(true);
        point->setText(QString("Point %1").arg(selected+1));
        point->setVisible(doc.loaded);temperature->setVisible(doc.loaded);duty->setVisible(doc.loaded);
        QSignalBlocker blockC(temperature),blockD(duty);
        if(doc.loaded){
            const auto [lo,hi]=doc.limits(selected);
            temperature->setRange(lo.c,hi.c);
            duty->setRange(lo.raw,hi.raw);
            temperature->setToolTip(QString("Allowed here   %1 – %2 °C").arg(lo.c).arg(hi.c));
            duty->setToolTip(QString("Allowed here   %1 – %2 raw").arg(lo.raw).arg(hi.raw));
            if(doc.reference){
                temperature->setToolTip("Original Windows GCC value");
                duty->setToolTip("Raw Windows GCC request");
            }
            temperature->setValue(doc.draft[selected].c);duty->setValue(doc.draft[selected].raw);
            auto o=doc.resetTable()[selected];
            caption->setText(QString("Original    %1 °C   /   %2 raw").arg(o.c).arg(o.raw));
            const auto p=doc.payload();
            const auto c=p["controller"].toObject();
            auto date=QDateTime::fromString(p["captured_at"].toString(),Qt::ISODate);
            const auto mode=p["schema"]=="aorus-desk.firmware.v1"?QString("Legacy snapshot"):c["mode"].toString();
            status->setText(QString("FF2   ·   %1   ·   %2").arg(mode,date.toLocalTime().toString("dd MMM, HH:mm")));
            if(p["identity"]["kernel"]=="test-kernel")status->setText("Synthetic example   ·   Offline only");
            status->setToolTip("Saved snapshot   ·   "+doc.baseline["sha256"].toString());
            QString shortName=doc.isDraft?QFileInfo(doc.source).fileName():"Saved snapshot";
            if(current.exists())shortName=current.title()+(current.id==startup?"   ·   Default":"")+
                (current.locked?"   ·   Locked":"");
            if(!current.exists() && p["identity"]["kernel"]=="test-kernel")shortName="Demo curve";
            fileLabel->setText((dirty()?"●  ":"")+fontMetrics().elidedText(shortName,Qt::ElideMiddle,255));
            fileLabel->setToolTip(doc.source);
        }else{
            status->setText("No verified snapshot");caption->clear();
            fileLabel->setText("Waiting for a curve");
        }
        if(reading)status->setText("Checking two firmware reads…");
        note->setText(!doc.loaded?"Choose Files → Open example or open a saved curve. Fan editing stays offline.":
                      doc.windows()?"Point 7 fills slots 7–15. Replay compares the draft with the saved FF2 table.":
                      repeat?"Repeated temperatures    ·    Review the highlighted points.":
                             "Original points from 80 °C can only move earlier or higher.");
        note->setStyleSheet("color:"+col(repeat?warn:muted));
        count->setText(QString("%1 changed").arg(changed));
        capture->setEnabled(!reading&&!dragging&&deskplatform::hasDriver());open->setEnabled(!reading&&!dragging);
        profiles->setEnabled(!reading&&!dragging);files->setEnabled(!reading&&!dragging);
        exportDraft->setEnabled(ready&&!dragging);
        create->setEnabled(ready&&!dragging);
        create->setText(current.exists()?"Save as…":"New profile…");
        lock->setVisible(current.exists());lock->setEnabled(ready&&!dragging);
        lock->setText(current.locked?"Unlock…":dirty()?"Save && lock":"Lock edits");
        lock->setToolTip("Protect this profile from changes in Desk. The firmware remains in control.");
        save->setText(current.exists()?"Save version":"Save draft…");
        table->setEnabled(ready);graph->setEnabled(editable);
        table->setEditTriggers(editable?QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed|QAbstractItemView::AnyKeyPressed:
            QAbstractItemView::NoEditTriggers);
        tableHint->setText(current.locked?"Locked   ·   Unlock or save a copy.":doc.reference?"Save a copy to edit this import.":"Double-click °C or Raw to edit.");
        details->setEnabled(ready&&!dragging);replay->setEnabled(ready&&!dragging);
        check->setEnabled(ready&&!dragging);
        save->setEnabled(editable&&!dragging&&(!current.exists()||dirty()));
        temperature->setEnabled(editable&&!dragging);duty->setEnabled(editable&&!dragging);
        undo->setEnabled(editable&&!dragging&&!past.isEmpty());redo->setEnabled(editable&&!dragging&&!future.isEmpty());
        reset->setText(doc.windows()?"Reset to GCC":"Reset draft");
        reset->setEnabled(editable&&!dragging&&changed);graph->update();
        showWatch();
    }
    void showWatch(){
        drift->setText(watch.reason.isEmpty()?"Offline only   ·   Firmware controls the fans":watch.reason+"   ·   Recheck");
        drift->setStyleSheet("color:"+col(watch.reason.isEmpty()?teal:warn));
        drift->setToolTip(watch.description());
    }
    void remember(const Table& from){
        if(doc.draft==from)return;
        if(past.size()>=256)past.removeFirst();
        past.append(from);future.clear();
    }
    void edit(Point pt){
        if(!doc.loaded || reading || current.locked || doc.reference)return;
        auto prior=doc.draft;
        doc.setPoint(selected,pt);
        if(!dragging)remember(prior);
        refresh();
    }
    void adopt(Document next,Version profile={}){
        current=profile;
        if(current.exists())library.remember(current);
        doc=std::move(next);saved=doc.draft;
        selected=doc.windows()?3:7;past.clear();future.clear();refresh();
    }
    void resumeSelection(){
        startup=library.defaultId();
        auto id=startup.isEmpty()?library.selection():startup;
        if(id.isEmpty())return;
        Version recent;
        auto issue=library.load(id,recent);
        if(issue.isEmpty())adopt(recent.doc,recent);
        else{
            fileLabel->setText("Check profile history");
            fileLabel->setToolTip(issue);
        }
    }
    void loadLatest(){
        auto list=QDir(snapshots()).entryInfoList({"AORUS-*.json"},QDir::Files|QDir::NoSymLinks,QDir::Time);
        Document next;
        int skipped=0;
        for(auto& f:list){
            if(next.open(f.absoluteFilePath()).isEmpty() && !next.isDraft){
                if(!legacy(next))watch.reset(next,true);
                adopt(next);break;
            }
            skipped++;
        }
        if(!doc.loaded)refresh();
        if(skipped)fileLabel->setText(QString("%1 invalid snapshot(s) skipped").arg(skipped));
    }
    void warning(QString msg){
        QMessageBox dlg(QMessageBox::Warning,"Fan curve",{},QMessageBox::Ok,this);
        dlg.setTextFormat(Qt::PlainText);dlg.setText(msg);dlg.exec();
    }
    bool saveDraft(){
        if(!doc.loaded || !doc.valid())return false;
        if(!QDir().mkpath(drafts())){warning("Could not create the Curve drafts folder.");return false;}
        auto path=QFileDialog::getSaveFileName(this,"Save a new offline draft",drafts()+"Draft-"+stamp()+".json",
                                    "Desk curve (*.json)",nullptr,QFileDialog::DontConfirmOverwrite);
        if(path.isEmpty())return false;
        if(!path.endsWith(".json",Qt::CaseInsensitive))path+=".json";
        auto failure=writeNew(path,doc.draftFile(),false);
        if(!failure.isEmpty()){warning(failure);return false;}
        if(!current.exists()){saved=doc.draft;doc.source=path;doc.isDraft=true;refresh();}
        return true;
    }
    bool commit(Change action){
        Version next;
        auto issue=library.commit(doc,current,action,next);
        if(!issue.isEmpty()){warning(issue);return false;}
        int i=selected;adopt(next.doc,next);selected=i;refresh();return true;
    }
    bool saveChanges(){return current.exists()?commit(Change::Save):saveDraft();}
    void newProfile(const Document& from,QString suggested={}){
        if(!from.loaded)return;
        QDialog dlg(this);dlg.setWindowTitle("Save an offline profile");dlg.resize(435,205);
        auto v=new QVBoxLayout(&dlg);v->setContentsMargins(22,18,22,18);v->setSpacing(12);
        v->addWidget(label("Profile name",12,textColor,true));
        auto name=new QComboBox;name->setEditable(true);name->addItems({"Quiet","Balanced","Development","Gaming"});
        name->setEditText(suggested);name->lineEdit()->setMaxLength(48);name->setInsertPolicy(QComboBox::NoInsert);v->addWidget(name);
        auto protect=new QCheckBox("Lock edits in Desk");v->addWidget(protect);
        v->addWidget(paragraph("Names are suggestions only. All 15 points and the original snapshot are copied unchanged."));
        auto actions=new QDialogButtonBox(QDialogButtonBox::Cancel|QDialogButtonBox::Save);v->addWidget(actions);
        connect(actions,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
        connect(actions,&QDialogButtonBox::accepted,&dlg,[&]{
            Version next;auto issue=library.commit(from,{},Change::Create,next,name->currentText(),protect->isChecked());
            if(!issue.isEmpty()){QMessageBox::warning(&dlg,"Profile",issue);return;}
            adopt(next.doc,next);dlg.accept();
        });
        name->setFocus();name->lineEdit()->selectAll();dlg.exec();
    }
    void showLibrary(){
        if(reading||dragging)return;
        LibraryDialog dlg(this,library,current,doc.loaded);
        int action=dlg.exec();
        startup=library.defaultId();refresh();
        if(action==LibraryDialog::New){newProfile(doc);return;}
        if(action==QDialog::Rejected || !dlg.selected.exists())return;
        if(!confirmChanges())return;
        if(action==LibraryDialog::Copy){newProfile(dlg.selected.doc,dlg.selected.name.left(41)+" copy");return;}
        Version next;QString issue;
        if(action==LibraryDialog::Open)issue=library.load(dlg.latest.id,next);
        else if(action==LibraryDialog::Restore){
            if(QMessageBox::question(this,"Restore a version",QString("Copy v%1 into a new version of %2? Earlier versions are kept.")
                .arg(dlg.selected.number).arg(dlg.latest.name),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
            issue=library.commit(dlg.selected.doc,dlg.latest,Change::Restore,next,{},false,dlg.selected.number);
        }else return;
        if(!issue.isEmpty()){warning(issue);return;}
        adopt(next.doc,next);
    }
    void changeLock(){
        if(!current.exists() || reading || dragging)return;
        if(current.locked && QMessageBox::question(this,"Unlock profile","Allow editing this profile? The locked version stays in history.",
            QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
        commit(current.locked?Change::Unlock:Change::Lock);
    }
    void openFile(){
        auto path=QFileDialog::getOpenFileName(this,"Open snapshot or draft",home(),"Desk curve (*.json)");
        if(path.isEmpty())return;
        Document next;
        auto error=next.open(path);
        if(!error.isEmpty()){warning(error);return;}
        if(confirmChanges())adopt(next);
    }
    void takeSnapshot(){
        if(reading || !confirmChanges())return;
        reading=true;refresh();
        timeout.start(15000);
        reader.start("/usr/bin/python3",{"-I","-B",assets()+"telemetry.py","--snapshot"});
    }
    void received(int rc,QProcess::ExitStatus exit){
        timeout.stop();reading=false;refresh();
        auto bytes=reader.readAllStandardOutput();
        auto err=QString::fromUtf8(reader.readAllStandardError()).trimmed();
        if(rc || exit!=QProcess::NormalExit){
            watch.reason="Capture failed";showWatch();
            warning(err.isEmpty()?"The snapshot was interrupted. The current draft is unchanged.":err.left(400));
            return;
        }
        auto file=QJsonDocument::fromJson(bytes).object();
        auto path=snapshots()+"AORUS-"+stamp()+"-"+file["sha256"].toString().left(8)+".json";
        Document next;
        auto issue=next.decode(file,path);
        if(!issue.isEmpty() || next.isDraft || legacy(next)){
            watch.reason="Invalid capture";showWatch();
            warning(issue.isEmpty()?"Expected a corrected firmware snapshot.":issue);return;
        }
        if(!QDir().mkpath(snapshots())){warning("Could not create the Firmware snapshots folder.");return;}
        auto failure=writeNew(path,file,true);
        if(!failure.isEmpty()){warning(failure);return;}
        watch.reset(next);adopt(next);
        fileLabel->setText("Snapshot saved   ·   Two reads match");
    }
    void showDetails(){
        QDialog dlg(this);dlg.setWindowTitle("Original firmware snapshot");dlg.resize(710,570);
        auto v=new QVBoxLayout(&dlg);v->setContentsMargins(21,19,21,17);v->setSpacing(12);
        const auto body=doc.payload(),state=body["controller"].toObject();
        v->addWidget(label("FF2 curve editor    /    Offline",14,textColor,true));
        bool legacy=body["schema"]=="aorus-desk.firmware.v1";
        v->addWidget(label(QString("%1   ·   FAN1 field %2 raw   ·   Charge mode %3   ·   Reported limit %4%")
            .arg(legacy?QString("Legacy"):state["mode"].toString()).arg(state[legacy?"auto_parameter_raw":"fan1_raw"].toInt())
            .arg(state["charge_mode"].toInt()).arg(state["charge_limit"].toInt()),10,textColor));
        v->addWidget(label("Two matching reads    ·    SHA-256 verified    ·    Historical snapshot",10,teal,true));
        auto advisory=label(legacy?"2.1.0 misidentified Auto and PWM 2. Use the original points for offline comparison only.":
                                   "Raw flags describe a reported state. The exact cooling submode remains unverified.",9,warn);
        advisory->setWordWrap(true);v->addWidget(advisory);
        auto location=label(doc.source,9,muted);location->setWordWrap(true);
        location->setTextInteractionFlags(Qt::TextSelectableByMouse);v->addWidget(location);
        auto original=new QPlainTextEdit;original->setReadOnly(true);
        original->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        original->setPlainText(QString::fromUtf8(QJsonDocument(doc.baseline).toJson()));v->addWidget(original,1);
        auto h=new QHBoxLayout;v->addLayout(h);
        auto folder=button("Show folder"),close=button("Close");
        h->addWidget(folder);h->addStretch();h->addWidget(close);
        connect(folder,&QPushButton::clicked,&dlg,[this]{QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(doc.source).absolutePath()));});
        connect(close,&QPushButton::clicked,&dlg,&QDialog::accept);dlg.exec();
    }
public:
    deskTray::Reference observe(const QJsonObject& s,bool stale){
        watch.inspect(s,stale);showWatch();return watch.trayReference(s);
    }
    void presentLibrary(){if(!QApplication::activeModalWidget())showLibrary();}
    void showReview(){
        if(!doc.loaded || reading || dragging || QApplication::activeModalWidget())return;
        CheckDialog dlg(this,doc,watch);dlg.exec();showWatch();
    }
    bool confirmChanges(){
        if(!dirty())return true;
        auto answer=QMessageBox::question(this,"Save offline draft?","Save your curve edits before leaving this draft?",
                    QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel);
        return answer==QMessageBox::Discard || (answer==QMessageBox::Save && saveChanges());
    }
    bool eventFilter(QObject* obj,QEvent *event)override{
        if(obj==window() && event->type()==QEvent::Close && !confirmChanges()){
            event->ignore();return true;
        }
        return QWidget::eventFilter(obj,event);
    }
    explicit Page(std::function<QList<QJsonObject>()> recent):samples(std::move(recent)){
        auto main=new QVBoxLayout(this);main->setContentsMargins(0,14,0,0);main->setSpacing(12);
        auto header=new QHBoxLayout;main->addLayout(header);header->setSpacing(9);
        fileLabel=label("",11,textColor,true);fileLabel->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        header->addWidget(fileLabel,1);
        profiles=button("Profiles…");lock=button("Lock edits");create=button("New profile…");
        files=button("Files");auto menu=new QMenu(files);files->setMenu(menu);
        details=menu->addAction("Snapshot info",this,&Page::showDetails);
        capture=menu->addAction("Capture snapshot",this,&Page::takeSnapshot);
        menu->addAction("Open example",this,[this]{
            if(reading||dragging)return;
            Document sample;
            auto error=sample.open(assets()+"Examples/demo.json");
            if(!error.isEmpty()){warning("Run build.sh to generate the offline example.");return;}
            if(confirmChanges())adopt(sample);
        });
        menu->addSeparator();
        open=menu->addAction("Open…",this,&Page::openFile);
        open->setShortcut(QKeySequence::Open);open->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        addAction(open);save=button("Save draft…",true);
        exportDraft=menu->addAction("Export draft…",this,[this]{saveDraft();});
        capture->setToolTip("Select each read index, read the table and status twice, then save an offline snapshot.");
        open->setToolTip("Open a saved firmware snapshot or offline draft.");
        for(auto b:{files,profiles,create,lock,save})header->addWidget(b);
        auto body=new QHBoxLayout;body->setSpacing(13);main->addLayout(body,1);
        auto left=new QVBoxLayout;auto right=new QVBoxLayout;body->addLayout(left,5);body->addLayout(right,3);
        auto panel=cooling::panel(left,1);auto legend=new QHBoxLayout;panel->addLayout(legend);
        legend->addWidget(label("Shared curve",12,textColor,true));
        legend->addWidget(label("  Raw duty",9,muted));legend->addStretch();
        originalLabel=label("┄  Original",10,blue,true);legend->addWidget(originalLabel);legend->addSpacing(7);
        legend->addWidget(label("●  Draft",10,teal,true));
        graph=new Plot(doc,selected);panel->addWidget(graph,1);panel->addWidget(line());
        auto editRow=new QHBoxLayout;panel->addLayout(editRow);panel->addSpacing(1);
        editRow->setContentsMargins(0,5,0,4);point=label("",10,textColor,true);editRow->addWidget(point);
        temperature=new QSpinBox;duty=new QSpinBox;temperature->setSuffix(" °C");duty->setSuffix(" raw");
        temperature->setAccessibleName("Temperature in degrees Celsius");duty->setAccessibleName("Raw duty");
        for(auto spin:{temperature,duty}){
            spin->setMinimumSize(88,31);spin->setAlignment(Qt::AlignCenter);
            spin->setKeyboardTracking(false);spin->setAccelerated(true);editRow->addWidget(spin);
        }
        editRow->addStretch();caption=label("",9,muted);editRow->addWidget(caption);
        note=label("",9,muted);note->setWordWrap(true);panel->addWidget(note);
        panel->addSpacing(6);auto actions=new QHBoxLayout;panel->addLayout(actions);
        undo=button("Undo");redo=button("Redo");reset=button("Reset draft");replay=button("Replay…");
        for(auto b:{undo,redo,reset})actions->addWidget(b);
        actions->addStretch();actions->addWidget(replay);
        check=button("Check for hardware use",true);actions->addWidget(check);
        auto values=cooling::panel(right,1);auto title=new QHBoxLayout;values->addLayout(title);
        pointsTitle=label("15 points",12,textColor,true);title->addWidget(pointsTitle);title->addStretch();
        count=label("",9,teal,true);title->addWidget(count);
        table=new QTableWidget(N,4);
        table->setItemDelegate(new Numbers(table,doc));
        table->setHorizontalHeaderLabels({"#","°C","Raw","Δ °C / raw"});
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Fixed);table->setColumnWidth(0,33);
        table->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Fixed);table->setColumnWidth(3,99);
        table->horizontalHeader()->setMinimumSectionSize(26);table->horizontalHeader()->setHighlightSections(false);
        auto vh=table->verticalHeader();vh->hide();vh->setMinimumSectionSize(20);vh->setSectionResizeMode(QHeaderView::Stretch);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setShowGrid(false);table->setFrameShape(QFrame::NoFrame);table->setMinimumWidth(247);
        table->setStyleSheet(QString("QTableWidget {background:%1;outline:none;} QHeaderView::section {color:%2;"
                    "background:%1;padding:5px 0;border:none;border-bottom:1px solid %3; font-size:9pt;}"
                    "QTableWidget::item:selected {background:%4;color:%5;font-weight:600;}")
                    .arg(col(boxColor),col(muted),col(lineColor),col(subtle),col(teal)));
        for(int i=0;i<N;i++)for(int j=0;j<4;j++){
            auto item=new QTableWidgetItem;item->setTextAlignment(Qt::AlignCenter);
            if(j==0 || j==3)item->setFlags(item->flags()&~Qt::ItemIsEditable);
            table->setItem(i,j,item);
        }
        values->addWidget(table,1);tableHint=label("",9,muted);values->addWidget(tableHint);
        auto bottom=new QHBoxLayout;main->addLayout(bottom);
        status=label("",9,muted);bottom->addWidget(status);bottom->addStretch();
        drift=label("",9,teal,true);bottom->addWidget(drift);
        graph->begin=[this](int i){if(current.locked || doc.reference || reading)return;selected=i;before=doc.draft;dragging=true;refresh();};
        graph->change=[this](Point p){edit(p);};
        graph->finish=[this]{if(!dragging)return;dragging=false;remember(before);refresh();};
        connect(table,&QTableWidget::currentCellChanged,this,[this](int row,int,int,int){
            if(row>=0 && row<doc.rows() && !dragging){selected=row;refresh();}
        });
        connect(table,&QTableWidget::cellChanged,this,[this](int row,int column){
            if(column!=1 && column!=2)return;
            if(current.locked || doc.reference || row<0 || row>=doc.rows()){refresh();return;}
            selected=row;auto p=doc.draft[row];auto value=table->item(row,column)->data(Qt::EditRole).toInt();
            if(column==1)p.c=value;else p.raw=value;
            edit(p);
        });
        connect(temperature,&QSpinBox::valueChanged,this,[this](int c){edit({c,doc.draft[selected].raw});});
        connect(duty,&QSpinBox::valueChanged,this,[this](int raw){edit({doc.draft[selected].c,raw});});
        connect(undo,&QPushButton::clicked,this,[this]{future.append(doc.draft);doc.draft=past.takeLast();refresh();});
        connect(redo,&QPushButton::clicked,this,[this]{past.append(doc.draft);doc.draft=future.takeLast();refresh();});
        connect(reset,&QPushButton::clicked,this,[this]{auto old=doc.draft;doc.draft=doc.resetTable();remember(old);refresh();});
        connect(replay,&QPushButton::clicked,this,[this]{ReplayDialog dialog(this,doc,samples());dialog.exec();});
        connect(save,&QPushButton::clicked,this,[this]{saveChanges();});
        connect(profiles,&QPushButton::clicked,this,&Page::showLibrary);
        connect(create,&QPushButton::clicked,this,[this]{newProfile(doc,current.exists()?current.name.left(41)+" copy":"");});
        connect(lock,&QPushButton::clicked,this,&Page::changeLock);
        connect(check,&QPushButton::clicked,this,&Page::showReview);
        connect(&reader,&QProcess::finished,this,&Page::received);
        connect(&reader,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){
            if(e!=QProcess::FailedToStart)return;
            reading=false;timeout.stop();refresh();warning("The read-only snapshot helper could not start.");
        });
        timeout.setSingleShot(true);
        connect(&timeout,&QTimer::timeout,this,[this]{reader.kill();});
        for(auto pair:{std::pair{QKeySequence::Undo,undo},std::pair{QKeySequence::Redo,redo},
                       std::pair{QKeySequence::Save,save}}){
            auto key=new QShortcut(QKeySequence(pair.first),this);key->setContext(Qt::WidgetWithChildrenShortcut);
            connect(key,&QShortcut::activated,pair.second,&QPushButton::click);
        }
        loadLatest();
#ifndef DESK_TEST
        resumeSelection();
#endif
    }
    ~Page()override{
        timeout.stop();reader.disconnect(this);
        if(reader.state()!=QProcess::NotRunning){reader.kill();reader.waitForFinished(600);}
    }
};
} // namespace curves
