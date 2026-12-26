#pragma once
#include "NgStockWipers.h"
#include <cctype>
namespace ngextwipers{
constexpr const char* objectKey="RRSNG.exterior.wipers.v1";
enum class Family{none,chs2t,tep70,ep1m};
inline std::string normalize(std::string path){
    std::replace(path.begin(),path.end(),'\\','/');
    std::transform(path.begin(),path.end(),path.begin(),[](unsigned char c){return char(std::tolower(c));});
    if(path.empty()||path.front()!='/')path.insert(path.begin(),'/');
    return path;
}
inline bool suffix(const std::string& p,const std::string& n){return p.size()>=n.size()&&p.compare(p.size()-n.size(),n.size(),n)==0;}
inline Family family(const std::string& p,bool cabin=false){
    const auto n=normalize(p);
    if(suffix(n,cabin?"/chs2t/chs2t-cabview.gltf":"/chs2t/chs2t.gltf"))return Family::chs2t;
    if(suffix(n,cabin?"/tep70/tep70-cabview.gltf":"/tep70/tep70.gltf"))return Family::tep70;
    if(suffix(n,cabin?"/ep1m/ep1m-cabview.gltf":"/ep1m/ep1m-735.gltf"))return Family::ep1m;
    return Family::none;
}
struct Calibration{
    vsg::dvec3 pivot,rubberStart,rubberEnd,axis;
    double maxAngle;
    vsg::dvec3 parentShift{};
};
inline const std::array<Calibration,4>& calibration(Family f){
    // CHS2T: measured rubber and lever endpoints, fitted exact planar glass
    // normal (residual <0.5 mm), sweep within polygon.
    static const std::array<Calibration,4> chs={{
        {{-.6243,4.0482,-8.7332},{-.7615,3.8794,-8.7695},{-1.0042,3.5633,-8.8541},{.13164,-.33561,.93276},1.35},
        {{.6355,4.0589,-8.7283},{.7749,3.8914,-8.7618},{1.0454,3.5952,-8.8335},{-.13019,-.33559,.93297},-1.35},
        {{.6243,4.0482,8.7332},{.7615,3.8794,8.7695},{1.0042,3.5633,8.8541},{.13485,.33567,.93228},-1.35},
        {{-.6355,4.0589,8.7283},{-.7749,3.8914,8.7618},{-1.0454,3.5952,8.8335},{-.13467,.33566,.93231},1.35},
    }};
    // TEP70: axis of each stationary hexagonal motor spindle from real centers
    // of its two rings; not the approximate windshield normal. Calibrated
    // shorter sweep for asymmetric curved rear pane, preserving depth.
    static const std::array<Calibration,4> tep={{
        {{-.9907,4.0005,-10.1617},{-.8743,3.8964,-10.2177},{-.3997,3.7432,-10.3138},{.182148,-.103654,.977792},-1.15},
        {{1.0196,4.0218,-10.1483},{1.1056,3.8807,-10.1628},{1.408,3.6232,-10.0966},{-.385397,-.166272,.907647},-1.0},
        {{.9907,4.0005,10.1053},{.8743,3.8964,10.1613},{.4006,3.7389,10.2469},{.182148,.103654,.977792},.85},
        {{-1.0196,4.0218,10.0919},{-1.1056,3.8807,10.1064},{-1.408,3.6232,10.0403},{-.385397,.166272,.907647},1.0},
    }};
    // EP1M: one continuous curved windscreen per cab, two real mirrored
    // assemblies. The spindle axis is measured from the paired ring vertices
    // of the actual mount. Rotate the original moving carrier as one unit,
    // preserving its rest linkage silhouette, not claiming factory four-bar
    // kinematics (the stock GLTF contains no independent joint animation).
    // Profile and pivots here are in GLTF world coordinates after parent shift.
    static const std::array<Calibration,4> ep={{
        {{-.6138,2.8134,-10.8309},{-.2007,2.9228,-10.7453},{-.1467,3.4452,-10.5575},{0,-.326,.945},1.20,{0,-.0410348177,0}},
        {{.6138,2.8134,-10.8309},{.2007,2.9228,-10.7453},{.1467,3.4452,-10.5575},{0,-.326,.945},-1.20,{0,-.0410348177,0}},
        {{.6138,2.8134,10.8309},{.2007,2.9228,10.7453},{.1467,3.4452,10.5575},{0,.326,.945},-1.20,{0,-.0410348177,0}},
        {{-.6138,2.8134,10.8309},{-.2007,2.9228,10.7453},{-.1467,3.4452,10.5575},{0,.326,.945},1.20,{0,-.0410348177,0}},
    }};
    return f==Family::chs2t?chs:f==Family::ep1m?ep:tep;
}
struct Rig: vsg::Inherit<vsg::Object,Rig>{
    Family type=Family::none;
    ngstockwipers::Blades blades{};
};
struct Find: vsg::Inherit<vsg::Visitor,Find>{
    std::string target;
    std::vector<vsg::Group*> targets;
    Family type;
    explicit Find(Family f):target(f==Family::chs2t?"kyzov_Wipers":"Detali"),type(f){}
    void apply(vsg::Object& o)override{
        if(auto* g=dynamic_cast<vsg::Group*>(&o);g&&!dynamic_cast<vsg::StateGroup*>(g)){
            std::string n;g->getValue("name",n);
            if((type==Family::ep1m&&(n==u8"Дворники 1"||n==u8"Дворники 2"))||(type!=Family::ep1m&&n==target)){targets.push_back(g);return;}
        }
        o.traverse(*this);
    }
};
inline void tag(vsg::ref_ptr<vsg::Node> node,vsg::PropagateDynamicObjects& pdo,const std::string& path){
    const auto f=family(path);if(!node||f==Family::none)return;
    Find finder(f);node->accept(finder);
    if(finder.targets.size()==(f==Family::ep1m?2u:1u))for(auto* g:finder.targets)pdo.tag(g);
}
inline vsg::ref_ptr<vsg::Node> copyForIndependentInstall(vsg::ref_ptr<vsg::Node> node,const std::string& path){
    if(!node||family(path)==Family::none)return node;
    auto pdo=vsg::PropagateDynamicObjects::create();tag(node,*pdo,path);
    if(pdo->dynamicObjects.empty())return node;
    node->traverse(*pdo);vsg::CopyOp copy;auto dup=copy.duplicate=new vsg::Duplicate;
    for(const auto* o:pdo->dynamicObjects)if(!dup->contains(o))dup->insert(o);
    if(!dup->contains(node))dup->insert(node);
    return copy(node);
}
inline int chsClass(const vsg::vec3& p){
    if(std::abs(p.x)<.61f||std::abs(p.x)>1.06f||p.y<3.55f||p.y>4.08f||std::abs(p.z)<8.71f||std::abs(p.z)>8.87f)return -1;
    return p.z<0?(p.x<0?0:1):(p.x>0?2:3);
}
inline bool validTepVertex(int blade,const vsg::vec3& p){
    if(p.y<3.60f||p.y>4.045f||std::abs(p.x)<.39f||std::abs(p.x)>1.42f||std::abs(p.z)<10.02f||std::abs(p.z)>10.33f)return false;
    return blade==(p.z<0?(p.x<0?0:1):(p.x>0?2:3));
}
inline int tepClass(size_t i){
    // Exact index ranges of the 24-triangle arm and six-triangle rubber
    // components, as exported in stock Detali. 16-triangle motor mounts
    // deliberately remain in the static draw. No other Detali geometry moves.
    if(i>=34758&&i<34848)return 1;
    if(i>=34896&&i<34986)return 0;
    if(i>=35034&&i<35124)return 3;
    if(i>=35172&&i<35262)return 2;
    return 4; // static
}
inline vsg::ref_ptr<vsg::VertexIndexDraw> withIndices(vsg::ref_ptr<vsg::VertexIndexDraw> base,const std::vector<uint16_t>& bucket){
    auto d=vsg::VertexIndexDraw::create();
    d->arrays=base->arrays;d->firstBinding=base->firstBinding;
    auto indices=vsg::ushortArray::create(bucket.size());
    std::copy(bucket.begin(),bucket.end(),indices->begin());
    d->assignIndices(indices);d->indexCount=uint32_t(bucket.size());d->instanceCount=1;
    return d;
}
inline vsg::ref_ptr<Rig> installEp(vsg::ref_ptr<vsg::Node> node){
    Find finder(Family::ep1m);node->accept(finder);
    if(finder.targets.size()!=2)return {};
    auto rig=Rig::create();rig->type=Family::ep1m;
    std::array<vsg::Group*,2> groups{};
    std::array<vsg::ref_ptr<vsg::StateGroup>,2> copies{};
    for(auto* g:finder.targets){
        std::string name;g->getValue("name",name);
        const int cab=name==u8"Дворники 1"?0:1;
        if(groups[cab]||g->children.size()!=1)return {};
        groups[cab]=g;
        auto* m=dynamic_cast<vsg::MatrixTransform*>(g);
        if(!m||m->matrix!=vsg::translate(0.0,-.041034817695617676,0.0))return {};
        auto state=g->children[0].cast<vsg::StateGroup>();if(!state||state->children.size()!=1)return {};
        auto d=state->children[0].cast<vsg::VertexIndexDraw>();
        if(!d||d->indexCount!=2412||d->firstIndex||d->vertexOffset||d->instanceCount!=1||d->firstBinding||d->arrays.empty()||!d->arrays[0]||!d->indices)return {};
        auto pos=d->arrays[0]->data.cast<vsg::vec3Array>();auto idx=d->indices->data.cast<vsg::ushortArray>();
        if(!pos||!idx||idx->size()!=2412)return {};
        std::array<std::vector<uint16_t>,3>buckets;
        for(size_t i=0;i<2412;i+=3){
            const auto a=idx->at(i),b=idx->at(i+1),c=idx->at(i+2);
            if(a>=pos->size()||b>=pos->size()||c>=pos->size())return {};
            // Verified stock positive assembly occupies first 1206 indices;
            // other is its mirrored copy. Stationary cylinder/pin on the
            // common root (108+156 indices) stay fixed.
            const bool positive=i<1206;const size_t j=i%1206;
            for(auto vertex:{a,b,c}){
                const auto p=pos->at(vertex);
                if((p.x>0)!=positive||std::abs(p.x)<.12f||std::abs(p.x)>.64f||p.y<2.82f||p.y>3.49f||
                   (p.z>0)!=(cab==1)||std::abs(p.z)<10.55f||std::abs(p.z)>10.84f)return {};
            }
            const int side=cab==0?(positive?1:0):(positive?0:1);
            const int bucket=(j<108||(j>=702&&j<858))?2:side;
            buckets[bucket].insert(buckets[bucket].end(),{a,b,c});
        }
        if(buckets[0].size()!=942||buckets[1].size()!=942||buckets[2].size()!=528)return {};
        auto copy=vsg::StateGroup::create(*state);copy->children.clear();copy->addChild(withIndices(d,buckets[2]));
        for(int side=0;side<2;side++){
            auto transform=vsg::MatrixTransform::create();
            transform->setValue("name",std::string("RRSNG.exterior.wiper.")+std::to_string(cab*2+side));
            transform->addChild(withIndices(d,buckets[side]));copy->addChild(transform);rig->blades[cab*2+side]=transform;
        }
        copies[cab]=copy;
    }
    if(!groups[0]||!groups[1]||!copies[0]||!copies[1])return {};
    for(int cab=0;cab<2;cab++)groups[cab]->children[0]=copies[cab];
    node->setObject(objectKey,rig);return rig;
}
inline vsg::ref_ptr<Rig> install(vsg::ref_ptr<vsg::Node> node,const std::string& path){
    const auto f=family(path);if(!node||f==Family::none)return {};
    if(auto* old=node->getObject<Rig>(objectKey))return vsg::ref_ptr<Rig>(old);
    if(f==Family::ep1m)return installEp(node);
    Find finder(f);node->accept(finder);if(finder.targets.size()!=1)return {};
    auto* g=finder.targets.front();if(g->children.size()!=1)return {};
    auto state=g->children[0].cast<vsg::StateGroup>();if(!state||state->children.size()!=1)return {};
    auto d=state->children[0].cast<vsg::VertexIndexDraw>();
    const uint32_t count=f==Family::chs2t?2640u:35262u;
    if(!d||d->indexCount!=count||d->firstIndex||d->vertexOffset||d->instanceCount!=1||d->firstBinding||d->arrays.empty()||!d->arrays[0]||!d->indices)return {};
    auto positions=d->arrays[0]->data.cast<vsg::vec3Array>();auto idx=d->indices->data.cast<vsg::ushortArray>();
    if(!positions||!idx||idx->size()!=count)return {};
    std::array<std::vector<uint16_t>,5>buckets;
    for(size_t i=0;i<idx->size();i+=3){
        auto a=idx->at(i),b=idx->at(i+1),c=idx->at(i+2);
        if(a>=positions->size()||b>=positions->size()||c>=positions->size())return {};
        const auto& pa=positions->at(a);const auto& pb=positions->at(b);const auto& pc=positions->at(c);
        int k;
        if(f==Family::chs2t){
            k=chsClass(pa);if(k<0||chsClass(pb)!=k||chsClass(pc)!=k)return {};
        }else{
            k=tepClass(i);if(k!=4&&(!validTepVertex(k,pa)||!validTepVertex(k,pb)||!validTepVertex(k,pc)))return {};
        }
        buckets[k].insert(buckets[k].end(),{a,b,c});
    }
    const size_t expected=f==Family::chs2t?660u:90u;
    for(int k=0;k<4;k++)if(buckets[k].size()!=expected)return {};
    if(buckets[4].size()!=count-4*expected)return {};
    auto copy=vsg::StateGroup::create(*state);copy->children.clear();
    auto rig=Rig::create();rig->type=f;
    if(!buckets[4].empty())copy->addChild(withIndices(d,buckets[4]));
    for(int k=0;k<4;k++){
        auto transform=vsg::MatrixTransform::create();
        transform->setValue("name",std::string("RRSNG.exterior.wiper.")+std::to_string(k));
        transform->addChild(withIndices(d,buckets[k]));copy->addChild(transform);rig->blades[k]=transform;
    }
    g->children[0]=copy;node->setObject(objectKey,rig);
    return rig;
}
} // namespace ngextwipers
