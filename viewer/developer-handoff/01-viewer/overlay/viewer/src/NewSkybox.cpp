#include "NewSkybox.h"
#include "NgWeather.h"
#include "NgWind.h"

#include "CfgReader.h"
#include "Logger.h"
#include "datetime.h"
#include "filesystem.h"
#include "graphics/pipeline_funcs.h"

#include <vsg/app/RecordTraversal.h>
#include <vsg/commands/BindIndexBuffer.h>
#include <vsg/commands/BindVertexBuffers.h>
#include <vsg/commands/Commands.h>
#include <vsg/commands/DrawIndexed.h>
#include <vsg/core/Array.h>
#include <vsg/core/Array2D.h>
#include <vsg/core/ConstVisitor.h>
#include <vsg/core/Data.h>
#include <vsg/core/Object.h>
#include <vsg/core/Value.h>
#include <vsg/core/Visitor.h>
#include <vsg/core/ref_ptr.h>
#include <vsg/io/FileSystem.h>
#include <vsg/io/ReaderWriter.h>
#include <vsg/io/read.h>
#include <vsg/maths/common.h>
#include <vsg/maths/transform.h>
#include <vsg/maths/vec3.h>
#include <vsg/nodes/MatrixTransform.h>
#include <vsg/nodes/StateGroup.h>
#include <vsg/nodes/VertexIndexDraw.h>
#include <vsg/state/BindDescriptorSet.h>
#include <vsg/state/ColorBlendState.h>
#include <vsg/state/DepthStencilState.h>
#include <vsg/state/Descriptor.h>
#include <vsg/state/DescriptorBuffer.h>
#include <vsg/state/DescriptorImage.h>
#include <vsg/state/DescriptorSet.h>
#include <vsg/state/DescriptorSetLayout.h>
#include <vsg/state/GraphicsPipeline.h>
#include <vsg/state/InputAssemblyState.h>
#include <vsg/state/MultisampleState.h>
#include <vsg/state/PipelineLayout.h>
#include <vsg/state/RasterizationState.h>
#include <vsg/state/Sampler.h>
#include <vsg/state/ShaderStage.h>
#include <vsg/state/VertexInputState.h>

#include <QDomNode>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

NewSkybox::NewSkybox(const std::string& skybox_config_filepath, vsg::ref_ptr<vsg::Options> options, bool atmosphereEnabled,int weatherQuality,vsg::ref_ptr<vsg::vec4Value> environment) : atmosphere(atmosphereEnabled),ngQuality(weatherQuality),ngEnvironment(environment)
{
    CfgReader cfg;
    if (cfg.load(skybox_config_filepath.c_str()))
    {
        init_textures(cfg, options);
        if (textures.empty())
        {
            LOG_WARN("Failed to init skybox textures. Skybox config: %s", skybox_config_filepath.c_str());
            return;
        }

        init_model(cfg, options);
    }
    else
    {
        LOG_WARN("Failed to open skybox config: %s", skybox_config_filepath.c_str());
    }
}

vsg::ref_ptr<vsg::Node> NewSkybox::getNode() const
{
    return state_group;
}

void NewSkybox::set_date_time(const simulator_time_t& sim_time)
{
    is_sun_rise = sim_time.time.hour() < 13;
}

void NewSkybox::set_environment(int weather,bool haze,float elapsed,float windFactor,float baseAmount,uint32_t seed,float localSkyGlow,float cloudLevel)
{
    skyGlow=std::clamp(localSkyGlow,0.f,1.f);
    ngWeather=std::clamp(weather,0,13); ngCloudLevel=cloudLevel;
    ngHaze=haze;
    const auto wind=ngwind::sample(elapsed,windFactor,std::max(.22f,baseAmount),seed);
    cloudVx=wind.vx*.052f; cloudVy=wind.vy*.052f;
}

void NewSkybox::update_clouds()
{
    if (!cloudInfo) return;
    const auto now=std::chrono::steady_clock::now();
    const float dt=std::clamp(std::chrono::duration<float>(now-cloudStart).count(),0.0f,0.25f);
    cloudStart=now;
    cloudMotion.step(dt,cloudVx,cloudVy);
    const auto basis=transform?transform->matrix*vsg::dvec4(1,0,0,0):vsg::dvec4(1,0,0,0);
    const auto a=vsg::vec4(solarAzimuth,solarAltitude,(ngCloudLevel>=0.f?ngCloudLevel:float(ngweather::preset(ngWeather).sky)),ngHaze?1.f:0.f);
    const auto b=vsg::vec4(float(cloudMotion.x),float(cloudMotion.y),float(basis.x),float(basis.y));
    const auto c=vsg::vec4(std::chrono::duration<float>(now-skyClockStart).count(),skyGlow,0,0);
    if(cloudInfo->at(0)!=a||cloudInfo->at(1)!=b||cloudInfo->at(2)!=c){cloudInfo->at(0)=a;cloudInfo->at(1)=b;cloudInfo->at(2)=c;cloudInfo->dirty();}
}

