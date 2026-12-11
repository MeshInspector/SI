#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/HistoryActions.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModelUtils/LibrariesTeethManager.h"

#include "Geometry/BoundaryConcaveFaces.h"
#include "Geometry/FixSelfIntersections.h"
#include "Geometry/ObjectsNonSolidTransformation.h"
#include "Geometry/RegistrationParams.h"

#include "MRMesh/MRMeshFwd.h"

class ExperimentalCompassPlugin;
struct MatchTeethDialogStyle;

struct occlusalBoundingBoxFaceMatchParams
{
    // is uniform tooth rescale need during initial occlusal bounding box compare
    bool rescale = true;

    MLHELPERS_REFLECTED (( rescale ))
};

struct LaplacianParams
{
    // what number of points with teeth should be taken for projection onto the crown with Laplacian.
    // Each i-th point is taken
    int sampling = 4;

    // mesh boundary offset in triangles
    int shrinkFromBoundary = 2;

    // When true, uses getBoundaryConcaveFaces instead of shrinkFromBoundary for boundary detection.
    bool useBoundaryConcaveFaces = false;

    MLHELPERS_REFLECTED (( sampling ) (shrinkFromBoundary) (useBoundaryConcaveFaces) )
};

struct MarginRegionOnToothByToothScanParams
{
    int crownBoundarySizeInTriangles = 1;
    float crownProjectionOnToothDilateDistanceWithCrown = 1.0;
    float crownProjectionOnToothDilateDistanceWithoutCrown = 1.0;

    // When true, uses getBoundaryConcaveFaces instead of shrinkFromBoundary for boundary detection.
    bool useBoundaryConcaveFaces = false;

    MLHELPERS_REFLECTED( (crownBoundarySizeInTriangles) (crownProjectionOnToothDilateDistanceWithCrown) (crownProjectionOnToothDilateDistanceWithoutCrown) (useBoundaryConcaveFaces) )
};

struct CrownDetectionParams
{
    // maximum distance to use projectPoint to detect Interproximal Contacts area
    float maxDistanceForProjectPoint = 0.3f;
    // maximum distance to use intersectRay to detect Interproximal Contacts area
    float maxDistanceForIntersectRay = 1.2f;

    int ipRegionFillExpand = 7;
    int ipRegionFillShrink = 6;

    MLHELPERS_REFLECTED( 
                (maxDistanceForProjectPoint)
                (maxDistanceForIntersectRay)
                (ipRegionFillExpand)
                (ipRegionFillShrink)
            )
};

struct InterproximalIntersectionLaplacianParams
{
    // [mm] after relax we will use laplacian to tiny adjust IP contact. It is a dilate (expant in [mm])  rise
    // of a region around closest point.  `laplacianIPAdjustExpandHops` will implement for the same bitset
    float laplacianIPAdjustDilateMM = 2.0f; // [mm]

    // The same effect as in `laplacianIPAdjustDilateMM`. Expand in triangles region of IP contact for tine
    // laplacian IP adjust. Expand  intersections spot for fix IPA in case of intersections  (will not include
    // a crown type )
    int laplacianIPAdjustExpandHops = 12;

    // For exceed an area of a contact spot we create an artificial intersection teeth intersection.
    // It will be implement for contacts which is greater then `maxDistanceForUseArtificialIntersection`
    float artificialIntersectionForPositiveContacts = 0.1f;

    //  Use `artificialIntersectionForPositiveContacts` for more less significant IP contact only.
    float maxDistanceForUseArtificialIntersection = 0.1f;
    MLHELPERS_REFLECTED(                 
                (laplacianIPAdjustDilateMM)
                (laplacianIPAdjustExpandHops)
                (artificialIntersectionForPositiveContacts)
                (maxDistanceForUseArtificialIntersection))
};

struct InterproximalAreaDetectionParams
{
    // maximum distance for use  projctPoint for detect Interproximal Contacts area
    float maxDistanceForProjectPoint = 0.3f;
    // maximum distance for use  intersectRay for detect Interproximal Contacts area
    float maxDistanceForIntersectRay = 1.2f;

    int ipRegionShrinkSize = 2;

