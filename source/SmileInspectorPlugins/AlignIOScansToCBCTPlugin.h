#pragma once

#include "ManualAlignViewportsHelper.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRICP.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVisualObject.h"
#include "MRViewer/MRAncillaryLabels.h"
#include "MRViewer/MRICPDialog.h"
#include "MRViewer/MRMoveObjectByMouseImpl.h"
#include "MRViewer/MRViewer.h"

#include <optional>

class AlignIOScansToCBCTPlugin
  : public SmileListenerPlugin<
        MR::MouseClickListener, MR::DragStartListener, MR::DragListener, MR::DragEndListener, MR::PostDrawListener>,
    public MR::PluginUpdateOr<MR::PluginCloseOnSelectedObjectRemove, MR::PluginCloseOnChangeMesh>
{
public:
    AlignIOScansToCBCTPlugin();
    virtual ~AlignIOScansToCBCTPlugin() noexcept;

    static AlignIOScansToCBCTPlugin* instance();
private:
    virtual std::string disableReason_() const override;
    virtual bool onMouseClick_( MR::MouseButton button, int modifiers ) override;
    virtual bool onDragStart_( MR::MouseButton button, int modifiers ) override;
    virtual bool onDrag_( int x, int y ) override;
    virtual bool onDragEnd_( MR::MouseButton button, int modifiers ) override;
    virtual void postDraw_() override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void visibilityOnEnable_() override;
    virtual void visibilityOnDisable_() override;
    virtual void viewportOnEnable_() override;
    virtual void viewportOnDisable_() override;
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    // What the mouse does in the manual mode: picking the points and moving the scans
    virtual void drawInfoPanelContent_( ImGuiContext* ) const override;
    virtual void createDialogStyle_() override;
    bool shouldClose_() const override;
    // The jaws to align are the active ones: one of them or both, switched as anywhere else
    virtual ActiveJaw::Usage jawUsage_() const override { return ActiveJaw::Usage::Both; }

    boost::signals2::scoped_connection dataConnection_;

    // Allow user to move or rotate floating objects (all at once)
    class MoveObjectByMouse : public MR::MoveObjectByMouseImpl
    {
        AlignIOScansToCBCTPlugin* parent_;
    public:
        MoveObjectByMouse( AlignIOScansToCBCTPlugin* parent ) : parent_( parent ) {}
    protected:
        virtual MR::ObjAndPick pickObjects_(
            std::vector<std::shared_ptr<MR::Object>>& objects, int modifiers ) const override;
    };
    friend class MoveObjectByMouse;
    MoveObjectByMouse moveByMouse_{ this };

    boost::signals2::connection historyConnection_;

    struct AlignIOScansToCBCTPluginParams
    {
        float distanceBetweenChinAndLowerJawTeethRootAlongZ = 0.f;
        float distanceBetweenIncisorTeethRootsAlongZ = 0.f;
        MR::Vector3f cbctFacialDirection;
        MR::Vector3f cbctOcclusalDirection;
        float voxelSizeForAlignment = 0.f;
        float initialAccurateDistanceThreshold = 0.f;
        int numExtraCandidatesForInitial = 3;
        float candidatesForInitialOffsetsStep = 1.f;
        float finalAccurateDistanceThreshold = 0.f;

        MLHELPERS_REFLECTED((distanceBetweenChinAndLowerJawTeethRootAlongZ)(distanceBetweenIncisorTeethRootsAlongZ)(cbctFacialDirection)(cbctOcclusalDirection)(voxelSizeForAlignment)(initialAccurateDistanceThreshold)(numExtraCandidatesForInitial)(candidatesForInitialOffsetsStep)(finalAccurateDistanceThreshold))
    } params_;

    static inline const AlignIOScansToCBCTPlugin::AlignIOScansToCBCTPluginParams& getConfigParams()
    {
        return MLHelpers::getConfig<
            AlignIOScansToCBCTPlugin::AlignIOScansToCBCTPluginParams,
            "technical.Plugins.AlignIOScansToCBCTPlugin.AlignIOScansToCBCTPluginParams">();
    }

    // --------------------------------------------------------------------------------------------
    // alignment-related private data

    enum class AlignMode
    {
        Auto,
        Manual
    };
    AlignMode alignMode_ = AlignMode::Auto;

    // --------------------------------------------------------------------------------------------
    // for manual alignment

    class AlignmentObject;

    // Helper structure to hold new added point
    struct AlignmentPoint
    {
        AlignmentObject* obj;
        int number;
        MR::Vector3f point; // Object space
    };

    void placePoint_( const AlignmentPoint& newPoint );

    // Transformation plan for current selection and points
    struct TransformPlan
    {
        // All involved objects
        std::vector<AlignmentObject*> fixedObjects, floatingObjects;
        // Pair of corresponding points in world coordinates
        struct Pair
        {
            MR::Vector3f fixed, floating;
        };
        // Used point pairs
        std::vector<Pair> pointPairs;
    };

    // Create transformation plan with current data and one new point (if any)
    TransformPlan getTransformPlan_( AlignmentPoint newPoint = { nullptr, 0, {} } );

    // Perform transformation according to plan
    // Returns transformation applied to floating objects
    MR::AffineXf3f transform_( const TransformPlan& plan );

    int newPointNumber_( bool fixed ) const;
    bool anyPointsPicked_() const;
    void deleteAllPoints_();

    void setupViewports_();

    void updateVisibility_();
    void orientCameraToObjects_( bool floatingOnly = false );

    ManualAlignViewports::FFPViewportsIds viewportIds_;
    std::vector<AlignmentObject> objects_;
    ManualAlignViewports::VisibilityBackup visibilityBackup_;

    // --------------------------------------------------------------------------------------------

    void updateObjectsForManualMode_();

    std::map<JawType, std::shared_ptr<MR::ObjectMesh>> floatingObjs_;

    // a jaw counts as aligned if it already was, or if it has been moved away from the position it opened with
    struct StateOnEnable
    {
        MR::AffineXf3f xf;
        bool aligned = false;
    };
    std::map<JawType, StateOnEnable> stateOnEnable_;

    std::shared_ptr<MR::Mesh> mergedMesh_;
    void initObjects_();
    void deInitObjects_();

    // shows and selects for moving the chosen jaws only, after the choice has changed
    void updatePluginStateWithNewJawOption_();
    void updateSelectedJawTypesVisibility_() const;

    void updateSelectedJawTypesToAlign_();
    void resetAlignData_();

    void saveXfsToDataModel_();
    void updateAlignedToCbctFlags_() const;
    void drawAutoAlignDialog_();
    void drawManualAlignDialog_();

    // an average scan normal
    MR::Vector3f calculateInitialOcclusal_( const JawType jawType ) const;
    // options: 1. pre-defined direction in the setup-plugin; 2. approximated plane with crowns' centers; 3. an average
    // scan normal
    MR::Vector3f calculateOcclusal_() const;
    // options: 1. pre-defined direction in the setup-plugin; 2. average buccal; 3. normalized difference between scans'
    // mass center and scans' bounding box center
    MR::Vector3f calculateFacial_() const;

    MR::Mesh createJawScanMeshToAlignWithoutCrowns_( const MR::Mesh& scan ) const;
    // might be for both jaws, in a very initial position
    MR::Mesh collectMeshToAlign_( const std::vector<JawType>& jawsToAlign ) const;
    bool createJawMeshesToAlignMap_() const; // in a very initial position
    mutable std::map<JawType, std::shared_ptr<MR::Mesh>> jawMeshesToAlignMap_; // cached, in a very initial position

    std::shared_ptr<const MR::Mesh> cbctMeshToAlign_;
    MR::Mesh createCbctMeshToAlignTo_() const;

    MR::AffineXf3f calculateRoughScansXfToCbct_() const;

    MR::ICPProperties getAccurateICPProps_( const float distThreshold ) const;
    MR::AffineXf3f calculateAccurateScanXfToCbct_(
        const MR::AffineXf3f& initialXf, const float distThreshold, const JawType jawToAlign );

    void autoAlignScansToCbct_();
    void alignScansToCbctAfterManualAdjustment_();
};
