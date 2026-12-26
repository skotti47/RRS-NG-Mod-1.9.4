#pragma once
// Known stock RRS 1.8 MSVCRT instrument modules mixed with UCRT Qt in NG.
// Keep original modules untouched; only redirect exact verified copies.
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QDir>
#include <mutex>
namespace ngdisplay {
struct Module { const char* key; const char* stock; const char* adapted; };
inline QByteArray sha256(const QString& path){QFile f(path);if(!f.open(QIODevice::ReadOnly))return {};QCryptographicHash h(QCryptographicHash::Sha256);if(!h.addData(&f))return {};return h.result().toHex();}
inline QString compatiblePath(const QString& original){
#ifdef _WIN32
 static const Module modules[]={
 {"ep1m/club-u-display.dll","b6b3e12b356b8898f1056d69c52de37e369ab70904145fd5f8e563b4fe0e3d4f","8722656ff9128c4fccf8b798d9d576c394db6f4928335b6ae48d394cd192e3eb"},
 {"ep1m/msud-display.dll","5738651c055189388a53563702572e58c2f04a12d89dd688027b14be34c72225","cdc6362fe2adbbced27734be7c15f7a1d4b961983e1e733a6157e77b5b724221"},
 {"ra3-head/blok-display.dll","0eb46d04c63fd39fe99455980b6e57ff4be4b925795c75cc0923b0c06efa36b7","888ee794042f2c37ea8c5b0fd7c807995899d3eb31cc0419e80e4742cd0d7e19"},
 {"ra3-head/destination-display.dll","94766c1d936ddef3af9f6381f4b839a4eec372cd987b957f1e126b95c149a426","4dfd020c1e317843272a12dc141cc113a45e1925ee351d3e7255348f83cae4c7"},
 {"ra3-head/mfdu-display.dll","9ac772f0dc2b48215ea2a34eb6b614079f4c11e78cc2bd7f4af01ddb72b8db88","223e4b19010b0d5b6f0d6f57471c33e1d2a11e877329caef401dcb9fa40d5826"}};
 const auto dll=original.endsWith(".dll",Qt::CaseInsensitive)?original:original+".dll";
 const QFileInfo f(dll);const QString key=f.dir().dirName().toLower()+"/"+f.fileName().toLower();
 const Module* match=nullptr;for(const auto& m:modules)if(key==QString::fromLatin1(m.key)){match=&m;break;}
 if(!match)return original; // Not a version we explicitly adapted; preserve stock discovery.
 static std::mutex mutex;static QHash<QString,QString> cache;
 std::lock_guard lock(mutex);const auto abs=f.absoluteFilePath();if(cache.contains(abs))return cache.value(abs);
 const auto originalHash=sha256(abs);QString result=original;
 if(originalHash==match->stock){
   const auto dir=QCoreApplication::applicationDirPath();const auto copy=dir+"/display-compat/"+key;
   if(sha256(copy)==match->adapted && sha256(dir+"/ngcrt.dll")=="dfa875031a14888515ddb88dd19d49eac5fe5b93ddfc4642e4ebd101240b2033")result=copy;
   else result.clear(); // Known incompatible module: never load it without verified adapter.
 }
 cache.insert(abs,result);return result;
#else
 return original;
#endif
}
}