    MLHELPERS_REFLECTED( 
                (maxDistanceForProjectPoint)
                (maxDistanceForIntersectRay)
                (ipRegionShrinkSize)
            )
};

struct PostFixIntersectionIPRegionBoundarySmoothParams
{
    bool enabled = true;

    // Expand boundary region by this number of vertex hops before relax.
    int expandHops = 2;

    // Number of relax iterations for the expanded boundary region.
    int relaxIterations = 5;

    // Use keep-volume relax instead of regular relax.
    bool keepVolume = true;

    // For MeshRelax move all region vertices with exactly three neighbor vertices
    // in the center of the neighbors.
    bool hardSmoothTetrahedrons = false;

    MLHELPERS_REFLECTED(
        ( enabled )
        ( expandHops )
        ( relaxIterations )
        ( keepVolume )
        ( hardSmoothTetrahedrons )
    )
};

struct FixInterproximalIntersectionParams
{
    InterproximalAreaDetectionParams interproximalAreaDetectionParams;

    // IP contact less than this value will be automatically fixed in Matching tool
    float maximumDistanceForAutoFixIntersection = 0.2f;

    // Number of relax IP region for resolve negative IP contact, for every loop we will check colliding triangles.
    int relaxHops = 10;
    int relaxLoops = 20;

    // last stage is a laplacian attraction of IP region. If could be detected with non smooth edges.
    // So use expandShink filter for smooth boundary
    int expandShinkHopsForIPArea = 3;

    // last stage is a laplacian attraction of IP region. Relax it before laplacian.
    int relaxHopsBeforeLaplacian = 20;

    // For MeshRelax move all region vertices with exactly three neighbor vertices in the center of the neighbors
    bool hardSmoothTetrahedrons = false;

    // 0 means do not use `Force` IP intersection fix. `Force` means use `Crown` area on tooth for fix IP
    // intersection, expand ipVerstFreeFromCrownTooth and try to fix intersection using relax
    // one more time
    int forceFixIpMaxExpandHops = 2;

    InterproximalIntersectionLaplacianParams interproximalIntersectionLaplacianParams;

    PostFixIntersectionIPRegionBoundarySmoothParams postFixIntersectionIPRegionBoundarySmoothParams;

    MLHELPERS_REFLECTED( (interproximalAreaDetectionParams)
                             (hardSmoothTetrahedrons)
                             (maximumDistanceForAutoFixIntersection) 
                             (relaxHops)
                             (relaxLoops)
                             (interproximalIntersectionLaplacianParams)
                             (expandShinkHopsForIPArea)
                             (relaxHopsBeforeLaplacian)
                             (forceFixIpMaxExpandHops)
                             (postFixIntersectionIPRegionBoundarySmoothParams)
        )
};

struct RelaxToothParams
{
    enum class UsedRegion
    {
        FullMesh,
        FullCrownBoundary,
        CrownBoundaryOnRoot
    };
    UsedRegion regionType = UsedRegion::FullMesh;
    int relaxCount = 1;
    bool keepVolume = true;

    MLHELPERS_REFLECTED ((relaxCount)(keepVolume)(regionType))
};

struct OneDimensionalRescaleParams
{
    // Final extra multiplier applied after matching tooth size to crown size
    // along the selected axis. i.e. 1.0f  - match crown size exactly, 1.1f  - make tooth 10 percent larger than crown,
    // 0.9f  - make tooth 10 percent smaller than crown
    float targetToSourceMultiplier = 1.0f;
    bool transform = true;
    MLHELPERS_REFLECTED( ( targetToSourceMultiplier ) (transform) )
};

struct MatchingToolMethodsParams
{
    occlusalBoundingBoxFaceMatchParams occlusalBoundingBoxFaceMatch;
    RegistrationParams registration;
    RegistrationParams rescale;
    RegistrationParams rescaleBucalDistal;

    OneDimensionalRescaleParams rescaleBuccalLingualParams;
    OneDimensionalRescaleParams rescaleMesialDistalParams;

    LaplacianParams laplacianFullCrownParams;
    LaplacianParams laplacianBoundaryParams;

    Geometry::ProjectPointObjectTransformationParams projectPointObjectTransformationParams;
    Geometry::ProjectPointObjectTransformationParams intersectRayObjectTransformationParams;

