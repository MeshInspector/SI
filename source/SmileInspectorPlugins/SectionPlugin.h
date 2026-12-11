#pragma once

#include "exports.h"

#include "MRMesh/MRBox.h"
#include "MRMesh/MRPlane3.h"
#include "MRViewer/MRPlaneWidget.h"
#include "MRViewer/MRStatePlugin.h"
#include "MRViewer/MRViewer.h"

#include <imgui.h>

#include <unordered_map>
#include <unordered_set>

namespace ObjectSection
{

using namespace MR;

// ribbon key: own while one of the same name may be registered too
inline constexpr const char* cItemName = "SI Object Section";

class SMILEINSPECTORPLUGINS_CLASS SectionPlugin : public StateListenerPlugin<PreDrawListener>,
    public SceneSelectionChangeRestart
{
using ImPolyline = std::vector<ImVec2>;
public:
    SMILEINSPECTORPLUGINS_API SectionPlugin();

    // get unique instance of this plugin
    SMILEINSPECTORPLUGINS_API static SectionPlugin* instance();

    SMILEINSPECTORPLUGINS_API virtual void drawDialog( ImGuiContext* ctx ) override;

    SMILEINSPECTORPLUGINS_API virtual bool blocking() const override { return false; }

    SMILEINSPECTORPLUGINS_API virtual std::string isAvailable( const std::vector<std::shared_ptr<const Object>>& obj ) const override;

    // resets plane that was previously setup
    SMILEINSPECTORPLUGINS_API void undefinePlane();

    // sets section plane
    SMILEINSPECTORPLUGINS_API void setPlane( const Plane3f& plane );

    SMILEINSPECTORPLUGINS_API void showSelectedOnlyInSectionWindow( bool showSelectedOnly );

    // enable or disable applying section window colors to objects in scene
    SMILEINSPECTORPLUGINS_API void enableRecoloringInScene( bool on );

    using GetColorFunction = std::function<Color( std::shared_ptr<VisualObject> obj, int id )>;

    // this function is used to get color of section line in ImGui section window
    // Color( const VisualObject* obj, int id ):
    //    obj - object that will be recolored (can be nullptr in special cases)
    //    id  - number of object in iteration list (-1 means "distance" metric)
    GetColorFunction recolorFunction;

    // this value is used to draw section lines with ImGui (this value should not be scaled with `UI::scale()`, it is scaled inside)
    float sectionLinesWidth = 2.0f;
    // this value is used to draw section points with ImGui (this value should not be scaled with `UI::scale()`, it is scaled inside)
    float sectionPointsSize = 8.0f;
protected:
    virtual bool onEnable_() override;
    virtual bool onDisable_() override;

private:
    void drawMainDialog_();

    void preDraw_() override;

    void updateXfs_();

    void updateSections_();
    void updatePolylines_();
    void updatePoints_();
    void updateSegments_();

    void setupFrameBorder();
    void updateFrameBorder();

    void drawSections_();

    void pickDistancePoint_( Vector2f pick );

    void drawDistance_();

    void resetView_();

    void fitFrame_();

    void drawSectionWindow_();

    bool animation_ = false;
    bool autoRepeat_ = false;
    float animationSpeed_ = 0.1f;

    void visuallyClipAllObjectsByPlane_( bool clip );

    void restoreColors_();
    void filterNewColorsMap_();

    /// all currently selected or selectable objects
    std::vector<std::shared_ptr<VisualObject>> objects_;

    /// this vector is not empty only when the plugin is disabled, and it stores pointers on last objects_
    std::vector<std::weak_ptr<VisualObject>> oldObjects_;

    std::vector<Color> backupColors_;
    std::array<uint16_t, 32> numTakenColors_;
    struct TakenColor
    {
        Color color;
        uint8_t id{ 0 }; // [0-32]
    };
    // we want to keep same colors for recolored objects even if we change selection, thats why we keep all "alive" objects color saved even when the tool is closed
    // but we don't want to take ownership of them
    std::map<std::weak_ptr<VisualObject>, TakenColor,std::owner_less<std::weak_ptr<VisualObject>>> newColors_;
    std::unordered_set<std::shared_ptr<VisualObject>> clippedByPlaneObjs_;
    std::vector<AffineXf3f> objectsWorldXf_;
    Box3f allObjectsWorldBox_;

    std::shared_ptr<ObjectLines> frameBorder_;

    std::vector<std::vector<ImVec2>> storedPoints_;
    std::vector<std::vector<ImVec2>> drawPoints_;
    std::vector<ImU32> pointsColors_;
    std::vector<ImU32> pointsReColors_;

    std::vector<std::vector<ImVec4>> storedSegments_;
    std::vector<std::vector<ImVec4>> drawSegments_;
    std::vector<ImU32> segmentsColors_;
    std::vector<ImU32> segmentsReColors_;

    std::vector<ImPolyline> storedPolylines_;
    std::vector<ImPolyline> drawPolylines_;
    std::vector<ImU32> polylinesColors_;
    std::vector<ImU32> polylineReColors_;
    std::vector<size_t> parentObjects_;

    AffineXf3f lastPlaneTransform_;

    void recolorObjectsInScene_( bool recolor );

    bool recoloringAffectScene_{ false };
    bool showSectionWindow_{ true };
    bool isRecolored_{ true };
    bool autoFit_{ true };
    std::vector<std::shared_ptr<VisualObject>> sectionedObjects_;
    std::vector<ImU32> sectionedNameColors_;

    std::vector<Color> objectSectionColors_;

    Vector2f sectionPos_; // screen center of section window
    float sectionScale_{0.0f};
    Vector2f addSectionPos_;
    float addSectionScale_{1.0f};

    bool clipObjects_ = true;
    bool showDistance_ = false;
    Vector2f distancePoint1_;
    Vector2f distancePoint2_;
    bool pickFirst_ = true;

    bool showPlaneByDefault_{ false };
    bool showSelectedOnlyInSectionWindow_{ true };

    std::vector<boost::signals2::connection> isoChangeConnections_;
    std::vector<boost::signals2::connection> xfChangedConnections_;
    std::vector<boost::signals2::connection> dataChangedConnections_; // Mesh/points/etc.

    PlaneWidget planeWidget_;

    static void resizeCallback_( ImGuiSizeCallbackData* data );
};

} // namespace ObjectSection
