#pragma once
#include <vsg/all.h>
#include <vsg/utils/PropagateDynamicObjects.h>
#include <string>
#include <algorithm>
namespace ngmirror {
constexpr vsg::Mask reflectionMask=0x4, originalMirrorMask=0x3;
inline std::string mirrorAssembly(std::string path){std::replace(path.begin(),path.end(),'\\','/');for(auto& x:path)x=char(std::tolower(static_cast<unsigned char>(x)));if(path.find("/vl60k-1737/vl60k-1737.gltf")!=std::string::npos||path.find("/vl60pk-1543/vl60pk-1543.gltf")!=std::string::npos)return "Zerkala";if(path.find("/chs2t/chs2t.gltf")!=std::string::npos)return "kyzov_Box002";if(path.find("/ep1m/ep1m-735.gltf")!=std::string::npos)return u8"Боковые зеркала и логотипы";return {};}
inline bool namedMirror(const vsg::Object& o,const std::string& n){std::string name;if(!o.getValue("name",name))o.getValue("Name",name);return name==n;}
struct MirrorTag : vsg::Inherit<vsg::Visitor,MirrorTag>{vsg::PropagateDynamicObjects& pdo;std::string name;MirrorTag(vsg::PropagateDynamicObjects& p,std::string n):pdo(p),name(std::move(n)){}void apply(vsg::Object& o)override{if(auto* node=dynamic_cast<vsg::Node*>(&o);node&&namedMirror(o,name))pdo.tag(node);o.traverse(*this);}};
inline void tagMirror(vsg::ref_ptr<vsg::Node> n,vsg::PropagateDynamicObjects& pdo,const std::string& path){auto name=mirrorAssembly(path);if(name.empty())return;MirrorTag tag(pdo,name);n->accept(tag);}
struct MirrorWrap : vsg::Inherit<vsg::Visitor,MirrorWrap>{std::string name;explicit MirrorWrap(std::string n):name(std::move(n)){}void apply(vsg::Object& o) override{if(auto* group=dynamic_cast<vsg::Group*>(&o)){for(auto& child:group->children){if(!child)continue;if(namedMirror(*child,name)){auto sw=vsg::Switch::create();sw->addChild(originalMirrorMask,child);child=sw;}else child->accept(*this);}}else o.traverse(*this);}};
inline void wrapMirror(vsg::ref_ptr<vsg::Node> n,const std::string& path){auto name=mirrorAssembly(path);if(name.empty())return;MirrorWrap wrap(name);n->accept(wrap);}
} // namespace