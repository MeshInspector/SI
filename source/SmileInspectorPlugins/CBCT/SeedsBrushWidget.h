#pragma once

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MREnums.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRViewer/MRViewerEventsListener.h"
#include "MRViewer/MRViewerFwd.h"
#include "MRViewer/MRViewport.h"

#include <chrono>

class SeedsBrushWidget : public MR::MultiListener<MR::MouseDownListener, MR::MouseMoveListener, MR::MouseUpListener>
{
public:
    SeedsBrushWidget();
    virtual ~SeedsBrushWidget();
    void setCallBackMouseUp( std::function<void( const MR::VertBitSet& region )> callback );
    void setAreaColor( const MR::Color& color );
    /// Mesh change settings
    struct Settings
    {
        MR::Color areaColor = MR::Color( 255, 64, 64, 255 );
        float radius = 1.f; ///< radius of editing region
    };

    /// initialize widget according ObjectMesh
    void init( const std::shared_ptr<MR::ObjectMesh>& objectMesh );
    /// reset widget state
    void reset();
    /// lock the mesh region (vertices in this region cannot be moved, added or deleted)
    /// @note boundary edges can be split to improve quality of the patch
    void setFixedRegion( const MR::FaceBitSet& region );

    /// set widget settings (mesh change settings)
    void setSettings( const Settings& settings );
    /// get widget settings
    const Settings& getSettings() { return settings_; }

    /// mimum radius of editing area.
    float getMinRadius() { return minRadius_; }

    /// get palette used for visualization point shifts
    MR::Palette& palette() { return *palette_; }
    /// update texture used for colorize surface (use after change colorMap in palette)
    void updateTexture();

    /// allow the user to edit parts of object that are hidden in the current view by other objects
    void setIgnoreOcclusion( bool ignore ) { ignoreOcclusion_ = ignore; }
    bool ignoreOcclusion() const { return ignoreOcclusion_; }

    /// restricts editable area to vertices whose normals look into the same half-space as normal under cursor
    void setEditOnlyCodirectedSurface( bool edit ) { editOnlyCodirectedSurface_ = edit; }
    /// get state of an editable region restriction
    bool isEditOnlyCodirectedSurface() const { return editOnlyCodirectedSurface_; }
protected:
    /// start modifying mesh surface
    bool onMouseDown_( MR::MouseButton button, int modifiers ) override;
    /// stop modifying mesh surface, generate history action
    bool onMouseUp_( MR::MouseButton button, int modifiers ) override;
    /// update
    bool onMouseMove_( int mouse_x, int mouse_y ) override;

    void reallocData_( size_t size );
    void clearData_();

    void initConnections_();
    void resetConnections_();

    void updateUVmap_( bool set, bool wholeMesh = false );
    void updateRegion_( const MR::Vector2f& mousePos );
    void abortEdit_();

    void updateVizualizeSelection_();

    void updateDistancesAndRegion_(
        const MR::Mesh& mesh, const MR::VertBitSet& start, MR::VertScalars& distances, MR::VertBitSet& region,
        const MR::VertBitSet* untouchable );

    Settings settings_;

    std::shared_ptr<MR::ObjectMesh> obj_;
    MR::VertBitSet unchangeableVerts_;
    float minRadius_ = 1.f;
    MR::Vector2f mousePos_; ///< mouse position of last updateRegion_
    MR::VertBitSet activePickedVertices_; ///< vertices that are considered under mouse in curernt frame (could be many
                                          ///< in case of fast mouse mouvement)
    MR::VertBitSet singleEditingRegion_; ///< current (under the cursor) region of tool application
    MR::VertBitSet visualizationRegion_; ///< vertices of triangles partially or fully highlighted with red
    MR::VertBitSet generalEditingRegion_; ///< united region of tool application since the last mouse down
    MR::VertScalars editingDistanceMap_;
    MR::VertScalars visualizationDistanceMap_;
    MR::VertScalars valueChanges_;

    bool firstInit_ = true; /// need to save settings in re-initial

    bool mousePressed_ = false;

    std::chrono::time_point<std::chrono::high_resolution_clock> timePoint_;
    boost::signals2::scoped_connection meshChangedConnection_;

    bool connectionsInitialized_ = false;

    std::shared_ptr<MR::Palette> palette_;

    /// allow the user to edit parts of object that are hidden in the current view by other objects
    bool ignoreOcclusion_ = false;
    bool editOnlyCodirectedSurface_ = true;

    std::function<void( const MR::VertBitSet& )> callbackMouseUp_;
};
