// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "curve_data.h"

namespace curves {
// The library contains a chain of independent, sealed drafts for each profile.
// New versions are append-only. A lock is an editor preference, not access control.
struct Version {
    QString id,name,when,reason,hash,path;
    int number=0;
    bool locked=false;
    Document doc;
    bool exists() const { return number>0; }
    QString title() const { return name+"   ·   v"+QString::number(number); }
};

class ProfileStore {
    QDir root;
    static QString key(QString s){return s.normalized(QString::NormalizationForm_C).toCaseFolded();}
    static bool validId(const QString& id){
        return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces)==id;
    }
    static bool validName(const QString& name){
        if(name.isEmpty() || name!=name.simplified() || name.size()>48)return false;
        for(auto c:name)if(!c.isPrint() || c=='/' || c=='\\')return false;
        return true;
    }
    static QString numFile(int n){return QString("r%1.json").arg(n,8,10,QChar('0'));}
    QString prepare()const{
        if(QFileInfo(root.absolutePath()).isSymLink())return "The profile folder cannot be a symbolic link.";
        if(!root.exists() && !QDir().mkpath(root.absolutePath(),QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner))
            return "Cannot create the profile library.";
        return {};
    }
    QString readOne(const QString& id,int n,const QString& previous,Version& entry)const{
        const auto path=root.filePath(id+"/"+numFile(n));
        QFile f(path);
        if(QFileInfo(path).isSymLink() || !QFileInfo(path).isFile() ||
           !f.open(QIODevice::ReadOnly) || f.size()>524288)
            return "Cannot open revision "+QString::number(n)+".";
        const auto file=QJsonDocument::fromJson(f.readAll()).object();
        const auto p=file.value("payload").toObject();
        const auto name=p["name"].toString();
        if(!verified(file) || p["schema"]!="aorus-desk.profile.v1" || p["revision"].toInt(-1)!=n ||
           p["id"]!=id || !p["locked"].isBool() || !validName(name) ||
           !p["parent"].isString() || p["parent"].toString()!=previous ||
           !QDateTime::fromString(p["saved_at"].toString(),Qt::ISODate).isValid())
            return "Invalid profile history at revision "+QString::number(n)+".";
        Document d;
        auto issue=d.decode(p["draft"].toObject(),path);
        if(!issue.isEmpty() || !d.isDraft)return "Invalid draft in revision "+QString::number(n)+".";
        if(d.reference && (n!=1 || !p["locked"].toBool()))return "Invalid GCC reference.";
        entry={id,name,p["saved_at"].toString(),p["change"].toString(),file["sha256"].toString(),
               path,n,p["locked"].toBool(),d};
        return {};
    }
public:
    explicit ProfileStore(const QString& path):root(path){}
    QString folder()const{return root.absolutePath();}
    QStringList ids()const{
        QStringList result;
        for(const auto& id:root.entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks))
            if(validId(id))result<<id;
        return result;
    }
    // Return a verified prefix even if the latest file is corrupt. No implicit rollback.
    QString history(const QString& id,QList<Version>& out)const{
        out.clear();
        if(!validId(id) || QFileInfo(root.absolutePath()).isSymLink() || QFileInfo(root.filePath(id)).isSymLink())
            return "Invalid profile directory.";
        QDir dir(root.filePath(id));
        const auto names=dir.entryList({"r*.json"},QDir::Files,QDir::Name);
        if(names.isEmpty())return "No saved versions.";
        for(const auto& filename:names){
            const int n=out.size()+1;
            if(filename!=numFile(n))return "A version is missing from this history.";
            Version v;
            auto issue=readOne(id,n,out.isEmpty()?QString():out.last().hash,v);
            if(!issue.isEmpty())return issue;
            if(!out.isEmpty() && (v.name!=out.first().name || v.doc.baseline!=out.first().doc.baseline ||
                     v.doc.windows()!=out.first().doc.windows() || v.doc.gccOriginal!=out.first().doc.gccOriginal ||
                     (out.last().locked && (v.locked || out.last().doc.draft!=v.doc.draft))))
                return "The profile history is inconsistent.";
            out<<v;
        }
        // A chain alone cannot detect deletion of the most recent (possibly locked)
        // revision. Keep a separate latest hash. Either file failing is recoverable
        // only through an explicit copy, never an automatic downgrade.
        QFile tip(dir.filePath("latest"));
        if(QFileInfo(tip).isSymLink() || !QFileInfo(tip).isFile() || !tip.open(QIODevice::ReadOnly) ||
           tip.read(65)!=out.last().hash.toLatin1())
            return "The latest version is missing or unconfirmed.";
        return {};
    }
    QList<Version> list(QStringList& problems)const{
        QList<Version> result;
        for(const auto& id:ids()){
            QList<Version> chain;
            auto issue=history(id,chain);
            if(!issue.isEmpty())problems<<(chain.isEmpty()?id.left(8):chain.last().name)+"  ·  "+issue;
            if(!chain.isEmpty())result<<chain.last();
        }
        std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.when>b.when;});
        return result;
    }
    QString load(const QString& id,Version& out)const{
        QList<Version> chain;
        auto issue=history(id,chain);
        if(issue.isEmpty())out=chain.last();
        return issue;
    }
    enum class Change { Create, Save, Lock, Unlock, Restore };
    QString commit(Document draft,const Version& expected,Change action,
                   Version& result,QString name={},bool lockNew=false,int restore=0)const{
        if(!draft.loaded)return "No curve loaded.";
        if(!draft.valid())return "This curve cannot be stored.";
        // Unlock, restore or copy the exact import as a new editable version.
        // Never rewrite the evidence or label a modification as registry data.
        if(draft.reference && !(action==Change::Create && lockNew)){
            draft.reference=false;draft.gccDraft=true;
        }
        const auto exportFile=draft.draftFile();
        Document check;
        if(!check.decode(exportFile,{}).isEmpty() || draft.original!=check.original)
            return "The original snapshot or draft failed verification.";
        auto error=prepare();if(!error.isEmpty())return error;
        QLockFile guard(root.filePath(".save.lock"));
        if(!guard.tryLock(500))return "Another profile save is in progress. Try again.";
        Version next;
        if(action==Change::Create){
            next.name=name.simplified();
            if(!validName(next.name))return "Choose a name of 1–48 printable characters without slashes.";
            QStringList problems;
            for(const auto& item:list(problems))
                if(key(item.name)==key(next.name))return "That profile name is already in use.";
            next.id=QUuid::createUuid().toString(QUuid::WithoutBraces);
            next.number=1;next.locked=lockNew;next.reason=lockNew?"Created and locked":"Created";
            if(!root.mkdir(next.id,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner))
                return "Could not create a profile directory.";
        }else{
            QList<Version> versions;
            error=history(expected.id,versions);if(!error.isEmpty())return error;
            const auto& last=versions.last();
            if(last.doc.windows()!=draft.windows() || last.doc.gccOriginal!=draft.gccOriginal)return "This profile uses a different curve format.";
            if(expected.hash!=last.hash || expected.number!=last.number)
                return "The profile changed on disk. Reopen it before saving.";
            if(draft.baseline!=last.doc.baseline)return "This profile belongs to a different snapshot.";
            if(last.locked && action!=Change::Unlock)return "Unlock this profile before changing it.";
            if(action==Change::Unlock && (!last.locked || draft.draft!=last.doc.draft))
                return "Unlock requires the latest unchanged version.";
            if(action==Change::Restore && (restore<1 || restore>=last.number ||
                    draft.draft!=versions.at(restore-1).doc.draft))return "Select a verified earlier version.";
            next.id=last.id;next.name=last.name;next.number=last.number+1;
            next.locked=action==Change::Lock;
            next.reason=action==Change::Unlock?"Unlocked":action==Change::Lock?"Locked":
                action==Change::Restore?QString("Restored v%1").arg(restore):"Saved";
        }
        auto when=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
        QString previous=action==Change::Create?QStringLiteral(""):expected.hash;
        const auto file=seal({{"schema","aorus-desk.profile.v1"},{"id",next.id},{"name",next.name},
            {"revision",next.number},{"change",next.reason},{"locked",next.locked},{"saved_at",when},
            {"parent",previous},{"draft",exportFile}});
        const auto path=root.filePath(next.id+"/"+numFile(next.number));
        if(QFileInfo::exists(path) || QFileInfo(path).isSymLink())return "This revision already exists.";
        QSaveFile output(path);
        auto bytes=QJsonDocument(file).toJson();
        if(!output.open(QIODevice::WriteOnly) || !output.setPermissions(QFile::ReadOwner) ||
           output.write(bytes)!=bytes.size() || !output.commit())return "Could not commit the profile. Earlier versions are preserved.";
        Version readback;
        error=readOne(next.id,next.number,previous,readback);
        if(!error.isEmpty() || readback.hash!=file["sha256"].toString())return "The saved profile failed verification.";
        QSaveFile tip(root.filePath(next.id+"/latest"));
        if(!tip.open(QIODevice::WriteOnly) || !tip.setPermissions(QFile::ReadOwner|QFile::WriteOwner) ||
            tip.write(readback.hash.toLatin1())!=64 || !tip.commit())
            return "Could not confirm the latest version. Open Profiles to recover a copy.";
        result=readback;
        return {};
    }
    // The pinned default belongs to the editor only. Last-opened is tracked
    // independently so browsing profiles cannot change the startup choice.
    QString defaultId()const{
        QFile f(root.filePath("default"));
        QFileInfo info(f);
        if(!info.exists()&&!info.isSymLink())return {};
        if(info.isSymLink() || !info.isFile() || !f.open(QIODevice::ReadOnly))return "invalid";
        const auto id=QString::fromLatin1(f.read(37));
        return validId(id)||id.isEmpty()?id:QStringLiteral("invalid");
    }
    QString setDefaultProfile(const Version& v,bool pin=true)const{
        auto issue=prepare();if(!issue.isEmpty())return issue;
        QLockFile guard(root.filePath(".save.lock"));
        if(!guard.tryLock(500))return "Another profile save is in progress.";
        Version head;
        issue=load(v.id,head);if(!issue.isEmpty())return issue;
        if(head.hash!=v.hash)return "This profile changed. Reopen its history first.";
        if(!pin && defaultId()!=v.id)return "The startup choice changed. Reopen Profiles.";
        const auto bytes=pin?v.id.toLatin1():QByteArray();
        QSaveFile out(root.filePath("default"));
        if(!out.open(QIODevice::WriteOnly)||!out.setPermissions(QFile::ReadOwner|QFile::WriteOwner)||
           out.write(bytes)!=bytes.size()||!out.commit()||defaultId()!=QString::fromLatin1(bytes))
            return "Could not save the editor default.";
        return {};
    }
    void remember(const Version& v)const{
        if(!validId(v.id) || !prepare().isEmpty())return;
        QSaveFile file(root.filePath("selection"));
        const auto bytes=v.id.toLatin1();
        if(file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size())file.commit();
    }
    QString selection()const{
        QFile f(root.filePath("selection"));
        if(QFileInfo(f).isSymLink() || !QFileInfo(f).isFile() || !f.open(QIODevice::ReadOnly))return {};
        const auto id=QString::fromLatin1(f.read(37));
        return validId(id)?id:QString();
    }
};
} // namespace curves