void NewSkybox::set_sun_direction(double azimuth_degrees, double altitude_degrees)
{
    if(!std::isfinite(azimuth_degrees)||!std::isfinite(altitude_degrees)||std::abs(altitude_degrees)>90.)return;
    solarAltitude = float(altitude_degrees); solarAzimuth=float(azimuth_degrees);
    if (!transform) return;
    // Обновлять не чаще 1 раза в секунду
    const auto now=std::chrono::steady_clock::now();
    const bool first=lastSkyUpdate==std::chrono::steady_clock::time_point{};
    const bool jump=std::abs(lastSkyAltitude-altitude_degrees)>2.0||
        std::abs(std::remainder(lastSkyAzimuth-azimuth_degrees,360.0))>3.0||lastSkyRise!=is_sun_rise;
    if(!first&&!jump&&now-lastSkyUpdate<std::chrono::seconds(1))return;
    lastSkyUpdate=now;lastSkyAltitude=altitude_degrees;lastSkyAzimuth=azimuth_degrees;lastSkyRise=is_sun_rise;

    // Поворот модели скайбокса в используемую систему координат,
    // и поворот для отрисовки солнца в той же стороне, где источник солнечного света
    transform->matrix = vsg::rotate(vsg::radians(90.0), vsg::dvec3{1.0, 0.0, 0.0}) *
                        vsg::rotate(vsg::radians(90.0 + azimuth_degrees), vsg::dvec3{0.0, -1.0, 0.0});

    // Выбор текстур по углу возвышения солнца над/под горизонтом
    if (std::abs(altitude_degrees) > 90.0)
    {
        return;
    }

    auto angle_in_interval = [](const double& begin,
                                const double& end,
                                const double& cur_angle,
                                const bool& is_cur_angle_rise) -> float
    {
        if ((begin < end) == is_cur_angle_rise)
        {
            const float mix_value = (cur_angle - begin) / (end - begin);
            return std::clamp(mix_value, 0.0f, 1.0f);
        }
        return 0.0f;
    };

    float max1 = 0.0f;
    float max2 = 0.0f;
    int texture1_id = -1;
    int texture2_id = -1;
    int id = 0;
    for (texture_t& tt : textures)
    {
        // Проверям, с какой интенсивностью должна отображаться текстура
        float mix_value_appear =
            angle_in_interval(tt.angle_appear_begin, tt.angle_appear_end, altitude_degrees, is_sun_rise);
        float mix_value_disappear =
            angle_in_interval(tt.angle_disappear_begin, tt.angle_disappear_end, altitude_degrees, is_sun_rise);

        // Корректируем полученное значение в случае перехода через полдень
        if ((tt.angle_appear_begin < tt.angle_appear_end) &&
            (tt.angle_disappear_begin > tt.angle_disappear_end))
        {
            mix_value_appear += static_cast<float>(!is_sun_rise);
        }

        // Корректируем полученное значение в случае перехода через полночь
        if ((tt.angle_appear_begin > tt.angle_appear_end) &&
            (tt.angle_disappear_begin < tt.angle_disappear_end))
        {
            mix_value_appear += static_cast<float>(is_sun_rise);
        }

        tt.mix_value = mix_value_appear - mix_value_disappear;

        // Сохраняем id двух текстур с максимальным значением
        if (max1 < tt.mix_value)
        {
            if (max2 < max1)
            {
                max2 = max1;
                texture2_id = texture1_id;
            }
            max1 = tt.mix_value;
            texture1_id = id;
        }
        else
        {
            if (max2 < tt.mix_value)
            {
                max2 = tt.mix_value;
                texture2_id = id;
            }
        }
        ++id;
    }

    if (texture2_id < 0)
    {
        if (texture1_id < 0)
        {
            // Нет активных текстур
            for (texture_t& tt : textures)
            {
                tt.use_id = 0;
            }
            return;
        }

        // Активна только одна текстура, передаём её в первую текстуру шейдера
        if (textures[texture1_id].use_id != 1)
        {
            std::memcpy(texture1_data->dataPointer(),
                        textures[texture1_id].texture->dataPointer(),
                        textures[texture1_id].texture->dataSize());
            texture1_data->dirty();
        }

        // Передаём в шейдер отображение первой текстуры полностью
        if (mix_value->value() != 0.0f)
        {
            mix_value->set(0.0f);
            mix_value->dirty();
        }

        for (texture_t& tt : textures)
        {
            tt.use_id = 0;
        }
        textures[texture1_id].use_id = 1;
    }
    else
    {
        // Активны две текстуры, передаём их в шейдер
        if (textures[texture1_id].use_id != 1)
        {
            std::memcpy(texture1_data->dataPointer(),
                        textures[texture1_id].texture->dataPointer(),
                        textures[texture1_id].texture->dataSize());
            texture1_data->dirty();
        }

        if (textures[texture2_id].use_id != 2)
        {
            std::memcpy(texture2_data->dataPointer(),
                        textures[texture2_id].texture->dataPointer(),
                        textures[texture2_id].texture->dataSize());
            texture2_data->dirty();
        }

        // Передаём в шейдер смешение текстур
        const float sum = max1 + max2;
        const float mix = max2 / sum;
        constexpr float eps = 1.0f / 256.0f;
        if (std::abs(mix_value->value() - mix) > eps)
        {
            mix_value->set(mix);
            mix_value->dirty();
        }

        for (texture_t& tt : textures)
        {
            tt.use_id = 0;
        }
        textures[texture1_id].use_id = 1;
        textures[texture2_id].use_id = 2;
    }
}