    RelaxToothParams relaxStrongParams;
    RelaxToothParams relaxSoftParams;
    RelaxToothParams relaxKeepVolumeStrongParams;
    RelaxToothParams relaxKeepVolumeSoftParams;
    RelaxToothParams relaxBoundaryRegionParams;
    RelaxToothParams relaxBoundaryRegionRootPartParams;

    FixSelfIntersections::RelaxCreasesParams fixCreasesParams;
    FixSelfIntersections::RelaxSelfIntersectionsParams fixSelfIntersectionsParams;
    FixSelfIntersections::RelaxSpikesParams fixSpikeParams;
    FixInterproximalIntersectionParams fixInterproximalIntersectionParams;

    CrownDetectionParams crownDetectionParams;
    MarginRegionOnToothByToothScanParams marginRegionOnToothByToothScanParams;

    GeometryUtils::BoundaryConcaveFacesParams boundaryConcaveFacesParams;

    MLHELPERS_REFLECTED(
            ( occlusalBoundingBoxFaceMatch )

            ( registration )                   
            ( rescale )  
            ( rescaleBucalDistal )

            ( rescaleBuccalLingualParams )
            ( rescaleMesialDistalParams )

            ( laplacianFullCrownParams ) 
            ( laplacianBoundaryParams )

            ( projectPointObjectTransformationParams )
            ( intersectRayObjectTransformationParams )
            
            ( relaxStrongParams )
            ( relaxSoftParams )
            ( relaxKeepVolumeStrongParams )
            ( relaxKeepVolumeSoftParams )
            ( relaxBoundaryRegionParams )
            ( relaxBoundaryRegionRootPartParams )

            ( fixSelfIntersectionsParams )
            ( fixCreasesParams )
            ( fixInterproximalIntersectionParams )
            ( crownDetectionParams )
            ( fixSpikeParams )

            (marginRegionOnToothByToothScanParams)

            (boundaryConcaveFacesParams)
        )
};

namespace MatchingTools
{

bool fixSelfIntersectionsOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const FixSelfIntersections::RelaxSelfIntersectionsParams& fixSelfIntersectionsParams );

bool fixSpikesOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const FixSelfIntersections::RelaxSpikesParams& fixSpikeParams );

bool fixCreasesOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const FixSelfIntersections::RelaxCreasesParams& fixCreasesParams );

bool fixIntersectionsForContact(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid1, const ToothID& tid2,
    const FixInterproximalIntersectionParams& fixInterproximalIntersectionParams, const bool autoMode = false,
    const bool force = false );

void addHistoryCheckPoint(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& selectedTid, const std::string& checkPointName );

// Table of buttons, one for IP contact of each pair of neighbours; no header of its own, caller places it
void drawFixIntersectionTable(
    const std::shared_ptr<DataModel::JawPair>& jawPair, std::function<void( ToothID tid1, ToothID tid2 )> apply );

bool fixAllTopologicalProblemsOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const MatchingToolMethodsParams& methodsParams );

} // namespace MatchingTools

class MatchTeethPlugin : public SmileListenerPlugin<MR::MouseDownListener>
{
public:
    MatchTeethPlugin();
    virtual ~MatchTeethPlugin();

    SMILEINSPECTORPLUGINS_API static MatchTeethPlugin* instance();

    boost::signals2::signal<void()> signalShowAllTeeth;
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;
    // IWorkflowState
    // for Next workflow step
    // return Work with hasWork false if no work for plugin and true if has work to do and callback for next step (task)
    // if exists
    virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;

    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual bool hasSimpleInterface_() const override { return true; }
    // short form and Simple tab: library, matching and reset
    void drawSimpleContent_();
    // full form only: every tool of matching, intersections table and developer tools
    void drawAdvancedContent_();
    // reset of matching, in both tabs
    void drawResetButton_();
    // how to set up tooth orientation baselines by hand
    virtual void drawInfoPanelContent_( ImGuiContext* ) const override;
    // Matching works on both jaws whatever is chosen
    virtual ActiveJaw::Usage jawUsage_() const override { return ActiveJaw::Usage::FixedBoth; }
    virtual void visibilityOnEnable_() override;
    virtual void visibilityOnDisable_() override;
    virtual void selectionOnEnable_() override;

