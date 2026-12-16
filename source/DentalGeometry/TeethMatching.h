#pragma once
#include "exports.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/JawPair.h"

#include "Geometry/BoundaryConcaveFaces.h"
#include "Geometry/FixSelfIntersections.h"
#include "Geometry/ObjectsNonSolidTransformation.h"
#include "Geometry/RegistrationParams.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRProgressCallback.h"

#include <functional>
#include <memory>
#include <vector>

namespace DataModel
{
class Crown;
class JawScan;
class Library;
class Tooth;
} // namespace DataModel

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

// Matching of library teeth to the crowns of a segmented scan: what the Matching dialog, and the workflow step after
// it, does to every tooth, with no screen, history or progress bar of its own
namespace Matching
{

enum class Action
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

// One action of a matching run, as technical.Plugins.Matching.MatchToothSteps lists them
struct Step
{
    Action action;
    MLHELPERS_REFLECTED( ( action ) )
};
using Steps = std::vector<Step>;

DENTALGEOMETRY_API bool fixSelfIntersectionsOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const FixSelfIntersections::RelaxSelfIntersectionsParams& fixSelfIntersectionsParams );

DENTALGEOMETRY_API bool fixSpikesOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const FixSelfIntersections::RelaxSpikesParams& fixSpikeParams );

DENTALGEOMETRY_API bool fixCreasesOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const FixSelfIntersections::RelaxCreasesParams& fixCreasesParams );

// In force mode we do not protect crown and use full mesh for resolve IP contact.
// In auto mode we automatically fix IP contacts less then param `maximumDistanceForAutoFixIntersection` setup
DENTALGEOMETRY_API bool fixIntersectionsForContact(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid1, const ToothID& tid2,
    const FixInterproximalIntersectionParams& fixInterproximalIntersectionParams, const bool autoMode = false,
    const bool force = false );

DENTALGEOMETRY_API bool fixAllTopologicalProblemsOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const MatchingToolMethodsParams& methodsParams );

// The arch of each jaw through its teeth on the initial stage, drawn as the settings say, put into the case
DENTALGEOMETRY_API void addTeethArches( const std::shared_ptr<DataModel::JawPair>& jawPair );
// Whether the pair has teeth and every one of them is matched to its library tooth
DENTALGEOMETRY_API bool isMatched( const std::shared_ptr<DataModel::JawPair>& jawPair );
// Whether each active jaw of the pair has its arch
DENTALGEOMETRY_API bool hasArchForEachJaw( const std::shared_ptr<DataModel::JawPair>& jawPair );

// The actions of matching on the teeth of one jaw pair, by the parameters of the configuration
class TeethMatcher
{
public:
    TeethMatcher() = default;
    DENTALGEOMETRY_API TeethMatcher( std::shared_ptr<DataModel::JawPair> jawPair, MatchingToolMethodsParams params );

    // what a developer tunes in the dialog
    MatchingToolMethodsParams& params() { return params_; }
    // where resetTooth takes the tooth anew from
    void setLibrary( std::shared_ptr<DataModel::Library> library ) { library_ = std::move( library ); }

    // One action on one tooth
    DENTALGEOMETRY_API void run( const Action action, const ToothID& tid );
    // One action on every tooth of @p jawType, in parallel or one by one. @p keepGoing is asked before each tooth,
    // false skips the rest; @p onToothDone follows each tooth done. False when teeth were skipped
    DENTALGEOMETRY_API bool runOnTeeth(
        const Action action, const JawType jawType, const bool parallel, const std::function<bool()>& keepGoing = {},
        const std::function<void()>& onToothDone = {} );
    // The actions of a matching run on every tooth, in their order; @p progress over the whole run, false - stop.
    // False when stopped
    DENTALGEOMETRY_API bool runSteps( const Steps& steps, const MR::ProgressCallback& progress = {} );

    struct NeighbourFixResult
    {
        bool fixed = true; // every contact was fixed
        bool canceled = false;
    };
    // The contact of each pair of neighbours of one jaw fixed in auto mode; @p progress over the pairs, false - stop
    DENTALGEOMETRY_API NeighbourFixResult fixNeighbourIntersections( const MR::ProgressCallback& progress = {} );

    // Library tooth copied into case for each crown of the jaw; none copied when library lacks one - see
    // crownsWithoutLibraryTooth
    DENTALGEOMETRY_API MR::Expected<void> loadTeethFromLibrary(
        const JawType jawType, const std::shared_ptr<DataModel::Library>& library );
    // Crowns of the jaw whose tooth @p library has not, a wisdom tooth one may lack
    DENTALGEOMETRY_API std::vector<ToothID> crownsWithoutLibraryTooth(
        const JawType jawType, const std::shared_ptr<DataModel::Library>& library ) const;
    // Remove given tooth from case.
    DENTALGEOMETRY_API bool removeToothFromCase( const ToothID& tid );
    // Just remove all teeth from case (both upper and lower jaw)
    DENTALGEOMETRY_API bool removeAllTeethFromCase();
    // Reset given tooth. I.e. remove it from case and reload library tooth.
    DENTALGEOMETRY_API bool resetTooth( const ToothID& tid );
    // Initial alignment of teeth, using O/F direction of Case and Library JawPairs
    DENTALGEOMETRY_API bool alignJawPair( const ToothID tid, const std::shared_ptr<DataModel::Tooth>& libraryTooth );

