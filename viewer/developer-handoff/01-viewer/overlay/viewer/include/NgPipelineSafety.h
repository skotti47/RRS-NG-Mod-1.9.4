#pragma once
#include <vsg/app/View.h>
#include <vsg/state/GraphicsPipeline.h>
#include <cstdlib>
namespace ngpipeline {
class SafeCompileState : public vsg::Inherit<vsg::GraphicsPipelineState, SafeCompileState> {
public:
    void apply(vsg::Context&, VkGraphicsPipelineCreateInfo& info) const override {
        info.flags |= VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT;
    }
};
inline bool experimental() { const char* v=std::getenv("RRS_NG_SAFE_SHADER_COMPILE"); return v && v[0]=='1'; }
inline void configure(vsg::View& view) { if(experimental()) view.overridePipelineStates.push_back(SafeCompileState::create()); }
}