    void switchToInitialStage_();
    void setupMRS_();
    void resetMRS_();

    void createRoots_();
    std::shared_ptr<MR::Mesh> createRootForCrown_(
        const std::shared_ptr<DataModel::Crown>& crown, const MR::Vector3f& occlusalDir );
    void createToothObj_(
        std::shared_ptr<MR::Mesh> toothMesh, const std::shared_ptr<DataModel::Crown>& crown,
        const MR::Vector3f& occlusalDir, const std::shared_ptr<DataModel::JawScan>& jaw );
    void setupVisibility_();

    /////////////////////////////
    // Main matching functions //
    /////////////////////////////

    // Remove given tooth from case.
    bool removeToothFromCase( const ToothID& tid );

    // Just copy library tooth into case.
    void loadTeethFromLibrary_( const JawType jawType = JawType::Unknown );

    // Fix tooth SelfIntersection
    bool fixSelfIntersections( const ToothID& tid );

    // Calculate and fix ( try to relax all creases edges
    bool fixCreases( const ToothID& tid );

    // Just remove all teeth from case (both upper and lower jaw)
    bool removeAllTeethFromCase();

    // Calculate crown -> tooth xf for givenParameters
    MR::AffineXf3f getRegistrationXf( const ToothID& tid, bool needRescale, const RegistrationParams& params );

    // Call getRegistrationXf and remove Occlusial scaling / in jawPair coordinate system /
    MR::AffineXf3f getRegistrationXfBuccalDistalScalingOnly(
        const ToothID& tid, bool needRescale, const RegistrationParams& params );

    // Initial alignment of teeth, using O/F direction of Case and Library JawPairs
    bool alignJawPair( const ToothID tid, const std::shared_ptr<DataModel::Tooth>& libraryTooth );

    // Reset given tooth. I.e. remove it from case and reload library tooth.
    bool resetTooth( const ToothID& tid );

    /// Matching work flow functions

    // takes bounding boxes of tooth and crown and match occlusal face of it
    bool occlusalBoundingBoxFaceMatch( const ToothID& tid );

    // takes tooth and fit it to crown
    // The most important function for the correct transfer of the anatomical base of the tooth.
    bool registration( const ToothID& tid );
    bool registration( const ToothID& tid, bool needRescale, const RegistrationParams& params );

    // Originally used for attract top occlusal point of tooth mesh to top occlusal point of crown mesh into
    // MatchTeeth procedure directly after `Fit` i.e. registration method. It is need due to the peculiarity of the
    // registration procedure, which can shift the cutting (incisal)  edge of the anterior teeth significantly up or
    // down if the thickness of the tooth and crown differ. The effect is especially noticeable on the incisors, where
    // the cutting (incisal) edge is very small in area
    bool laplacianTopocclusalToothPointDeformation( const ToothID& tid );

    // Attempt to pull some (not all [ sampling ]) tooth points to the crown using Laplacian. Intermediate, softer step
    // before projectPointTransformaion to avoid mesh self-intersections in projectPointTransformaion step
    bool laplacianFullCrownDeformation( const ToothID& tid );

    // Attempt to pull some (not all [ sampling ]) of the tooth points that project onto the crown boundary directly to
    // the crown itself using Laplace. Intermediate, softer step before projectPointTransformaion to avoid mesh
    // self-intersections during the projectPointTransformaion step
    bool laplacianBoundaryDeformation( const ToothID tid );

    // The algorithm projects points of one mesh onto another. This is usually used to project tooth points onto the
    // crown. Therefore, we will further call the reference a scan and the target a tooth. The greatest difficulty here
    // is processing the boundary,  when many points of the tooth that should formally already be in the root or in the
    // IP region are projected directly onto the crown boundary.Forming various folds.We make two types of projection,
    // one through `ProjectPoint`, and the other through `IntersectRay`. `IntersectRay` is used to check that the tooth
    // normal at the projected point is directed so that the ray fired from the point hits the crown, and not past it.
    // If this ray hits the crown( at the required distance ), then we project this point, otherwise we relax the point
    // many times.This approach allows us to avoid most of the problems with projection onto the crown boundary.
    bool perPointsTransformation( const ToothID tid, bool useIntersectRay );