class FindArraysVisitor : public vsg::Visitor
{
public:
    void apply(vsg::Object& object) override
    {
        object.traverse(*this);
    }

    void apply(vsg::VertexIndexDraw& vid) override
    {
        for (auto& buffer_info : vid.arrays)
        {
            auto data = buffer_info->data;
            if (auto array = data.cast<vsg::vec3Array>())
            {
                positions = array;
            }
            else if (auto array = data.cast<vsg::vec2Array>())
            {
                tex_coords = array;
            }
        }

        ushort_indices = vid.indices->data->cast<vsg::ushortArray>();
        uint_indices = vid.indices->data->cast<vsg::uintArray>();
    }

    vsg::ref_ptr<vsg::Data> get_indices() const
    {
        if (ushort_indices)
        {
            return ushort_indices;
        }
        else
        {
            return uint_indices;
        }
    }

    std::size_t get_indices_size() const
    {
        if (ushort_indices)
        {
            return ushort_indices->size();
        }
        else
        {
            return uint_indices->size();
        }
    }

public:
    vsg::ref_ptr<vsg::vec3Array> positions;
    vsg::ref_ptr<vsg::vec2Array> tex_coords;
    vsg::ref_ptr<vsg::ushortArray> ushort_indices;
    vsg::ref_ptr<vsg::uintArray> uint_indices;
};

