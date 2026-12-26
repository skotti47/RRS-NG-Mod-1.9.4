#pragma once
#include <vsg/all.h>
#include <vsg/utils/PropagateDynamicObjects.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

// The only supported combined mesh here is the verified, identical dvorniki
// mesh in stock TEM15-010 and -011. Preserve original vertices, UV, normals,
// materials, draw indices, and GLTF files. No generated blade geometry.
namespace ngstockwipers {
inline bool supports(std::string path){
    std::replace(path.begin(),path.end(),'\\','/');
    std::transform(path.begin(),path.end(),path.begin(),[](unsigned char c){return char(std::tolower(c));});
    for(const std::string name:{"/tem15/tem15-010.gltf","/tem15/tem15-011.gltf"})
        if(path.size()>=name.size()&&path.compare(path.size()-name.size(),name.size(),name)==0)return true;
    return false;
}
struct Calibration{
    vsg::dvec3 pivot, rubberStart, rubberEnd;
    double maxAngle;
};
// Measured centers of the original arm mounting face and the two ends of the
// rubber strip (one connected component, ~0.30 m high; not the lever).
// GLTF x/y coordinates. Rotation is about the normal of the flat windshield.
inline const std::array<Calibration,4>& calibration(){
    static const std::array<Calibration,4> c={{
        {{-.9181,3.2372,4.1912},{-1.0767,3.3741,4.2245},{-1.1437,3.6735,4.2252}, 1.35},
        {{.9244,3.2333,4.2085},{1.1270,3.3741,4.2179},{1.1939,3.6735,4.2187},-1.35},
        {{.9687,3.2372,6.1365},{1.1270,3.3741,6.1048},{1.1939,3.6735,6.1041},-1.35},
        {{-.9181,3.2372,6.1365},{-1.0767,3.3741,6.1113},{-1.1437,3.6735,6.1106}, 1.35},
    }};
    return c;
}
struct Find : vsg::Inherit<vsg::Visitor, Find>{
    std::vector<vsg::Group*> targets;
    void apply(vsg::Object& o)override{
        if(auto* g=dynamic_cast<vsg::Group*>(&o);g&&!dynamic_cast<vsg::StateGroup*>(g)){
            std::string n;g->getValue("name",n);
            if(n=="dvorniki"){targets.push_back(g);return;}
        }
        o.traverse(*this);
    }
};
inline void tag(vsg::ref_ptr<vsg::Node> node,vsg::PropagateDynamicObjects& pdo,const std::string& path){
    if(!node||!supports(path))return;
    Find f;node->accept(f);
    if(f.targets.size()==1)pdo.tag(f.targets.front());
}
// Only for the pager early-return path, when there is no animation directory.
// Animated models use existing PropagateDynamicObjects/CopyOp so all animation
// references continue to point to their correct copies.
inline vsg::ref_ptr<vsg::Node> copyForIndependentInstall(vsg::ref_ptr<vsg::Node> node,const std::string& path){
    if(!node||!supports(path))return node;
    auto pdo=vsg::PropagateDynamicObjects::create();
    tag(node,*pdo,path);if(pdo->dynamicObjects.empty())return node;
    node->traverse(*pdo);
    vsg::CopyOp copy;auto dup=copy.duplicate=new vsg::Duplicate;
    for(const auto* o:pdo->dynamicObjects)if(!dup->contains(o))dup->insert(o);
    if(!dup->contains(node))dup->insert(node);
    return copy(node);
}
inline int bladeClass(const vsg::vec3& p){
    // Strict fail-closed bounds of the two disconnected faces of this mesh.
    if(std::abs(p.x)<.90f||std::abs(p.x)>1.21f||p.y<3.22f||p.y>3.69f)return -1;
    const bool front=p.z>4.17f&&p.z<4.24f,rear=p.z>6.09f&&p.z<6.15f;
    if(!front&&!rear)return -1;
    if(front)return p.x<0?0:1;
    return p.x>0?2:3;
}
using Blades=std::array<vsg::ref_ptr<vsg::MatrixTransform>,4>;
inline Blades split(vsg::ref_ptr<vsg::Node> node,const std::string& path){
    Blades result{};
    if(!node||!supports(path))return result;
    Find f;node->accept(f);
    if(f.targets.size()!=1)return result;
    auto* g=f.targets.front();
    // Exact verified StateGroup layout; no touching unknown modified models.
    if(g->children.size()!=1)return result;
    auto state=g->children[0].cast<vsg::StateGroup>();
    if(!state||state->children.size()!=1)return result;
    auto draw=state->children[0].cast<vsg::VertexIndexDraw>();
    if(!draw||draw->indexCount!=552||draw->firstIndex!=0||draw->vertexOffset!=0||draw->instanceCount!=1||
       draw->firstBinding!=0||draw->arrays.empty()||!draw->arrays[0]||!draw->indices)return result;
    auto positions=draw->arrays[0]->data.cast<vsg::vec3Array>();
    auto indices=draw->indices->data.cast<vsg::ushortArray>();
    if(!positions||!indices||indices->size()!=552)return result;
    std::array<std::vector<uint16_t>,4> buckets;
    for(size_t i=0;i<indices->size();i+=3){
        const auto a=indices->at(i),b=indices->at(i+1),c=indices->at(i+2);
        if(a>=positions->size()||b>=positions->size()||c>=positions->size())return {};
        const int id=bladeClass(positions->at(a));
        if(id<0||bladeClass(positions->at(b))!=id||bladeClass(positions->at(c))!=id)return {};
        buckets[id].insert(buckets[id].end(),{a,b,c});
    }
    for(const auto& bucket:buckets)if(bucket.size()!=138)return {};
    // The target Group was copied per vehicle before installation; its
    // StateGroup and vertex buffers may remain immutable/shared.
    auto stateCopy=vsg::StateGroup::create(*state);stateCopy->children.clear();
    for(size_t i=0;i<4;i++){
        auto childDraw=vsg::VertexIndexDraw::create();
        childDraw->arrays=draw->arrays; // immutable original vertex streams
        childDraw->firstBinding=draw->firstBinding;
        auto newIndices=vsg::ushortArray::create(buckets[i].size());
        std::copy(buckets[i].begin(),buckets[i].end(),newIndices->begin());
        childDraw->assignIndices(newIndices);
        childDraw->indexCount=uint32_t(buckets[i].size());
        childDraw->instanceCount=1;
        auto blade=vsg::MatrixTransform::create();
        blade->setValue("name",std::string("RRSNG.TEM15.wiper.")+std::to_string(i));
        blade->addChild(childDraw);stateCopy->addChild(blade);result[i]=blade;
    }
    g->children[0]=stateCopy; // one atomic installation after every validation
    return result;
}
} // namespace ngstockwipers
