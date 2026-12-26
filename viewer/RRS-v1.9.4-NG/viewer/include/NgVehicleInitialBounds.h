#pragma once
#include "NgWeatherVisibility.h"
#include <QDir>
#include <QFile>
#include <QXmlStreamReader>
#include <unordered_map>
#include <string>
namespace ngvehiclebounds {
inline std::string normalized(std::string path){
    std::replace(path.begin(),path.end(),'\\','/');
    std::transform(path.begin(),path.end(),path.begin(),[](unsigned char c){return char(std::tolower(c));});return path;
}
inline bool knownStock(const std::string& original,const std::string& animations){
    if(animations!="freight"&&animations!="passcar")return false;
    const auto path=normalized(original);
    // Only the exact stock rolling component names verified against installed
    // vehicle configs, not arbitrary name prefixes or modded animation folders.
    constexpr const char* known[]={
    "cisterns/cistern_15-1443_1.gltf",
    "cisterns/cistern_15-1443_2.gltf",
    "cisterns/cistern_15-150_1.gltf",
    "cisterns/cistern_15-150_2.gltf",
    "cisterns/cistern_15-1500_1.gltf",
    "cisterns/cistern_15-1500_2.gltf",
    "cisterns/cistern_15-1547_1.gltf",
    "cisterns/cistern_15-1547_2.gltf",
    "cisterns/cistern_15-1547_3.gltf",
    "cisterns/cistern_15-1547_4.gltf",
    "cisterns/cistern_15-871.gltf",
    "cisterns/cistern_15-897.gltf",
    "cisterns/cistern_15-c863_1.gltf",
    "cisterns/cistern_15-c863_2.gltf",
    "dvuxetagki/61-4492_1.gltf",
    "dvuxetagki/61-4492_2.gltf",
    "dvuxetagki/61-4492_3.gltf",
    "frwag_hopper_1/fr_hopper-1.gltf",
    "gondolas/gondola_12-119.gltf",
    "gondolas/gondola_12-132_1.gltf",
    "gondolas/gondola_12-132_2.gltf",
    "gondolas/gondola_12-132_3.gltf",
    "gondolas/gondola_12-132_4.gltf",
    "gondolas/gondola_12-132.gltf",
    "gondolas/gondola_12-515_1.gltf",
    "gondolas/gondola_12-515_2.gltf",
    "gondolas/gondola_12-9766_1.gltf",
    "gondolas/gondola_12-9766_10.gltf",
    "gondolas/gondola_12-9766_2.gltf",
    "gondolas/gondola_12-9766_3.gltf",
    "gondolas/gondola_12-9766_4.gltf",
    "gondolas/gondola_12-9766_5.gltf",
    "gondolas/gondola_12-9766_6.gltf",
    "gondolas/gondola_12-9766_7.gltf",
    "gondolas/gondola_12-9766_8.gltf",
    "gondolas/gondola_12-9766_9.gltf",
    "imr_pass_rzd/pass_cupamm1.gltf",
    "imr_pass_rzd/pass_cupamm4.gltf",
    "imr_pass_rzd/pass_cupamm7.gltf",
    "imr_pass_rzd/pass_cupammbar1.gltf",
    "imr_pass_rzd/pass_restamm2.gltf",
    "imr_pass_rzd/pass_tvz_61-826-kvr.gltf",
    "imr_pass_rzd/pass_tvz_62-425_1.gltf",
    };
    for(const auto* raw:known){std::string q(raw);if(path==q||(path.size()>q.size()&&path[path.size()-q.size()-1]=='/'&&path.compare(path.size()-q.size(),q.size(),q)==0))return true;}
    return false;
}
inline bool rotationOnly(const std::string& directory){
    const QDir d(QString::fromUtf8(directory.c_str()));
    const auto files=d.entryInfoList(QStringList{"*.xml"},QDir::Files|QDir::Readable);
    if(files.empty()||files.size()>128)return false;
    for(const auto& info:files){
        QFile f(info.absoluteFilePath());if(!f.open(QIODevice::ReadOnly)||f.size()>256*1024)return false;
        QXmlStreamReader xml(&f);
        while(!xml.atEnd()){
            xml.readNext();
            // Actual Viewer custom transform code only supports rotation and
            // translation. Postmultiplied rotations preserve a conservative
            // sphere about the model node; any translation is unverified.
            if(xml.isStartElement()&&xml.name()==QStringLiteral("AnalogTranslation"))return false;
        }
        if(xml.hasError())return false;
    }
    return true;
}
inline double initialRadius(const std::string& filename,const std::string& animations,const std::string& animationsBase,double vehicleLength){
    if(!ngvisibility::finite(vehicleLength)||vehicleLength<=0.||vehicleLength>100.||!knownStock(filename,animations))return -1.;
    // Called on the initial main-thread scene construction only. Cached per
    // unique model and animation directory, not 454 repeated XML/GLTF parses.
    static thread_local std::unordered_map<std::string,bool> animCache;
    static thread_local std::unordered_map<std::string,double> radiusCache;
    const auto akey=animationsBase+animations;
    auto ai=animCache.find(akey);
    if(ai==animCache.end())ai=animCache.emplace(akey,rotationOnly(akey)).first;
    if(!ai->second)return -1.;
    auto ri=radiusCache.find(filename);
    if(ri==radiusCache.end())ri=radiusCache.emplace(filename,ngvisibility::staticRadius(filename)).first;
    const double measured=ri->second;
    const double limit=vehicleLength+12.;
    // Initial request only. Reject unknown accessor/node transforms, GLTF
    // animations, morphs, skin, missing metadata, oversized components.
    // Stock pager still replaces this sphere with actual loaded geometry.
    return ngvisibility::finite(measured)&&measured>0.&&measured<=limit?limit:-1.;
}
}