    // takes bounding boxes of tooth and crown and match occlusal face of it
    DENTALGEOMETRY_API bool occlusalBoundingBoxFaceMatch( const ToothID& tid );
    // takes tooth and fit it to crown
    // The most important function for the correct transfer of the anatomical base of the tooth.
    DENTALGEOMETRY_API bool registration( const ToothID& tid );
    DENTALGEOMETRY_API bool registration( const ToothID& tid, bool needRescale, const RegistrationParams& params );
    // Calculate crown -> tooth xf for givenParameters
    DENTALGEOMETRY_API MR::AffineXf3f getRegistrationXf(
        const ToothID& tid, bool needRescale, const RegistrationParams& params );
    // Call getRegistrationXf and remove Occlusial scaling / in jawPair coordinate system /
    DENTALGEOMETRY_API MR::AffineXf3f getRegistrationXfBuccalDistalScalingOnly(
        const ToothID& tid, bool needRescale, const RegistrationParams& params );

    // Originally used for attract top occlusal point of tooth mesh to top occlusal point of crown mesh into
    // MatchTeeth procedure directly after `Fit` i.e. registration method. It is need due to the peculiarity of the
    // registration procedure, which can shift the cutting (incisal)  edge of the anterior teeth significantly up or
    // down if the thickness of the tooth and crown differ. The effect is especially noticeable on the incisors, where
    // the cutting (incisal) edge is very small in area
    DENTALGEOMETRY_API bool laplacianTopocclusalToothPointDeformation( const ToothID& tid );
    // Attempt to pull some (not all [ sampling ]) tooth points to the crown using Laplacian. Intermediate, softer step
    // before projectPointTransformaion to avoid mesh self-intersections in projectPointTransformaion step
    DENTALGEOMETRY_API bool laplacianFullCrownDeformation( const ToothID& tid );
    // Attempt to pull some (not all [ sampling ]) of the tooth points that project onto the crown boundary directly to
    // the crown itself using Laplace. Intermediate, softer step before projectPointTransformaion to avoid mesh
    // self-intersections during the projectPointTransformaion step
    DENTALGEOMETRY_API bool laplacianBoundaryDeformation( const ToothID tid );
    // The algorithm projects points of one mesh onto another. This is usually used to project tooth points onto the
    // crown. Therefore, we will further call the reference a scan and the target a tooth. The greatest difficulty here
    // is processing the boundary,  when many points of the tooth that should formally already be in the root or in the
    // IP region are projected directly onto the crown boundary.Forming various folds.We make two types of projection,
    // one through `ProjectPoint`, and the other through `IntersectRay`. `IntersectRay` is used to check that the tooth
    // normal at the projected point is directed so that the ray fired from the point hits the crown, and not past it.
    // If this ray hits the crown( at the required distance ), then we project this point, otherwise we relax the point
    // many times.This approach allows us to avoid most of the problems with projection onto the crown boundary.
    DENTALGEOMETRY_API bool perPointsTransformation( const ToothID tid, bool useIntersectRay );

    // Calculate FaceBitSet of teeth which is represents crown part of a tooth
    DENTALGEOMETRY_API bool calculateAndSetTeethCrowns( const ToothID tid );
    DENTALGEOMETRY_API MR::FaceBitSet calculateToothCrownFaces( const ToothID tid );
    DENTALGEOMETRY_API MR::VertBitSet getMarginRegionOnToothByToothScan( const ToothID tid, bool onRootPartOnly );

    // Fit with into all 3 coordinates  scaling
    DENTALGEOMETRY_API bool rescale( const ToothID& tid );
    // Fit with scaling into Buccal Distal, i.e.
    // Calculate ICP tooth registration with allowed rescale, and then set occlusial scaling=1
    DENTALGEOMETRY_API bool rescaleBuccalDistal( const ToothID& tid );
    // Rescale w/o fit (registration) across given axis
    DENTALGEOMETRY_API bool rescaleBuccalLingual( const ToothID& tid );
    DENTALGEOMETRY_API bool rescaleMesialDistal( const ToothID& tid );
    DENTALGEOMETRY_API bool rescaleOneAxis(
        const ToothID& tid, const MR::Vector3f axisDir, const OneDimensionalRescaleParams& params );

    // smooth tooth or it crown using relax.
    DENTALGEOMETRY_API bool relaxTooth( const ToothID& tid, const RelaxToothParams& relaxToothParams );
    // Fix tooth SelfIntersection
    DENTALGEOMETRY_API bool fixSelfIntersections( const ToothID& tid );
    // Detect and fix spikes on given tooth
    DENTALGEOMETRY_API bool fixSpikes( const ToothID& tid );
    // Calculate and fix ( try to relax all creases edges
    DENTALGEOMETRY_API bool fixCreases( const ToothID& tid );
    // call all topological healing process. Self Intersections, Spikes, probably etc in future.
    DENTALGEOMETRY_API bool fixAllTopologicalProblems( const ToothID& tid );
    // Fix teeth intersections block
    // In force mode we do not protect crown and use full mesh for resolve IP contact.
    // In auto mode we automatically fix IP contacts less then param `maximumDistanceForAutoFixIntersection` setup
    DENTALGEOMETRY_API bool fixIntersections(
        const ToothID& tid1, const ToothID& tid2, const bool autoMode = true, const bool force = false );

    // A tooth for a crown with no library tooth: the crown closed by a root grown along the occlusal direction
    DENTALGEOMETRY_API std::shared_ptr<MR::Mesh> createRootForCrown(
        const std::shared_ptr<DataModel::Crown>& crown, const MR::Vector3f& occlusalDir );
    DENTALGEOMETRY_API void createToothObj(
        std::shared_ptr<MR::Mesh> toothMesh, const std::shared_ptr<DataModel::Crown>& crown,
        const MR::Vector3f& occlusalDir, const std::shared_ptr<DataModel::JawScan>& jaw );
private:
    std::shared_ptr<DataModel::JawPair> jawPair_;
    MatchingToolMethodsParams params_;
    std::shared_ptr<DataModel::Library> library_;
};

} // namespace Matching
