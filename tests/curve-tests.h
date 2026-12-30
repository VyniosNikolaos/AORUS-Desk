// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtTest/QTest>
namespace curves {
struct CurveTests{
    static void expect(bool ok,const char* msg){if(!ok)qFatal("Curve test failed: %s",msg);}
    #include "review-tests.h"
    static void run(QWidget& window,Page &page){
        auto& d=page.doc;
        expect(d.loaded && !d.isDraft && d.original==d.draft,"load pristine fixture");
        expect(page.table->viewport()->height()>=page.table->rowHeight(0)*15-15,"all rows fit");
        const auto actual=d.baseline;
        if(d.payload()["schema"]=="aorus-desk.firmware.v1")
            expect(page.status->text().contains("Legacy"),"legacy submode unverified");
        else expect(d.payload().value("controller").toObject().value("submode_verified")==false,"FF2 status only");
        Document legacy;
        expect(legacy.open(home()+"Firmware snapshots/AORUS-v1.json").isEmpty(),
               "legacy archive remains editable offline");
        if(d.payload()["schema"]=="aorus-desk.firmware.v2"){
            auto snap=d.payload();auto controller=snap["controller"].toObject();
            controller["submode_verified"]=true;snap["controller"]=controller;
            expect(!legacy.decode(seal(snap),"bad").isEmpty(),"reject false submode claim");
            controller["submode_verified"]=false;controller["flags"]=QJsonObject{};snap["controller"]=controller;
            expect(!legacy.decode(seal(snap),"bad").isEmpty(),"reject missing FF2 flags");
        }
        auto raw=actual["payload"]["controller"]["points"].toArray();
        expect(raw.size()==15 && raw==encodeTable(d.original),"exact raw order and round trip");
        window.grab().save("curve.png");
        expect(page.table->rowCount()==N,"full table");
        expect(!page.undo->isEnabled() && !page.reset->isEnabled(),"empty edit history");
        auto plot=page.graph;
        auto at=plot->at(d.original[7]).toPoint();
        auto to=plot->at({66,145}).toPoint();
        QTest::mousePress(plot,Qt::LeftButton,{},at);
        QTest::mouseMove(plot,plot->at({67,142}).toPoint());
        QTest::mouseMove(plot,to);
        QTest::mouseRelease(plot,Qt::LeftButton,{},to);
        expect(page.selected==7 && d.draft[7]==Point{66,145},"drag follows cursor");
        expect(page.past.size()==1 && page.dirty(),"drag creates one undo step");
        page.undo->click();
        expect(!page.dirty() && d.draft==d.original,"undo restores original");
        page.redo->click();
        expect(d.draft[7]==Point{66,145},"redo restores drag");
        QTest::keyClick(plot,Qt::Key_Up);
        expect(d.draft[7].raw==146,"keyboard step");
        page.table->setCurrentCell(5,2);
        page.duty->setValue(120);
        expect(d.draft[5].raw==120 && page.selected==5,"numeric edit");
        page.table->setCurrentCell(1,1);
        auto cell=page.table->currentItem();
        page.table->editItem(cell);
        auto box=page.table->findChild<QSpinBox*>();
        expect(box && box->isVisible(),"table editor");
        box->setValue(44);QTest::keyClick(box,Qt::Key_Return);QCoreApplication::processEvents();
        expect(d.draft[1].c==44,"table changes draft");
        expect(d.baseline==actual && d.original[1].c==50,"immutable original");
        window.grab().save("edited.png");
        QTimer::singleShot(0,[]{
            auto q=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            expect(q!=nullptr,"unsaved prompt");q->button(QMessageBox::Cancel)->click();
        });
        expect(!window.close() && window.isVisible() && page.dirty(),"cancel preserves unsaved draft");
        QTemporaryDir tmp;
        expect(tmp.isValid(),"temporary draft directory");
        auto dest=tmp.filePath("draft.json"),base=tmp.filePath("original.json");
        expect(writeNew(base,actual,true).isEmpty(),"archive read-only snapshot");
        expect(!(QFileInfo(base).permissions()&QFileDevice::WriteOwner),"original file permissions");
        expect(!writeNew(base,d.draftFile(),false).isEmpty(),"cannot overwrite original");
        expect(writeNew(dest,d.draftFile(),false).isEmpty(),"save draft");
        expect(!writeNew(dest,d.draftFile(),false).isEmpty(),"cannot overwrite earlier draft");
        Document reopened;
        expect(reopened.open(dest).isEmpty() && reopened.baseline==actual &&
               reopened.isDraft && reopened.draft==d.draft,"standalone draft round trip");
        Document check;
        expect(check.open(base).isEmpty() && check.baseline==actual,"unchanged original file");
        auto bad=d.draftFile();bad["sha256"]="tampered";
        expect(!reopened.decode(bad,"bad").isEmpty() && reopened.draft==d.draft,"reject checksum failure");
        auto body=d.draftFile()["payload"].toObject();
        auto corrupt=actual;corrupt["sha256"]="tampered";body["baseline"]=corrupt;
        expect(!reopened.decode(seal(body),"bad").isEmpty(),"check nested original");
        auto different=actual["payload"].toObject();auto id=different["identity"].toObject();
        id["bios_version"]="FF3";different["identity"]=id;
        expect(!reopened.decode(seal(different),"bad").isEmpty(),"reject changed firmware");
        different=actual["payload"].toObject();different["observations"]=QJsonArray{2,2};
        expect(!reopened.decode(seal(different),"bad").isEmpty(),"reject cached observation");
        body["baseline"]=actual;
        auto points=encodeTable(d.draft);
        for(int i=0;i<N;i++){
            auto incomplete=points;incomplete.removeAt(i);body["points"]=incomplete;
            expect(!reopened.decode(seal(body),"bad").isEmpty(),"reject missing row");
            auto damaged=points;auto row=damaged.at(i).toObject();row["raw"]=0;damaged[i]=row;
            body["points"]=damaged;
            expect(!reopened.decode(seal(body),"bad").isEmpty(),"reject inconsistent packed word");
        }
        auto t=d.draft;t[5].c=t[4].c-1;
        body["points"]=encodeTable(t);
        expect(!reopened.decode(seal(body),"bad").isEmpty(),"reject decreasing temperature");
        t=d.draft;t[7].raw=t[6].raw-1;expect(!guarded(t,d.original),"reject decreasing raw");
        t=d.original;t[0].raw=0;expect(!guarded(t,d.original),"reject new zero");
        t=d.original;t.back().raw=230;expect(!guarded(t,d.original),"reject high duty");
        t=d.original;t[11].raw--;body["points"]=encodeTable(t);
        expect(!reopened.decode(seal(body),"bad").isEmpty(),"protected hot end");
        t=d.original;t[6].c=t[5].c;
        expect(guarded(t,d.original) && estimate(t,t[5].c)==t[6].raw,"duplicate temperatures preserve higher raw");
        Replay r;
        for(auto s:{0,2,6,25,27}){
            QJsonObject row{{"boot_s",s},{"thermal",QJsonObject{{"package_c",62}}},{"gap",s==27}};
            r.append(row,d.original,d.draft);
        }
        expect(r.count==5 && r.gaps==2 && r.duration==6 && r.seconds[6]==6 &&
            r.totalNew/6==120 && r.totalOld/6==114,"time-weighted preview skips gaps");
        ReplayDialog sim(&page,d,page.samples());sim.show();
        sim.load(home()+"Examples/Short/Short example.jsonl");
        while(sim.tick.isActive())sim.batch();
        expect(sim.result.duration>0 && sim.result.count>=2,"recording replay");
        sim.grab().save("replay.png");sim.close();
        page.table->setCurrentCell(11,2);
        page.duty->setValue(0);page.temperature->setValue(100);
        expect(d.draft[11]==d.original[11],"hot-end limits");
        page.table->setCurrentCell(5,1);page.temperature->setValue(d.draft[4].c);
        expect(page.note->text().startsWith("Repeated"),"duplicate warning");
        page.reset->click();expect(!page.dirty() && d.draft==d.original,"reset");
        page.undo->click();expect(page.dirty(),"undo reset");
        page.reset->click();
        page.adopt({});
        expect(!page.save->isEnabled() && !page.replay->isEnabled(),"no baseline");
        window.grab().save("empty.png");page.loadLatest();
        reviewChecks(window,page,legacy);
        if(qEnvironmentVariableIsSet("DESK_READ_FF2")){
            page.capture->trigger();
            expect(page.reading && !page.table->isEnabled(),"locked during capture");
            QElapsedTimer wait;wait.start();
            while(page.reading && wait.elapsed()<19000)QTest::qWait(30);
            expect(!page.reading && page.doc.loaded && page.doc.baseline!=actual &&
                   page.doc.original==check.original && page.doc.payload()["matching_reads"].toBool(),"real snapshot");
            expect(QFileInfo::exists(page.doc.source),"real archive");
        }
        puts("Offline graph, table, history, file integrity, thermal guards, gap-aware replay and unsaved draft checks passed.");
    }
};
} // namespace curves