void NewSkybox::init_model(CfgReader& cfg, vsg::ref_ptr<vsg::Options> options)
{
    // Получаем пути к шейдерам скайбокса
    const FileSystem& fs = FileSystem::getInstance();
    const std::string shaders_dir_path = fs.getDataDir() + fs.separator() + "shaders";

    const auto depth_stencil_state = vsg::DepthStencilState::create();
    depth_stencil_state->depthTestEnable = VK_TRUE;
    depth_stencil_state->depthWriteEnable = VK_FALSE;
    depth_stencil_state->depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;

    texture1_data = vsg::clone(textures[0].texture);
    texture2_data = vsg::clone(textures[0].texture);
    texture1_data->properties.dataVariance = vsg::DYNAMIC_DATA;
    texture2_data->properties.dataVariance = vsg::DYNAMIC_DATA;

    const auto sampler = vsg::Sampler::create();

    mix_value = vsg::floatValue::create(0.0f);
    mix_value->properties.dataVariance = vsg::DYNAMIC_DATA;

    auto bindings = vsg::DescriptorSetLayoutBindings{
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}
    };
    auto descriptors = vsg::Descriptors{
        vsg::DescriptorImage::create(sampler, texture1_data, 0, 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER),
        vsg::DescriptorImage::create(sampler, texture2_data, 1, 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER),
        vsg::DescriptorBuffer::create(mix_value, 2, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER)
    };
    if (atmosphere)
    {
        cloudInfo = vsg::vec4Array::create(3); cloudInfo->at(0)=vsg::vec4(0,-15,0,0); cloudInfo->at(1)=vsg::vec4(0,0,1,0); cloudInfo->at(2)=vsg::vec4(0,0,0,0);
        cloudInfo->properties.dataVariance = vsg::DYNAMIC_DATA;
        bindings.push_back({3,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr});
        descriptors.push_back(vsg::DescriptorBuffer::create(cloudInfo,3,0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER));
        if(!ngEnvironment)ngEnvironment=vsg::vec4Value::create(vsg::vec4(0,0,0,0));
        bindings.push_back({4,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr});
        descriptors.push_back(vsg::DescriptorBuffer::create(ngEnvironment,4,0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER));
    }
    state_group = create_state_group_with_custom_pipeline(
        shaders_dir_path.c_str(),
        "new_skybox.vert",
        "new_skybox.frag",
        options,
        vsg::VertexInputState::Bindings{
            VkVertexInputBindingDescription{0, sizeof(vsg::vec3), VK_VERTEX_INPUT_RATE_VERTEX},
            VkVertexInputBindingDescription{1, sizeof(vsg::vec2), VK_VERTEX_INPUT_RATE_VERTEX}
        },
        vsg::VertexInputState::Attributes{
            VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
            VkVertexInputAttributeDescription{1, 1, VK_FORMAT_R32G32_SFLOAT,    0}
        },
        bindings,
        descriptors,
        vsg::InputAssemblyState::create(),
        vsg::RasterizationState::create(),
        vsg::MultisampleState::create(),
        vsg::ColorBlendState::create(),
        depth_stencil_state
    );

    if (atmosphere)
    {
        for (auto& command : state_group->stateCommands)
        {
            auto bind = command.cast<vsg::BindGraphicsPipeline>();
            if (!bind) continue;
            for (auto& stage : bind->pipeline->stages)
            {
                if (stage->stage == VK_SHADER_STAGE_VERTEX_BIT)
                    stage->module->source = R"glsl(#version 450
layout(push_constant) uniform PushConstants {mat4 projection;mat4 modelView;} pc;
layout(location=0) in vec3 inPosition;
layout(location=1) in vec2 inTexCoord;
layout(location=0) out vec2 fragTexCoord;
layout(location=1) out vec3 cloudDirection;
void main(){
    mat4 mv=pc.modelView;mv[3]=vec4(0,0,0,1);
    vec4 pos=pc.projection*mv*vec4(inPosition,1);
    gl_Position=vec4(pos.xy,0,pos.w);
    fragTexCoord=inTexCoord; cloudDirection=inPosition;
})glsl";
                else if (stage->stage == VK_SHADER_STAGE_FRAGMENT_BIT)
                    stage->module->source = R"glsl(#version 450
layout(binding=0) uniform sampler2D prev_texture;
layout(binding=1) uniform sampler2D curr_texture;
layout(binding=2) uniform MixValue {float value;} mix_value;
layout(binding=3) uniform CloudInfo {vec4 value;vec4 motion;vec4 skyTime;} cloud_info;
layout(binding=4) uniform NgEnvironment {vec4 value;} ngEnvironment;
layout(location=0) in vec2 fragTexCoord;
layout(location=1) in vec3 cloudDirection;
layout(location=0) out vec4 outColor;
float hash21(vec2 p){vec3 q=fract(vec3(p.xyx)*0.1031);q+=dot(q,q.yzx+33.33);return fract((q.x+q.y)*q.z);}
float noise2(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);
return mix(mix(hash21(i),hash21(i+vec2(1,0)),f.x),mix(hash21(i+vec2(0,1)),hash21(i+vec2(1,1)),f.x),f.y);}
void main(){
    vec4 base=mix(texture(prev_texture,fragTexCoord),texture(curr_texture,fragTexCoord),mix_value.value);
    vec3 ray=normalize(cloudDirection);
    float day=smoothstep(-9.0,15.0,cloud_info.value.y);
    // Dense fog is not the optional decorative haze. Hide stars, sun and
    // horizon imagery behind a continuous diffuse atmosphere.
    if(int(floor(ngEnvironment.value.y+.001))==13){
        vec3 fogSky=mix(vec3(.006,.009,.014),vec3(.55,.60,.64),day);
        if(ngEnvironment.value.w>.999){outColor=vec4(fogSky,1.);return;}
    }
    float weather=cloud_info.value.z;
    float height=max(ray.y,0.0);
    float horizon=smoothstep(0.012,0.15,height);
    float storm=smoothstep(3.,4.,weather);
    float rain=ngEnvironment.value.z;
    // Dense overcast extends down to the actual horizon. No bright summer photo seam.
    float coverage=max(horizon,storm*0.98);
    float daylightLoss=clamp(0.36*storm+0.42*abs(rain)+0.12*ngThunder(ngEnvironment.value.y),0.0,0.84);
    // Replace most of the static photographed sky during daylight with a
    // continuous gradient and a wind-driven cloud layer. Preserve original
    // sunrise/sunset/night and horizon.
    if(day*coverage>0.001){
        vec3 sky=mix(vec3(0.63,0.75,0.84),vec3(0.20,0.43,0.70),sqrt(height));
        sky=mix(sky,mix(vec3(0.34,0.38,0.42),vec3(0.18,0.22,0.27),sqrt(height)),storm);
#if NG_WEATHER_QUALITY == 0
        float swap=day*coverage*mix((weather>2.5)?0.65:0.25,1.0,storm);

#else
        float swap=day*coverage*mix(0.93,1.0,storm);

#endif
        vec2 axis=cloud_info.motion.zw; vec2 world=ray.x*axis+ray.z*vec2(axis.y,-axis.x);
        if(weather<.5){
            float az=radians(cloud_info.value.x-90.0), altitude=radians(cloud_info.value.y);
            vec3 sunDirection=vec3(cos(altitude)*sin(az),cos(altitude)*cos(az),sin(altitude));
            float keepSun=smoothstep(.9980,.9998,dot(vec3(world,ray.y),sunDirection));
            swap=day*coverage*smoothstep(.55,.95,day)*(1.-keepSun);
        }
        base.rgb=mix(base.rgb,sky,swap);
        if(height>0.012){
                        // Continuous projection: the offset avoids a hard clamp and vertical bands near the horizon.

            vec2 uv=world/(height+0.22)*2.65+cloud_info.motion.xy;
#if NG_WEATHER_QUALITY == 0
            float n=noise2(uv);
#elif NG_WEATHER_QUALITY == 1
            float n=noise2(uv)*0.65+noise2(uv*2.03+12.7)*0.35;
#else
            float n=noise2(uv)*0.52+noise2(uv*2.03+12.7)*0.29+noise2(uv*4.07-6.2)*0.14+noise2(uv*8.15+4.0)*0.05;
#endif
            float overcast=smoothstep(2.,3.,weather);
                        float cover=mix(smoothstep(0.39,0.62,n),smoothstep(0.17,0.48,n),overcast);
            // Both daytime clear presets have sparse, wind-driven clouds.
                        cover=mix(smoothstep(0.58,0.80,n)*mix(.52,.66,smoothstep(0.,1.,weather)),cover,smoothstep(1.,2.,weather));
            cover=mix(cover,smoothstep(0.10,0.42,n),storm);
            vec3 cloud=mix(vec3(0.52,0.59,0.67),vec3(0.92,0.94,0.96),smoothstep(0.42,0.77,n));
                        cloud=mix(cloud,mix(vec3(0.14,0.17,0.22),vec3(0.33,0.37,0.42),smoothstep(0.26,0.78,n)),storm);
            base.rgb=mix(base.rgb,cloud,cover*swap*smoothstep(0.012,0.10,height));
        }
    }
    // A dense cloud deck hides the baked orange sunset photograph at
    // low solar elevation. Preserve gradual twilight and black unlit night
    // instead of revealing a sunny photo when the sun enters its low arc.
    float overcastTwilight=smoothstep(2.45,3.55,weather)*(1.-smoothstep(.65,.95,day));
    float twilightLight=smoothstep(-14.,12.,cloud_info.value.y);
    vec3 neutralDeck=mix(vec3(.48,.50,.53),vec3(.33,.36,.40),sqrt(height));
    neutralDeck*=mix(1.,.72,storm);
    vec3 duskDeck=mix(vec3(.004,.006,.010),neutralDeck,twilightLight);
    float photoDetail=clamp(dot(base.rgb-duskDeck,vec3(.2126,.7152,.0722)),-.12,.12);
    duskDeck+=vec3(photoDetail*.30*twilightLight);
    base.rgb=mix(base.rgb,max(duskDeck,vec3(0)),overcastTwilight*.96);
    float h=(1.0-smoothstep(0.0,0.20,abs(ray.y)))*day*0.13*cloud_info.value.w;
    base.rgb=mix(base.rgb,mix(vec3(0.58,0.67,0.75),vec3(0.25,0.28,0.32),storm),h);
    base.rgb*=mix(1.0,1.0-daylightLoss*0.62,day);
    int season=int(floor(ngEnvironment.value.x/2.0));
    float l=dot(base.rgb,vec3(.2126,.7152,.0722));
    if(season==1)base.rgb=mix(base.rgb,vec3(l)*vec3(.95,1.0,1.07),day*.12);
    if(season==3)base.rgb=mix(base.rgb,vec3(l)*vec3(1.03,.99,.96),day*.18);
    if(season==4)base.rgb=mix(base.rgb,vec3(l)*vec3(.90,.98,1.12),day*.24);
    if(rain < -0.001){
        float preset=floor(ngEnvironment.value.y+0.001);
        float windy=max(1.0-step(.1,abs(preset-4.0)),step(9.5,preset));
        float blizzard=windy*smoothstep(.35,.95,-rain);
        // Same scattering colour as the distance fog, no dark horizon seam.
        vec3 oldSnowSky=mix(vec3(.016,.022,.035),vec3(.64,.69,.74),day);
        vec3 snowSky=mix(vec3(.0036,.0051,.009),oldSnowSky,smoothstep(.035,.18,day));
        float blanket=clamp((-rain)*.35+blizzard*(.63-.15*smoothstep(.0,.85,height)),0.0,.98);
        base.rgb=mix(base.rgb,snowSky,blanket);
    }
    // The original sky photograph contains a baked amber horizon glow even in
    // open fields. In deep night suppress only that dim warm haze: no effect on
    // stars above the horizon, neutral/cool snow or astronomical twilight.
    float photoNight=1.-smoothstep(-19.,-14.,cloud_info.value.y);
    float photoHorizon=1.-smoothstep(.018,.19,abs(ray.y));
    float photoWarm=smoothstep(.05,.35,max(base.r-base.b,0.)/max(base.r,.005));
    float photoLum=dot(base.rgb,vec3(.2126,.7152,.0722));
    float photoDiffuse=1.-smoothstep(.045,.15,photoLum);
    base.rgb*=mix(1.,.18,photoNight*photoHorizon*photoWarm*photoDiffuse);
    // Sky-only light pollution from a verified local cluster of actual point lights.
    // No model illumination, no artificial point sources and no daytime tint.
    float cityNight=1.-smoothstep(-13.,-5.,cloud_info.value.y);
    float cityHorizon=(1.-smoothstep(.0,.48,abs(ray.y)))*cityNight;
    float cityGlow=clamp(cloud_info.skyTime.y,0.,1.);
    base.rgb+=vec3(.050,.039,.028)*cityGlow*cityHorizon;
    // Decorative (not ephemeris data): rare satellites follow a short great-circle
    // arc, continuously moving in world space with no blinking or trail.
    float satNight=1.-smoothstep(-16.,-10.,cloud_info.value.y);
    if(satNight>.001 && weather<2.5 && abs(rain)<.001){
        vec2 axis=cloud_info.motion.zw;
        vec2 world=ray.x*axis+ray.z*vec2(axis.y,-axis.x);
        vec3 sight=normalize(vec3(world,ray.y));
        float dotAA=clamp(length(fwidth(sight))*.42,.00025,.0013);
        float orbitClock=cloud_info.skyTime.x;
        float satellite=0.;
#if NG_WEATHER_QUALITY >= 2
        const int passes=2;
#else
        const int passes=1;
#endif
        for(int i=0;i<passes;++i){
            float k=float(i),period=420.+k*107.;
            float timeline=max(0.,orbitClock-12.+k*73.);
            float epoch=floor(timeline/period);
            float t=mod(orbitClock-12.+k*73.,period);
            float lengthS=mix(85.,108.,hash21(vec2(epoch,k+203.)));
            if(t<lengthS){
                float heading=hash21(vec2(epoch,k+91.))*6.2831853;
                float elevation=mix(.55,1.10,hash21(vec2(epoch,k+31.)));
                vec3 mid=vec3(cos(heading)*cos(elevation),sin(heading)*cos(elevation),sin(elevation));
                vec3 tangent=vec3(-sin(heading),cos(heading),0.);
                float angle=(t-lengthS*.5)*.0105;
                vec3 target=mid*cos(angle)+tangent*sin(angle);
                float distanceToDot=length(sight-target);
                // Subpixel point: smoothing follows angular pixel size, never a disc.
                float dotLight=1.-smoothstep(.00022,.00052+dotAA,distanceToDot);
                float fade=smoothstep(0.,10.,t)*(1.-smoothstep(lengthS-15.,lengthS,t));
                satellite=max(satellite,dotLight*fade*mix(.40,.66,hash21(vec2(epoch,k+17.))));
            }
        }
        if(satellite>.001){
            // Night sky is a photograph: suppress in bright photographed cloud
            // areas and use the same drifting field for patchy cloud presets.
            float skyLum=dot(base.rgb,vec3(.2126,.7152,.0722));
            float occlusion=1.-smoothstep(.025,.10,skyLum);
            if(weather>.5){
                vec2 uv=world/(max(ray.y,0.)+.22)*2.65+cloud_info.motion.xy;
                float cloud=noise2(uv);
                occlusion*=1.-smoothstep(weather>1.5?.38:.62,weather>1.5?.59:.80,cloud);
            }
            base.rgb=mix(base.rgb,vec3(.78,.82,.87),satellite*satNight*occlusion*smoothstep(.04,.13,ray.y));
        }
    }
    if(rain>0.001){
        float flash=ngFlash(ngEnvironment.value.y,ngEnvironment.value.w);
        // A brief distant strike, anchored in world azimuth so it cannot rotate
        // with the photographed sky/sun. Same epoch and flash as thunder/audio.
        float thunder=ngThunder(ngEnvironment.value.y);
        if(thunder>0.0 && flash>0.012){
            float strike=floor((ngEnvironment.value.w-3.0)/(36.0-24.0*thunder));
            float center=ngRainHash(vec2(strike,17.1))*6.2831853-3.14159265;
            vec2 axis=cloud_info.motion.zw;
            vec2 world=ray.x*axis+ray.z*vec2(axis.y,-axis.x);
            float az=atan(world.y,world.x);
            float sector=atan(sin(az-center),cos(az-center));
            // Distant cloud illumination is strongest in the storm sector. Do not
            // turn an entire dark sky into the same flat white-grey colour.
            float nearStorm=(1.-smoothstep(.10,.70,abs(sector)))*(1.-smoothstep(.05,.70,max(ray.y,0.)));
            float scatter=flash*(mix(.065,.14,day)+nearStorm*mix(.16,.10,day));
            base.rgb=mix(base.rgb,vec3(.75,.82,.92),scatter);
            float top=mix(.13,.215,ngRainHash(vec2(strike,29.3)));
            float bottom=mix(.025,.050,ngRainHash(vec2(strike,43.7)));
            float y=clamp((ray.y-bottom)/(top-bottom),0.,1.);
            float edge=smoothstep(0.,.04,y)*(1.-smoothstep(.91,1.,y));
            // More small bends and a slight overall slant, not a coarse zigzag.
            if(abs(sector)<.08 && edge>0.0){
                float f=y*11.;
                float tilt=(ngRainHash(vec2(strike,25.9))-.5)*.032;
                float zig=mix(ngRainHash(vec2(floor(f),strike))-0.5,ngRainHash(vec2(floor(f)+1.0,strike))-0.5,fract(f))*.024+tilt*(y-.5);
                float x=abs(sector-zig);
                float bolt=1.-smoothstep(.00028,.00115,x);
                float glow=(1.-smoothstep(.0012,.0038,x))*.05;
                float shape=bolt+glow;
#if NG_WEATHER_QUALITY >= 1
                // A tiny fork begins on the main path, never a second broad stripe.
                float branchY=clamp((y-.35)/.26,0.,1.);
                float side=ngRainHash(vec2(strike,13.2))<.5?-1.:1.;
                float fork=zig+side*branchY*(.013+.007*ngRainHash(vec2(strike,31.9)));
                float branch=(1.-smoothstep(.00022,.00085,abs(sector-fork)))*smoothstep(.35,.38,y)*(1.-smoothstep(.54,.61,y))*.58;
                shape=max(shape,branch);
#endif
                float strength=clamp(shape*edge*flash*mix(2.15,1.30,day),0.,.91);
                base.rgb=mix(base.rgb,vec3(.94,.96,1.),strength);
            }
        }
        float streak=ngRainPattern(gl_FragCoord.xy,ngEnvironment.value.w,rain)*0.08;
        base.rgb=mix(base.rgb,base.rgb*0.76+vec3(0.24,0.25,0.26)*day,streak);
    }
    if(int(floor(ngEnvironment.value.y+.001))==13) base.rgb=mix(base.rgb,mix(vec3(.006,.009,.014),vec3(.55,.60,.64),day),clamp(ngEnvironment.value.w,0.,1.)); outColor=base;
})glsl";
                if(stage->stage==VK_SHADER_STAGE_FRAGMENT_BIT){
                    auto& src=stage->module->source;
                    auto at=src.find("void main(){");
                    if(at!=std::string::npos)src.insert(at,ngweather::shaderHelpers(ngQuality));
                }
                stage->module->code.clear();
            }
        }
        LOG_INFO("NG atmosphere animated sky layer active");
    }

    // Загружаем модель скайбокса
    QString model_filename = "sky.gltf";
    cfg.getString("Model", "Filename", model_filename);

    std::string model_path = fs.getDataDir();
    model_path = fs.combinePath(model_path, "models");
    model_path = fs.combinePath(model_path, "default-objects");
    model_path = fs.combinePath(model_path, model_filename.toStdString());

    if (!vsg::fileExists(model_path))
    {
        LOG_WARN("Failed to find skybox file: %s", model_path.c_str());
        return;
    }

    auto loaded = vsg::read(model_path, options);
    auto node = loaded.cast<vsg::Node>();
    if (!node)
    {
        LOG_WARN("Failed to load skybox model from file: %s", model_path.c_str());

        auto error = loaded.cast<vsg::ReadError>();
        if (error)
        {
            LOG_WARN(error->message.c_str());
        }

        return;
    }

    FindArraysVisitor fav;
    node->accept(fav);

    auto draw_commands = vsg::Commands::create();
    draw_commands->addChild(vsg::BindVertexBuffers::create(0, vsg::DataList{fav.positions, fav.tex_coords}));
    draw_commands->addChild(vsg::BindIndexBuffer::create(fav.get_indices()));
    draw_commands->addChild(vsg::DrawIndexed::create(fav.get_indices_size(), 1, 0, 0, 0));

    transform = vsg::MatrixTransform::create();
    transform->matrix = vsg::rotate(vsg::radians(90.0), vsg::dvec3{1.0, 0.0, 0.0});

    transform->addChild(draw_commands);
    state_group->addChild(transform);
}

