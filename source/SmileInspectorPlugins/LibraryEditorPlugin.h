#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/PluginCloseWithModalDialog.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

class ExperimentalCompassPlugin;
class IAccumulatingBrush;
class OcclusalMidPlaneGraphics;
class WrapperSurfaceManipulationWidget;

namespace DataModel
{
class Library;
}

enum struct TeethNumerationSystem
{
    universal,
    fdi
};

class LibraryEditorPlugin : public SmileBasePlugin
{
public:
    LibraryEditorPlugin();
    virtual ~LibraryEditorPlugin();
    SMILEINSPECTORPLUGINS_API static LibraryEditorPlugin* instance();
private:
    virtual std::string disableReason_() const override;
    virtual void drawDialogContent_( ImGuiContext* ) override;

    // copy mesh and basis to symmetric tooth
    void copyLibraryTeethBasis( bool isLeftToRight );

    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;

    virtual void createDialogStyle_() override;

    // function for compass callback process and setup basis to given tooth
    void setupToothAnatomicalBasisByCompass( DataModel::Tooth& tooth );

    // a very simple setters facial/occlusial direction.
    void setFacialDirection();
    void setOcclusialDirection();

    // setup O\F directions to library.
    void setOcclusialFacialDirectionToLibrary();

    // [debug for LibraryEditorPlugin only!]
    // overwrite current library from the scene (probably, after editing)
    void pullLibraryFromScene();

    // loads current library from librarian to the visualization scene
    void pushLibraryToScene();

    void cloneToothChart();
    // find library in scene and library in LibrariesTeeth. Then clone all jp and teeth directions from stored library
    // to library in scene.
    void cloneDirectionsFromStoredLibrary();

    // removed library from scene, leaving it loaded into librarian
    void removeLibraryFromScene();

    // setup library center as a center of bounding box
    void transformTeethToAlignJawPairCenterWithBoundingBoxCenter();

    // Just fill all holes in all teeth meshes.
    void fillAllHolesOnLibraryTeethWithRootExtend();

    // Collect xf and Mesh changed actions for all teeth in loaded library
    void addAllTeethHistoryCheckPoint_( std::string chechPointName );

    // write all selected fases from each tooth to DataModel crown section.
    void selectedFacesToCrown();

    // copy teeth metadata from "specially" formatted XML metadata document.
    void setupTeethFromXML( const std::filesystem::path& path );

    // In case of tooth XF is not trivial transform mesh to xf and setup trivial transformation as XF
    void transformTeethMesh();

    // flip upper Jaw
    void flipUpper();

    // occlusial close/open arch. Motion like articulation. Move upper and lower jaw in different direction
    void occlusialGropeMovemnt( float value );
    void facialGropeMovemnt( float value );

    // Move left and right part of jaw in different direction
    // JawType::Unknown means both jaws here
    void archExpandShrinkMovement( float value, JawType jawType );

    // Implement Jaw raw XF as a teeth transform and zero jaw xf
    void jawXfToTeethTransform();

    // transform teeth following new OF directions
    bool transformToNewOFDirections( const MR::Vector3f& newFacial, const MR::Vector3f& newOcclusial );

    // colorise DataModel crown as selected faces;
    void selectCrowns();

    // Advanced library editor functions
    void drawDialogAdvanced_( ImGuiContext* );
    void drawDialogAdvancedTeethGropeMovements_();
    void drawDialogAdvancedNewLibraryGeneration_();
    void drawDialogAdvancedGlobalOcclusialFacialSetup_();
    void drawDialogAdvancedTeethBasisSetup_();

    // turns the compass on with its controls detached from the tooth
    void startTeethBasisSetup_();
    // a compass activation deferred by another plugin's close dialog: detach once it is on, forget it if declined
    void applyDeferredTeethBasisSetup_();

    void updatePlanesGfx_();

    void clearPlanesGfx_();

    void setupMRS_();
    void resetMRS_();

    // Tooth number for step by step tooth adding
    int addToothId = 0;

    // internal variable for save Dialog.
    bool saveDialogVisible_ = false;

    // temp. variables for facial and occlusial dir.
    std::optional<MR::Vector3f> facialDir_;
    std::optional<MR::Vector3f> occlusialDir_;

    // pattern for parce FDI from filename during teeth load
    std::string fdiFromFilenameParsingPattern_ = ".*_(\\d{2}).*";

    // rewrite all prev. manual teeth basis setups during auto setup procedure.
    bool forceApproximation_ = false;

    // For up/down/expand arch/shrink arch motion module of motion value
    float motionModule_ = 0.0f;
    float rootPointShift_ = 0.0f;

    std::shared_ptr<OcclusalMidPlaneGraphics> planesGfx_;
    TeethNumerationSystem teethNumerationSystem_;

    ExperimentalCompassPlugin* compassPlugin_ = nullptr;
    int registeredCompassObject_ = -1;
    boost::signals2::scoped_connection compassConnection_;
    // "Setup Teeth Basis" waits for another plugin's close dialog before the compass turns on
    bool teethBasisSetupDeferred_ = false;
};
