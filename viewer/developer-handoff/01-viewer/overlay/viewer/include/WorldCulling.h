#ifndef WORLD_CULLING_H
#define WORLD_CULLING_H

#include <map>
#include <vsg/nodes/Switch.h>
#include <vsg/nodes/Group.h>
#include <vsg/core/Inherit.h>
#include <vsg/core/Object.h>
#include <vsg/core/ref_ptr.h>
#include <vsg/maths/vec3.h>
#include <vsg/maths/sphere.h>

namespace vsg
{
    class Node;
    class Group;
    class CullGroup;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
class WorldCulling final : public vsg::Inherit<vsg::Object, WorldCulling>
{
public:
    WorldCulling(double in_tile_size_0 = 4000.0, double in_tile_size_1 = 32000.0);

    vsg::ref_ptr<vsg::Group> world_root;

    /// Добавить node в сцену; отсечение видимости этого узла будет исходить
    /// из расчёта, что он располагается в тайле, содержащем координату point
    // radius < 0: unknown or safety-relevant scenery, never weather culled.
    void add(const vsg::dvec3 point, vsg::ref_ptr<vsg::Node> node, double radius=-1.0,bool memoryEligible=false);

    struct VisibilityStats {
        double configured=0.0,limit=0.0,hardwareLimit=0.0;
        size_t managedTiles=0,enabledTiles=0,hiddenTiles=0,pendingReveals=0,revealed=0;
        size_t managedPlacements=0,preservedPlacements=0;
    };
    const VisibilityStats& updateWeatherVisibility(vsg::dvec3 eye,double configured,
        bool winter,int preset,double snow,int quality,double dt,double memoryLimit=0.0,double fogStrength=1.0);
    const VisibilityStats& visibilityStats()const noexcept{return weatherStats;}

private:

    /// Индексы тайлов
    using tile_index_t = std::tuple<int, int, int>;
    /// Хранилище крупномасштабных узлов отсечения, сортированное по индексам тайлов
    using tile_map_0_t = std::map<tile_index_t, vsg::ref_ptr<vsg::CullGroup>>;
    /// Хранилище мелкомасштабных узлов отсечения, сортированное по индексам тайлов;
    /// в каждом мелкомасштабном хранилище - своё крупномасштабное
    using tile_map_1_t = std::map<tile_index_t, std::pair<vsg::ref_ptr<vsg::CullGroup>, tile_map_0_t>>;

    tile_map_1_t tiles;

    // Microtiles contain only bounded static scenery. Their graph references
    // are permanent; enabling/disabling never removes a PagedLOD or its cache.
    struct WeatherTile {
        vsg::dvec3 center;
        double radius=0.0;
        vsg::ref_ptr<vsg::CullGroup> group;
        bool memoryEligible=false;
    };
    std::map<std::tuple<tile_index_t,tile_index_t,bool>,WeatherTile> weatherTiles;
    VisibilityStats weatherStats;
    vsg::dvec3 lastWeatherEye{};
    double lastScannedLimit=0.0,lastScannedMemory=0.0,currentWeatherLimit=0.0,weatherScanAge=1.0;
    bool weatherLimited=false;
    void restoreWeatherTiles();

    /// Размер крупномасштабной сетки
    double tile_size_0 = 4000.0;
    /// Размер мелкомасштабной сетки
    double tile_size_1 = 32000.0;

    /// Индекс тайла для сетки размером tile_size в точке с координатами point
    tile_index_t get_index(const double tile_size, const vsg::dvec3 point) const;
    /// Ограничивающая сфера для тайла index на сетке размером tile_size
    vsg::dsphere get_bound(const double tile_size, const tile_index_t index) const;
};

#endif // WORLD_CULLING_H