    // Calculate FaceBitSet of teeth which is represents crown part of a tooth
    bool calculateAndSetTeethCrowns( const ToothID tid );
    MR::FaceBitSet calculateToothCrownFaces( const ToothID tid );
    MR::VertBitSet getMarginRegionOnToothByToothScan( const ToothID tid, bool onRootPartOnly );
    // Creates an archForm in case;
    void createArchForm();

    // Fit with into all 3 coordinates  scaling
    bool rescale( const ToothID& tid );

    // Fit with scaling into Buccal Distal, i.e.
    // Calculate ICP tooth registration with allowed rescale, and then set occlusial scaling=1
    bool rescaleBuccalDistal( const ToothID& tid );

    // Rescale w/o fit (registration) across given axis
    bool rescaleBuccalLingual( const ToothID& tid );
    bool rescaleMesialDistal( const ToothID& tid );
    bool rescaleOneAxis( const ToothID& tid, const MR::Vector3f axisDir, const OneDimensionalRescaleParams& params );

    // Detect and fix spikes on given tooth
    bool fixSpikes( const ToothID& tid );

    // call all topological healing process. Self Intersections, Spikes, probably etc in future.
    bool fixAllTopologicalProblems( const ToothID& tid );

    enum class MatchingActions
    {
        resetTooth, // Reset given tooth. I.e. remove it from case and reload library tooth.
        occlusalBoundingBoxFaceMatch, // takes bounding boxes of tooth and crown and match occlusal face of it
        registration, // ICP transformation of tooth to crown
        rescale, // ICP tooth registration with allowed rescale
        rescaleBuccalDistal, // Calculate ICP tooth registration with allowed rescale, and then set occlusual scaling=1
        rescaleBuccalLingual, // One dimensions rescaling across BuccalLingual axis
        rescaleMesialDistal, // One dimensions rescaling across MesialDistal, axis
        laplacianFullCrownDeformation, // attempt to pull tooth points to the crown using Laplacian
        laplacianBoundaryDeformation, // attempt to  pull some (not all [ sampling ]) of the tooth points that project
                                      // onto the crown boundary
        laplacianTopOcclusalToothPointDeformation, // top occlusal point of tooth attraction to top occlusal point
                                                   // of crown
        projectPointTransformation, // project point, with some checks points of teeth onto crown.
        intersectRayTransformation, // project point (using intersect ray), with some checks points of teeth onto crown.

        calculateToothCrown, // calculate tooth crown part f.bitset using comparative of matched tooth with object
                             // `crown`

        relaxBoundaryRegion, // Smooth boundary Regions on teeth only
        relaxBoundaryRegionRootPart, // Smooth boundary Regions on teeth only

        /// teeth postProcessing, without crown
        relaxToothStrong, // relax teeth mesh with no keep volume option with strong (many times) params
        relaxToothSoft, // relax teeth mesh with no keep volume option with soft (many times) params
        relaxToothKeepVolumeStrong, // relax teeth mesh with enabled keep volume option with strong (many times) params
        relaxToothKeepVolumeSoft, // relax teeth mesh with enabled keep volume option with soft (many times) params
        fixSelfIntersections, // find and fix self intersections using mesh relax
                              // in a region of self colliding triangles
        fixSpikes, // find and fix spikes
        fixCreases, // find and fix creases
        fixAllTopologicalProblems, // group action. Call fixSelfIntersections,fixSpikes and may be more in future.
        _count
        // ....
    };

    std::unordered_map<MatchingActions, std::function<void( ToothID tid )>> matchingActions_;

    // function for fill matchingActions_ map, and prepare plugin to normal work of processAction method
    void setupMatchingActions();

    std::mutex progressMutex_;
    std::atomic<size_t> currentStep_ = 0;
    std::atomic<size_t> stepsCount_ = 0;
    // process given action, based on selectedTid_, in case of it valid process, just particular tooth, overvise
    // process all teeth in case in parallel
    void processAction(
        MatchingActions action, bool parallel = true, bool drawNotification = true,
        const JawType jawType = JawType::Unknown, MR::ProgressCallback progressCb = {},
        bool runBeforeAfterCallbacks = true );