void NewSkybox::init_textures(CfgReader& cfg, vsg::ref_ptr<vsg::Options> options)
{
    FileSystem& fs = FileSystem::getInstance();
    std::string textures_dir_path = fs.getDataDir();
    textures_dir_path = fs.combinePath(textures_dir_path, "models");
    textures_dir_path = fs.combinePath(textures_dir_path, "default-objects");
    textures_dir_path = fs.combinePath(textures_dir_path, "textures");

    // Читаем из конфига имена файлов текстур и их сезон, время суток
    QDomNode sec_node = cfg.getFirstSection("Texture");
    while (!sec_node.isNull())
    {
        QString texture_filename = "sky_day.bmp";
        cfg.getString(sec_node, "Filename", texture_filename);
        const std::string texture_path = fs.combinePath(textures_dir_path, texture_filename.toStdString());

        // Ищем файл текстуры
        if (!vsg::fileExists(texture_path))
        {
            LOG_WARN("Failed to find skybox texture file: %s", texture_path.c_str());

            sec_node = cfg.getNextSection();
            continue;
        }

        // Загружаем файл текстуры
        auto loaded = vsg::read(texture_path, options);
        auto data = loaded->cast<vsg::ubvec4Array2D>();
        if (!data)
        {
            LOG_WARN("Failed to load skybox texture from file: %s", texture_path.c_str());

            auto error = loaded->cast<vsg::ReadError>();
            if (error)
            {
                LOG_WARN(error->message.c_str());
            }

            sec_node = cfg.getNextSection();
            continue;
        }

        // Проверяем, что новая текстура совпадает по размеру с остальными
        if (!textures.empty())
        {
            auto texture = textures[0].texture;
            if ((data->width() != texture->width()) || (data->height() != texture->height()))
            {
                LOG_WARN("Failed to apply skybox texture from file: %s", texture_path.c_str());

                sec_node = cfg.getNextSection();
                continue;
            }
        }

        LOG_INFO("Loaded skybox texture from file: %s", texture_path.c_str());

        texture_t tt{};
        tt.texture = data;
        tt.filename = texture_filename.toStdString();

        if (!cfg.getDouble(sec_node, "SunAltitudeAngleAppearBegin", tt.angle_appear_begin) ||
            !cfg.getDouble(sec_node, "SunAltitudeAngleAppearEnd", tt.angle_appear_end) ||
            !cfg.getDouble(sec_node, "SunAltitudeAngleDisappearBegin", tt.angle_disappear_begin) ||
            !cfg.getDouble(sec_node, "SunAltitudeAngleDisappearEnd", tt.angle_disappear_end))
        {
            LOG_WARN("Failed to read sun altitude angles from config for skybox texture: %s", texture_path.c_str());

            sec_node = cfg.getNextSection();
            continue;
        }

        if ((std::abs(tt.angle_appear_begin) > 90.0) ||
            (std::abs(tt.angle_appear_end) > 90.0) ||
            (std::abs(tt.angle_disappear_begin) > 90.0) ||
            (std::abs(tt.angle_disappear_end) > 90.0) ||
            (tt.angle_appear_begin == tt.angle_appear_end) ||
            (tt.angle_disappear_begin == tt.angle_disappear_end))
        {
            LOG_WARN("Invalid sun altitude angles for skybox texture: %s", texture_path.c_str());

            sec_node = cfg.getNextSection();
            continue;
        }

        LOG_INFO("Loaded skybox texture: %s", texture_path.c_str());
        textures.emplace_back(tt);
        sec_node = cfg.getNextSection();
    }
}
