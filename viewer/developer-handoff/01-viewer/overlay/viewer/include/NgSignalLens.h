#pragma once
#include <vsg/all.h>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QUrl>
#include <QtEndian>
#include <cstring>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QXmlStreamReader>
#include <QStringList>
#include <QRegularExpression>
#include <array>
#include <vector>
#include <algorithm>
#include <cmath>

namespace ngsignal {
// Read only proven, flat, authored signal-lens nodes. A new/unknown mesh is
// intentionally omitted, not assigned an invented aspect or position.
struct Lens { int id=-1; vsg::dvec3 local{}, axis{}; vsg::vec3 color{}; float radius=0; float hoodDepth=0; };
struct Beam { vsg::dvec3 p{},dir{}; vsg::vec3 color{}; float radius=0; double d2=0; float hoodDepth=0; };
struct Beams { static constexpr size_t Max=24; std::array<Beam,Max> items{}; size_t count=0; };
inline vsg::dvec3 zup(vsg::dvec3 p){return {p.x,-p.z,p.y};}
inline bool vec(const QJsonArray& a,vsg::dvec3& p){
    if(a.size()!=3)return false;for(int k=0;k<3;++k){if(!a[k].isDouble())return false;p[k]=a[k].toDouble();if(!std::isfinite(p[k]))return false;}return true;
}
inline bool aspect(const QString& path,int& id,vsg::vec3& color){
    QFile f(path);if(!f.open(QIODevice::ReadOnly)||f.size()>65536)return false;
    QXmlStreamReader x(&f);bool material=false;id=-1;bool validColor=false;
    while(!x.atEnd()){x.readNext();if(x.isStartElement()){
        if(x.name()==QStringLiteral("MaterialAnimation"))material=true;
        else if(material&&(x.name()==QStringLiteral("FixedSignal")||x.name()==QStringLiteral("SignalID2")||x.name()==QStringLiteral("SignalID3")))return false;
        else if(material&&x.name()==QStringLiteral("SignalID")){bool ok=false;id=x.readElementText().toInt(&ok);if(!ok)id=-1;}
        else if(material&&x.name()==QStringLiteral("EmissionColor")){
            auto s=x.readElementText().simplified().split(' ');if(s.size()!=3)return false;
            validColor=true;for(int k=0;k<3;++k){bool ok=false;float v=s[k].toFloat(&ok);if(!ok||!std::isfinite(v)||v<0||v>1)return false;color[k]=v;}
        }
    }else if(x.isEndElement()&&x.name()==QStringLiteral("MaterialAnimation"))material=false;}
    return !x.hasError()&&validColor&&id>=0&&id<32&&vsg::length2(color)>.01f;
}
 // Actual flat authored head geometry for measured RM/MM/KM signals.
 // Read a bounded set of vertex positions only once per cached model, never use
 // a guessed hood length or reinterpret an unknown signal geometry.
inline int hoodFamily(const QString& model){
    const auto name=QFileInfo(model).fileName().toUpper();
    if(name.contains("_KM1_"))return 1;
    if(name.contains("_RM1_")||name.contains("_RM2_")||name.contains("_MM1_")||name.contains("_MM2_"))return 2;
    return 0;
}
inline std::vector<vsg::dvec3> hoodVertices(const QJsonObject& o,const QJsonArray& top,const QString& model){
    if(!hoodFamily(model))return {};
    const auto nodes=o.value("nodes").toArray(),meshes=o.value("meshes").toArray(),accessors=o.value("accessors").toArray(),views=o.value("bufferViews").toArray();
    const auto base=QFileInfo(model).absoluteDir();
    const auto canonical=QFileInfo(base.absolutePath()).canonicalFilePath();
    if(canonical.isEmpty())return {};
    std::vector<QByteArray> buffers;
    qint64 total=0;
    for(const auto& item:o.value("buffers").toArray()){
        const auto uri=QDir::cleanPath(QUrl::fromPercentEncoding(item.toObject().value("uri").toString().toUtf8()));
        if(uri.isEmpty()||QDir::isAbsolutePath(uri)||uri==".."||uri.startsWith("../")||uri.contains(':'))return {};
        const auto path=QFileInfo(base.filePath(uri)).canonicalFilePath();
        if(path.isEmpty()||!path.startsWith(canonical+"/",Qt::CaseInsensitive))return {};
        QFile data(path);if(!data.open(QIODevice::ReadOnly)||data.size()<=0||data.size()>8*1024*1024||total+data.size()>8*1024*1024)return {};
        total+=data.size();buffers.push_back(data.readAll());
    }
    std::vector<vsg::dvec3> out;
    for(const auto& ni:top){
        const int ni0=ni.toInt(-1);if(ni0<0||ni0>=nodes.size())continue;
        const auto n=nodes[ni0].toObject();
        if(n.value("name").toString().endsWith("_Lens")||n.contains("children")||n.contains("matrix"))continue;
        const int mi=n.value("mesh").toInt(-1);if(mi<0||mi>=meshes.size())continue;
        vsg::dvec3 t{},scale(1,1,1),v{};double w=1.;
        if(n.contains("translation")&&!vec(n.value("translation").toArray(),t))continue;
        if(n.contains("scale")&&!vec(n.value("scale").toArray(),scale))continue;
        if(n.contains("rotation")){
            auto q=n.value("rotation").toArray();if(q.size()!=4)continue;
            v={q[0].toDouble(),q[1].toDouble(),q[2].toDouble()};w=q[3].toDouble();
            if(std::abs(vsg::length2(v)+w*w-1.)>.005)continue;
        }
        for(const auto& pv:meshes[mi].toObject().value("primitives").toArray()){
            const int ai=pv.toObject().value("attributes").toObject().value("POSITION").toInt(-1);if(ai<0||ai>=accessors.size())continue;
            const auto a=accessors[ai].toObject();const int vi=a.value("bufferView").toInt(-1);
            if(a.value("componentType").toInt()!=5126||a.value("type").toString()!="VEC3"||vi<0||vi>=views.size())continue;
            const auto view=views[vi].toObject();const int bi=view.value("buffer").toInt(-1),count=a.value("count").toInt(-1),stride=view.value("byteStride").toInt(12);
            const qint64 start=qint64(view.value("byteOffset").toInt(0))+a.value("byteOffset").toInt(0);
            if(bi<0||size_t(bi)>=buffers.size()||count<=0||count>120000||stride<12||stride>256||start<0||
               start+qint64(count-1)*stride+12>buffers[size_t(bi)].size()||out.size()+size_t(count)>240000)continue;
            const auto* bytes=reinterpret_cast<const uchar*>(buffers[size_t(bi)].constData());
            for(int j=0;j<count;++j){
                vsg::dvec3 p;
                for(int k=0;k<3;++k){const auto bits=qFromLittleEndian<quint32>(bytes+start+qint64(j)*stride+4*k);float f=0;std::memcpy(&f,&bits,4);p[k]=f*scale[k];}
                if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z))continue;
                out.push_back(t+p+2.*vsg::cross(v,vsg::cross(v,p)+w*p));
            }
        }
    }
    return out;
}
inline float measuredHood(const std::vector<vsg::dvec3>& points,vsg::dvec3 face,vsg::dvec3 axis,float radius,int family){
    if(!family||radius<=0)return 0;
    double extent=0;size_t hits=0;
    const double radialLimit=radius*1.72;
    for(const auto& p:points){
        const auto v=p-face;
        const double along=vsg::dot(v,axis);
        if(along<.04||along>1.0||vsg::length2(v)-along*along>radialLimit*radialLimit)continue;
        extent=std::max(extent,along);++hits;
    }
    // Real measured families: KM1 mouth .41m, RM1/RM2/MM1/MM2 ~.69m
    // ahead of the actual lens plane. Reject unrelated/outlier geometry.
    const double lo=family==1?.35:.60,hi=family==1?.48:.78;
    if(hits<8||extent<lo||extent>hi)return 0.f;
    return float(extent-.045); // Beam origin is already 45 mm ahead of the lens.
}
inline std::vector<Lens> profile(const std::string& model,const std::string& animations){
    QFile f(QString::fromUtf8(model.c_str()));if(!f.open(QIODevice::ReadOnly)||f.size()>4000000)return {};
    QJsonParseError err;auto doc=QJsonDocument::fromJson(f.readAll(),&err);if(err.error!=QJsonParseError::NoError)return {};
    auto o=doc.object();const auto nodes=o.value("nodes").toArray(),meshes=o.value("meshes").toArray(),acc=o.value("accessors").toArray(),scenes=o.value("scenes").toArray();
    int scene=o.value("scene").toInt(0);if(scene<0||scene>=scenes.size())return {};
    std::vector<Lens> result;result.reserve(8);
    const auto top=scenes[scene].toObject().value("nodes").toArray();
    const auto points=hoodVertices(o,top,QString::fromUtf8(model.c_str()));
    const int family=hoodFamily(QString::fromUtf8(model.c_str()));
    for(auto idx:scenes[scene].toObject().value("nodes").toArray()){
        int i=idx.toInt(-1);if(i<0||i>=nodes.size())continue;auto n=nodes[i].toObject();
        QString name=n.value("name").toString();
        if(!name.endsWith("_Lens")||!QRegularExpression("^[A-Za-z0-9_]+$").match(name).hasMatch()||n.contains("children")||n.contains("matrix"))continue;
        int mi=n.value("mesh").toInt(-1);if(mi<0||mi>=meshes.size())continue;
        Lens lens;if(!aspect(QString::fromUtf8(animations.c_str())+"/"+name+".xml",lens.id,lens.color))continue;
        vsg::dvec3 lo(1e9,1e9,1e9),hi(-1e9,-1e9,-1e9);bool ok=true,found=false;
        for(auto pv:meshes[mi].toObject().value("primitives").toArray()){
            int ai=pv.toObject().value("attributes").toObject().value("POSITION").toInt(-1);if(ai<0||ai>=acc.size()){ok=false;break;}
            auto a=acc[ai].toObject();vsg::dvec3 l,h;if(!vec(a.value("min").toArray(),l)||!vec(a.value("max").toArray(),h)){ok=false;break;}
            for(int k=0;k<3;++k){if(l[k]>h[k])ok=false;lo[k]=std::min(lo[k],l[k]);hi[k]=std::max(hi[k],h[k]);}found=true;
        }
        auto e=hi-lo;
        // RM1 uses a circular cap with local +Y facing out, RM2 a thin
        // circular disc in XY (positive Z at the front of the signal).
        // Both profiles come from actual route assets, never from a guessed lens height.
        if(!ok||!found)continue;
        vsg::dvec3 scale(1,1,1),t{};
        if(n.contains("scale")&&(!vec(n.value("scale").toArray(),scale)||scale.x<.4||scale.y<.4||scale.z<.4||scale.x>2||scale.y>2||scale.z>2))continue;
        if(n.contains("translation")&&!vec(n.value("translation").toArray(),t))continue;
        auto dims=vsg::dvec3(e.x*scale.x,e.y*scale.y,e.z*scale.z);
        auto circle=[](double x,double y){return x>=.08&&x<=.55&&y>=.08&&y<=.55&&std::abs(x/y-1)<.25;};
        const bool yPlane=circle(dims.x,dims.z)&&dims.y>=.0005&&dims.y<=.025&&std::abs(lo.y)<.008;
        const bool zPlane=circle(dims.x,dims.y)&&dims.z>=.0005&&dims.z<=.025&&std::abs(lo.z+hi.z)<.008&&(t.z>.25||(model.find("_RM2_")!=std::string::npos&&t.z>0.02&&t.y>5.0));
        if(!yPlane&&!zPlane)continue;
        auto q=n.value("rotation").toArray();vsg::dvec3 v{};double w=1.;
        if(n.contains("rotation")){if(q.size()!=4)continue;v={q[0].toDouble(),q[1].toDouble(),q[2].toDouble()};w=q[3].toDouble();}
        double len=vsg::length2(v)+w*w;if(!std::isfinite(len)||std::abs(len-1.)>.005)continue;
        auto rot=[&](vsg::dvec3 p){return p+2.*vsg::cross(v,vsg::cross(v,p)+w*p);};
        auto centre=(lo+hi)*.5;const auto axis=rot(yPlane?vsg::dvec3(0,1,0):vsg::dvec3(0,0,1));if(axis.z<.93)continue;
        if(yPlane)centre.y=hi.y;else centre.z=hi.z;
        centre={centre.x*scale.x,centre.y*scale.y,centre.z*scale.z};
        lens.local=zup(t+rot(centre)+axis*.045);lens.axis=zup(axis);lens.radius=float((dims.x+(yPlane?dims.z:dims.y))*.25);
        lens.hoodDepth=measuredHood(points,t+rot(centre),axis,lens.radius,family);
        if(vsg::length2(lens.local)>400.)continue;
        result.push_back(lens);if(result.size()>=16)break;
    }
    return result;
}
inline void insert(Beams& out,Beam b,size_t max){
    if(max==0||max>Beams::Max)return;
    size_t i=0;while(i<out.count&&out.items[i].d2<=b.d2)++i;if(i>=max)return;
    if(out.count<max)++out.count;
    for(size_t j=out.count-1;j>i;--j)out.items[j]=out.items[j-1];out.items[i]=b;
}
}