    ToothID selectedTid_ = ToothID();
    // What was shown before one tooth was isolated by click on it; click in empty space brings it back
    struct ShownBeforeIsolation
    {
        DentalBitset teeth;
        DentalBitset crowns;
    };
    std::optional<ShownBeforeIsolation> shownBeforeIsolation_;

    std::shared_ptr<DataModel::JawPair> jawPair_;
    std::function<void()> callbackActionBefore_;
    std::function<void()> callbackActionAfter_;
    std::vector<MR::RibbonMenuItem*> enabledPlugins_;

    // smooth tooth or it crown using relax.
    bool relaxTooth( const ToothID& tid, const RelaxToothParams& relaxToothParams );

    // Fix teeth intersections block
    // In force mode we do not protect crown and use full mesh for resolve IP contact.
    // In auto mode we automatically fix IP contacts less then param `maximumDistanceForAutoFixIntersection` setup
    bool fixIntersections(
        const ToothID& tid1, const ToothID& tid2, const bool autoMode = true, const bool force = false );

    MatchingToolMethodsParams params_;

    // store action and configuration for given method;
    struct MatchingStep
    {
        MatchingActions action;
        // TODO some configuration.
        MLHELPERS_REFLECTED (( action ))
    };
    using MatchingSteps = std::vector<MatchTeethPlugin::MatchingStep>;

    // Try automatically resolve all IP contacts
    bool autoFixIntersection();
    std::function<void()> autoFixIntersectionAction_( std::function<void()> mainThreadPostProcessing );

    // Main method. Reads the config, based on it, makes several successive steps for solid and non-solid transformation
    // of the tooth. In each of the steps, one of the methods described in MatchingActions will be executed, the
    // executable methods for which are stored in:
    // std::unordered_map<MatchingActions, std::function<void( ToothID tid )>> matchingActions_;
    bool matchTeeth();
    std::function<void()> matchAction_( std::function<void()> mainThreadPostProcessing );

    // Make to action by one call. Match teeth and fix Intersections
    bool matchAndFixIntersection_();

    //////////////////////////////////////
    // Supplementary workflow functions //
    //////////////////////////////////////

    void enableIPContacts_( const bool enabled );
    void enagleTeethBasisEditPlugins_( const bool enable ) const;
    void enableGingiva_( const bool enabled, const bool visible = false ) const;
    void resetMargins_() const;
    void colorizeObjectsCrown_( const bool selected ) const;
    void selectPickedTooth_();
    void selectPickedToothId_( const ToothID tid );
    void addHistoryCheckPoint_( const std::string& chechPointName ) const;
    void selectTeethCrownRegion_() const;
    void drawFixIntersectionTable_();
    // the common end of every whole matching run: teeth marked matched, helpers back, roots cut
    void finishMatchingRun_( bool fixIntersectionAttempted );
    void cutRootsByGingiva_();

    /////////////////////////////////////
    // workFlow
    bool fixIntersectionAttempt_ = false;
    bool teethExistBeforeMatching_ = true; // matching forces Exist, the roots cut is right only when it changed nothing
    /////////////////////////////////////

    // Library selector support
    struct UsedLibrary
    {
        int index = -1;
        int requestedIndex = -2; // default value must be negative and non equal to index
        std::shared_ptr<DataModel::Library> ptr = nullptr;
        void reset();
    } library_;

    // This is full list for combo box (provided with application and external libraries )
    std::vector<Libraries::LibrariesTeeth::LibraryFileInfo> availableLibrariesForCurrentCase_;

    // update UsedLibrary (library_) cache and return currently selected library
    void updateSelectedLibrary_();
    std::shared_ptr<DataModel::Library> getStoreLibrary_() const;
    std::shared_ptr<MatchTeethDialogStyle> style() const;
    void createDialogStyle_() override;

    // MRS
    ExperimentalCompassPlugin* compassPlugin_ = nullptr;
    int registeredCompassObject_ = -1;
    boost::signals2::scoped_connection compassConnection_;

    std::shared_ptr<SI::HistoryActions::TeethStatusChanged> teethStatusesBackup_;
};
