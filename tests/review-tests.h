// SPDX-License-Identifier: GPL-3.0-only
// Included inside CurveTests. All new versions live in a disposable directory.
static void reviewChecks(QWidget& window,Page& page,Document example){
    Document baseline=page.doc;
    Watch originalWatch=page.watch;
    example.draft=Table{{{0,12},{30,24},{33,44},{36,63},{39,82},{42,102},{45,122},
        {48,143},{51,159},{54,183},{57,203},{60,222},{63,222},{66,222},{70,229}}};
    expect(guarded(example.draft,example.original),"legacy fixture passes editor");
    ReplayDialog playback(&page,example,{});
    playback.show();playback.load(home()+"Examples/Short/Short example.jsonl");
    while(playback.tick.isActive())playback.batch();
    auto& run=playback.result;
    expect(run.duration==300&&run.more==300&&run.less==0&&run.turnsOld>0&&run.atPeak>0&&
           run.comparison(example.original,example.draft)["draft_mean_raw"].toDouble()>190,"replay statistics");
    if(QFileInfo::exists(home()+"Examples/Long/Extended example.jsonl")){
        playback.load(home()+"Examples/Long/Extended example.jsonl");
        while(playback.tick.isActive())playback.batch();
        expect(run.duration>590&&run.count>298&&playback.exportReplay->isEnabled(),"second replay");
    }
    QCoreApplication::processEvents();playback.grab().save("workload.png");playback.close();
    Review none(baseline),blocked(example);
    expect(none.model.rows.isEmpty()&&none.model.forward.isEmpty()&&none.model.orders==0,"no operation");
    auto& m=blocked.model;
    expect(m.mixtures==32768&&m.orderedCount==12&&!m.possible()&&m.orders==0&&m.returns==0&&m.firstConflict==9,
           "10/11 conflict rejects both directions");
    expect(blocked.warnings.join(" ").contains("10 and 11")&&blocked.belowFrom==0&&blocked.hot,"risk details");
    auto one=baseline;one.draft[5].raw++;
    Review safeShape(one);
    expect(safeShape.model.possible()&&safeShape.model.orders==1&&safeShape.model.returns==1&&
        safeShape.model.forward==QList<int>{6}&&safeShape.model.reversible==2,"structural path both ways");
    expect(safeShape.json(one)["hardware_apply"]==false,"structure never grants permission");
    Table a{},b{};
    for(int k=0;k<N;k++){a[k]={k*5,10*k+10};b[k]={k*5,10*k+11};}
    Transition all(a,b);
    expect(all.orderedCount==32768 && all.reversible==32768 && all.orders==1307674368000LL&&all.returns==all.orders,
        "all 15 factorial paths fit without overflow");
    expect(fixtures().boundaries==120 && fixtures().rows.size()==169 && fixtures().passed==fixtures().rows.size(),
        "all simulated phase, point and fault checks");
    Watch w;w.reset(baseline,true);
    const auto proof=report(example,blocked,w);
    expect(verified(proof)&&proof["payload"]["hardware_apply"]==false &&proof["payload"]["selected_simulation"].isUndefined(),
        "report refuses blocked transition");
    const auto ok=report(one,safeShape,w);
    expect(ok["payload"]["selected_simulation"]["row_boundaries"]==8&&
        ok["payload"]["selected_simulation"]["passed"]==36&&ok["payload"]["hardware_apply"]==false,
        "one-point rehearsal still offline");
    Comparison diff(example,baseline);
    expect(diff.tableMatch()&&diff.draftRows.size()==15&&diff.unknown.contains("legacy mode"),"legacy only table");
    auto deviated=baseline;deviated.original[7].raw++;
    expect(Comparison(example,deviated).baselineRows==QList<int>{8},"point-by-point mismatch");
    if(!legacy(baseline)){
        const auto p=baseline.payload(),id=p["identity"].toObject(),c=p["controller"].toObject();
        auto sample=p["context"].toObject();
        sample["power_profile"]=sample["profile"].toString();
        sample["sensor_module"]=true;sample["snapshot_supported"]=true;sample["controller_age_s"]=1;
        sample["fan_flags"]=c["flags"];sample["fan1_raw"]=c["fan1_raw"];
        sample["charge_mode_raw"]=c["charge_mode_raw"];sample["charge_limit"]=c["charge_limit"];
        sample["kernel"]=id["kernel"];sample["ec_firmware_release"]=id["ec_firmware_release"];
        sample["model"]=id["product_name"];sample["bios"]=id["bios_version"];
        sample["driver_version"]=id["version"];sample["driver_srcversion"]=id["srcversion"];
        sample["boot_fingerprint"]=p["evidence"]["boot_fingerprint"];sample["suspends_since_boot"]=p["evidence"]["suspends"];
        sample["thermal"]=QJsonObject{{"rpm",sample["rpm"].toObject()},{"package_c",54}};
        w.inspect(sample,false);expect(w.reason.isEmpty(),"matching passive status");
        for(QString key:{"fan_flags","fan1_raw","charge_limit","model","kernel","ac_online","turbo_disabled",
                         "power_profile","driver_srcversion","thermal","controller_age_s","sensor_module"}){
            auto altered=sample;altered.remove(key);w.reset(baseline);w.inspect(altered,false);
            expect(!w.reason.isEmpty(),qPrintable("missing "+key));
            w.inspect(sample,false);expect(!w.reason.isEmpty(),"drift remains latched");
        }
        auto reference=baseline;auto body=p;
        body["evidence"]=QJsonObject{{"boot_fingerprint","fixture-boot"},{"suspends",0}};
        reference.baseline=seal(body);
        auto current=sample;current["boot_fingerprint"]="fixture-boot";current["suspends_since_boot"]=0;
        auto older=current;older["kernel"]="changed-kernel";
        w.reset(reference,true);w.inspect(older,false);
        const auto notice=w.trayReference(older);
        expect(!notice.attention&&notice.text.contains("kernel")&&!w.reason.isEmpty(),"old kernel is advisory, review remains required");
        auto fresh=deskTray::format(older,false,"53 °C","No new throttling","Idle",notice);
        expect(!fresh.tooltip().contains("⚠")&&fresh.reference.contains("ⓘ"),"normal live temperature separated from reference");
        older["throttle_ms"]=2;
        auto limited=deskTray::format(older,false,"53 °C","2 ms","Idle",notice);
        expect(limited.thermal.contains("⚠")&&!limited.readings.contains("⚠"),"thermal event clearly labelled");
        expect(deskTray::format(older,true,"53 °C","2 ms","Idle",notice).readings.contains("stale"),"stale temperature suppressed");
        older.remove("thermal");expect(w.trayReference(older).attention,"missing RPM takes priority");
        older=current;older["boot_fingerprint"]="other-boot";
        w.reset(reference,true);w.inspect(older,false);
        expect(!w.trayReference(older).attention&&w.trayReference(older).text.contains("boot"),"previous boot");
        older["driver_version"]="other";expect(w.trayReference(older).attention,"driver mismatch takes priority");
        older=current;older["suspends_since_boot"]=current.value("suspends_since_boot").toInt()+1;
        w.reset(reference,true);w.inspect(older,false);
        expect(!w.trayReference(older).attention&&w.trayReference(older).text.contains("resume"),"old suspend count");
        w.reset(baseline);w.inspect(sample,true);expect(!w.reason.isEmpty(),"stale");
        sample["gap"]=true;w.reset(baseline);w.inspect(sample,false);expect(!w.reason.isEmpty(),"gap");
    }
    w.reset(baseline,true);page.watch=w;
    QTemporaryDir library;expect(library.isValid(),"temporary profile root");
    ProfileStore previous=page.library;page.library=ProfileStore(library.path());auto& store=page.library;
    using Action=ProfileStore::Change;
    Version v,other,next;
    expect(!store.commit(example,{},Action::Create,other,"../escape").isEmpty(),"name guard");
    expect(store.commit(example,{},Action::Create,v,"Demo Alpha",true).isEmpty(),"lock on create");
    expect(!store.commit(baseline,{},Action::Create,other,"demo ALPHA").isEmpty(),"unique folded name");
    expect(!store.commit(example,v,Action::Save,other).isEmpty(),"locked store");
    auto changed=example;changed.draft[5].raw++;
    expect(!store.commit(changed,v,Action::Unlock,other).isEmpty(),"no edit during unlock");
    page.adopt(v.doc,v);QCoreApplication::processEvents();window.grab().save("locked.png");
    page.adopt(baseline);page.resumeSelection();
    expect(page.current.hash==v.hash&&page.doc.draft==example.draft,"resume locked profile");
    expect(store.selection()==v.id&&page.current.locked && !page.save->isEnabled()&&!page.reset->isEnabled()&&
        !page.graph->isEnabled()&&!page.duty->isEnabled()&&!page.temperature->isEnabled()&&
        page.table->editTriggers()==QAbstractItemView::NoEditTriggers,"editor and selection lock");
    page.edit({48,145});page.reset->click();page.duty->setValue(145);
    page.table->item(7,2)->setData(Qt::EditRole,145);
    QTest::keyClick(page.table,Qt::Key_S,Qt::ControlModifier);
    QTest::keyClick(page.table,Qt::Key_Z,Qt::ControlModifier);
    expect(!page.dirty()&&page.doc.draft==example.draft&&page.table->item(7,2)->text()=="143","locked input rejected");
    CheckDialog dlg(&page,page.doc,page.watch);
    dlg.show();QCoreApplication::processEvents();dlg.grab().save("review.png");
    for(int i:{1,2,3}){
        dlg.tabs->setCurrentIndex(i);QCoreApplication::processEvents();
        dlg.grab().save(i==1?"compare.png":i==2?"firmware.png":"lab.png");
    }
    expect(dlg.reader.state()==QProcess::NotRunning,"opening review stays offline");
    if(qEnvironmentVariableIsSet("DESK_COMPARE_FF2")){
        const auto initial=page.current.hash;
        dlg.compare->click();
        expect(!dlg.compare->isEnabled()&&!dlg.exportBtn->isEnabled(),"no retries during manual comparison");
        QElapsedTimer wait;wait.start();
        while(!dlg.compare->isEnabled()&&wait.elapsed()<18000)QTest::qWait(35);
        expect(dlg.compare->isEnabled() && !page.watch.historical && dlg.failure->isHidden()&&
            page.watch.seen.original==baseline.original&&page.watch.seen.baseline!=baseline.baseline,
            "two fresh readbacks");
        expect(page.current.hash==initial && page.current.locked && !page.dirty() &&
            page.doc.draft==example.draft&&page.doc.baseline==example.baseline,"comparison preserves draft and lock");
        Evidence evidence(page.doc,page.watch);
        expect(evidence.bracket&&evidence.session&&!evidence.module&&!evidence.baseline,"fresh observation and legacy source");
        for(int i:{0,1,2}){
            dlg.tabs->setCurrentIndex(i);QCoreApplication::processEvents();
            dlg.grab().save(i==0?"readiness-now.png":i==1?"points-now.png":"identity-now.png");
        }
        puts("Manual FF2 comparison preserved the draft, original and lock.");
    }
    dlg.close();
    expect(page.commit(Action::Unlock)&&page.current.number==2&&!page.current.locked,"unlock via version");
    expect(!store.commit(example,v,Action::Unlock,other).isEmpty(),"stale writer");
    page.table->setCurrentCell(5,2);page.duty->setValue(103);page.save->click();
    expect(!page.dirty() && page.current.number==3&&page.doc.draft[5].raw==103,"save v3");
    page.lock->click();expect(page.current.locked&&page.current.number==4,"lock via toolbar");
    expect(!store.commit(v.doc,page.current,Action::Restore,next,{},false,1).isEmpty(),"locked restore");
    expect(page.commit(Action::Unlock),"second unlock");
    expect(store.commit(v.doc,page.current,Action::Restore,next,{},false,1).isEmpty()&&next.number==6&&
        next.doc.draft==example.draft,"append restore");
    QList<Version> versions;
    expect(store.history(v.id,versions).isEmpty()&&versions.size()==6&&versions.at(2).doc.draft[5].raw==103,"history unchanged");
    expect(store.commit(baseline,{},Action::Create,other,"Demo Beta",true).isEmpty(),"second profile");
    expect(!store.setDefaultProfile(v).isEmpty(),"default rejects stale version");
    expect(store.setDefaultProfile(next).isEmpty(),"pin Demo Alpha");
    page.adopt(other.doc,other);page.resumeSelection();
    expect(page.current.hash==next.hash&&store.defaultId()==next.id,"pinned profile survives opening Demo Beta");
    LibraryDialog lib(&page,store,next,true);
    expect(lib.pin->isEnabled() && lib.pin->text()=="Use last opened","pin state");
    lib.pin->click();expect(store.defaultId().isEmpty(),"unpin through library");
    lib.pin->click();expect(store.defaultId()==next.id,"repin through library");
    lib.show();lib.versions->setCurrentCell(2,0);QCoreApplication::processEvents();
    expect(lib.selected.number==4&&lib.copy->isEnabled()&&lib.restore->isEnabled(),"select earlier version");
    expect(!lib.pin->isEnabled(),"past revisions cannot be pinned");
    lib.grab().save("profiles.png");lib.close();
    constexpr Table gccTable{{{24,0},{31,25},{37,52},{42,84},{48,125},{54,165},
        {62,215},{62,215},{62,215},{62,215},{62,215},{62,215},{62,215},{62,215},{62,215}}};
    Document gcc=baseline;
    gcc.gccOriginal=gccTable;
    gcc.draft=gccTable;gcc.isDraft=true;gcc.reference=true;
    expect(!guarded(gcc.draft,gcc.original),"GCC does not loosen ordinary editor limits");
    Version windows;
    expect(store.commit(gcc,{},Action::Create,windows,"windows",true).isEmpty(),"archive exact GCC reference");
    expect(store.defaultId()==next.id&&windows.locked&&windows.doc.reference,"keep default and reference lock");
    gcc.draft[1].raw++;
    expect(!gcc.decode(gcc.draftFile(),"modified").isEmpty(),"reject modified GCC reference");
    page.adopt(windows.doc,windows);page.table->setCurrentCell(0,2);
    expect(page.duty->value()==0&&!page.save->isEnabled()&&!page.reset->isEnabled()&&
           page.create->isEnabled()&&!page.lock->isHidden()&&page.replay->isEnabled(),"zero value and ordinary unlock controls");
    expect(estimate(page.doc.draft,62)==215&&estimate(page.doc.draft,85)==215,"GCC plateau");
    expect(page.commit(Action::Unlock)&&page.current.number==2&&page.doc.gccDraft&&
           !page.current.locked&&page.doc.draft==gccTable&&page.doc.original==baseline.original,"unlock exact Windows import");
    expect(page.duty->isEnabled()&&page.duty->minimum()==0&&page.graph->isEnabled()&&
           !page.table->isRowHidden(6)&&page.table->isRowHidden(7),"seven editable GCC anchors");
    page.duty->setValue(8);expect(page.doc.draft.front().raw==8&&page.dirty(),"edit zero");
    page.undo->click();expect(page.doc.draft.front().raw==0,"undo first duty");
    page.table->setCurrentCell(6,2);expect(page.duty->value()==215,"exact hot end");
    page.temperature->setValue(66);page.duty->setValue(210);
    for(int k=6;k<N;k++)expect(page.doc.draft[k]==Point{66,210},"linked tail");
    QTest::keyClick(page.graph,Qt::Key_Right);
    expect(page.doc.draft[14]==Point{67,210},"graph can raise repeated endpoint");
    page.table->setCurrentCell(3,2);
    page.table->currentItem()->setData(Qt::EditRole,95);
    expect(page.doc.draft[3].raw==95&&page.doc.valid()&&page.save->isEnabled(),"GCC table edit");
    page.save->click();
    Version editedGcc;
    expect(store.load(windows.id,editedGcc).isEmpty()&&editedGcc.number==3&&
           editedGcc.doc.draft[14]==Point{67,210}&&editedGcc.doc.draft[3].raw==95,"reopen edited GCC");
    Document roundtrip;
    expect(roundtrip.decode(editedGcc.doc.draftFile(),"portable").isEmpty()&&roundtrip.gccDraft&&
           roundtrip.draft==editedGcc.doc.draft,"roundtrip editable GCC");
    auto invalid=roundtrip;invalid.draft.back().raw++;
    expect(!invalid.valid()&&!roundtrip.decode(invalid.draftFile(),"broken").isEmpty(),"reject broken tail");
    invalid=roundtrip;invalid.draft[1].raw=0;
    expect(!invalid.valid(),"zero reserved for first point");
    expect(!store.commit(baseline,editedGcc,Action::Save,other).isEmpty(),"prevent format change");
    expect(store.commit(windows.doc,{},Action::Create,other,"Windows copy").isEmpty()&&
           other.doc.gccDraft&&!other.locked,"editable copy of import");
    page.reset->click();expect(page.doc.draft==gccTable&&page.dirty(),"reset to original GCC");
    page.undo->click();expect(page.doc.draft==editedGcc.doc.draft,"undo reset");
    Version restored;
    expect(store.commit(windows.doc,editedGcc,Action::Restore,restored,{},false,1).isEmpty()&&
           restored.doc.gccDraft&&restored.doc.draft==gccTable&&!restored.locked,"restore import as editable");
    expect(store.history(windows.id,versions).isEmpty()&&versions[0].hash==windows.hash&&
           versions[0].doc.reference&&versions.size()==4,"original retained");
    page.adopt(restored.doc,restored);QCoreApplication::processEvents();window.grab().save("windows.png");
    page.resumeSelection();expect(page.current.hash==next.hash,"windows keeps Demo Alpha as default");
    expect(!page.table->isRowHidden(14)&&page.doc.rows()==N,"ordinary 15 points restored");
    expect(QFile::rename(next.path,next.path+".away"),"hide last saved revision");
    expect(!store.history(v.id,versions).isEmpty()&&versions.size()==5,"detect silent downgrade");
    expect(QFile::rename(next.path+".away",next.path),"restore fixture");
    QFile broken(next.path);expect(broken.setPermissions(QFile::ReadOwner|QFile::WriteOwner)&&
        broken.open(QIODevice::WriteOnly|QIODevice::Truncate)&&broken.write("broken")==6,"simulate damaged file");
    broken.close();
    expect(!store.history(v.id,versions).isEmpty()&&versions.size()==5&&!store.load(v.id,next).isEmpty(),"prefix only");
    expect(!store.setDefaultProfile(versions.last()).isEmpty(),"refuse damaged default");
    expect(!store.commit(versions.last().doc,versions.last(),Action::Save,next).isEmpty(),"no append on corrupt history");
    page.library=previous;page.startup.clear();page.watch=originalWatch;page.adopt(baseline);
    puts("Editor default, version checks, pin, unpin and reopen checks passed.");
    puts("Profiles, locks, recovery, transition search, drift and 169 simulated checks passed.");
}
