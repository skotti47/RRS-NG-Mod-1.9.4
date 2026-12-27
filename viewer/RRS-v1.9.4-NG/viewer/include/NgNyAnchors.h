#pragma once
#include "NgNyCabGarland.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
namespace ngny {
// Optional exact bulb positions authored in the named holiday glTF only.
// Nothing is accepted from stock names; bounds/caps prevent unreasonable light.
inline bool readAnchors(const std::string& path,Rig& rig){
   if(!holidayModel(path))return false;
   QFile file(QString::fromUtf8(path.c_str()));
   if(!file.open(QIODevice::ReadOnly)||file.size()>32*1024*1024)return false;
   const auto doc=QJsonDocument::fromJson(file.readAll());
   auto a=doc.object().value("extras").toObject().value("NG_NY_CAB_GARLAND_ANCHORS").toArray();
   if(a.empty()||a.size()>128)return false;
   std::vector<Center> verified;
   for(auto item:a){
       auto o=item.toObject();auto xyz=o.value("xyz").toArray();auto ph=o.value("phase");
       if(xyz.size()!=3||!xyz[0].isDouble()||!xyz[1].isDouble()||!xyz[2].isDouble()||!ph.isDouble())return false;
       double x=xyz[0].toDouble(),y=xyz[1].toDouble(),z=xyz[2].toDouble(),p=ph.toDouble();
       if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)||std::abs(x)>3||std::abs(y)>6||std::abs(z)>18||p<0||p>3||p!=std::floor(p))return false;
       // Exact importer convention, shared with NgGlassRain::toVehicle.
       verified.push_back({{x,-z,y},unsigned(p)});
   }
   rig.centers=std::move(verified);return true;
}
}
