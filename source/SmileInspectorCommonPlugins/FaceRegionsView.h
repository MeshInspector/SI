#pragma once
#include "exports.h"

#include "DataModel/DentalMeshObject.h"
#include "DataModel/ToothId.h"

#include <memory>
#include <optional>
#include <vector>

// Developer view of objects' face regions as a per-face color map; a subclass names the layers and fills them.
class FaceRegionsView
{
public:
    struct Layer
    {
        const char* name; // marked with _t, translated when drawn
        MR::Color color;
        std::optional<MR::Color> alternateColor; // per-tooth layers: the shade of every other tooth along the arch
    };

    // the enable checkbox is labelled with checkboxName, marked with _t
    COREPLUGINS_API FaceRegionsView( const char* checkboxName, std::vector<Layer> layers );
    COREPLUGINS_API virtual ~FaceRegionsView();

    FaceRegionsView( const FaceRegionsView& ) = delete;
    FaceRegionsView& operator=( const FaceRegionsView& ) = delete;

    // Draws the enable checkbox, the per-layer toggles and the legend. Safe to call every frame.
    COREPLUGINS_API void drawUI();
    // Paints anew once an object is rebuilt or recoloured, for a caller keeping the paint up without drawUI.
    COREPLUGINS_API void repaintIfStale();
    // Restores the coloring of every object this view has painted.
    COREPLUGINS_API void reset();

    bool isEnabled() const { return enabled_; }
protected:
    // Collects the faces of one object layer by layer: a later layer overwrites the faces an earlier one has claimed.
    class LayerPainter
    {
    public:
        LayerPainter( FaceRegionsView& view, const MR::Mesh& mesh );

        COREPLUGINS_API void paint( size_t layerIndex, const MR::FaceBitSet& region );
        // the layer's alternate shade for every other tooth along the arch, if the view alternates them
        COREPLUGINS_API void paint( size_t layerIndex, const MR::FaceBitSet& region, ToothID toothId );

        MR::FaceColors takeFaceColors() { return std::move( faceColors_ ); }
    private:
        void paintInColor_( size_t layerIndex, const MR::FaceBitSet& region, const MR::Color& color );

        FaceRegionsView& view_;
        const MR::FaceBitSet& validFaces_;
        MR::FaceColors faceColors_;
    };

    virtual std::vector<std::shared_ptr<DataModel::DentalMeshObject>> collectObjects_() const = 0;
    virtual void paintLayers_( const DataModel::DentalMeshObject& object, LayerPainter& painter ) = 0;
    // options of the subclass, drawn under the enable checkbox; true repaints
    virtual bool drawOptions_() { return false; }
    // something besides the objects the paint was made from has changed, e.g. the stage
    virtual bool isSubclassPaintStale_() const { return false; }
    // called right before the objects are painted anew
    virtual void onRepaint_() {}
private:
    struct PaintedObject
    {
        std::weak_ptr<DataModel::DentalMeshObject> object;
        // the paint indexes this mesh: a rebuild may swap it under a surviving object
        std::weak_ptr<const MR::Mesh> mesh;
        MR::ColoringType coloringType = MR::ColoringType::SolidColor;
        MR::FaceColors faceColors;
        MR::ViewportMask textureMask;
    };

    bool isPaintStale_() const;
    bool isObjectPaintStale_( const PaintedObject& painted ) const;
    void repaint_();
    void paintObject_( const std::shared_ptr<DataModel::DentalMeshObject>& object );
    void restoreObject_( PaintedObject& painted );
    void drawLayerToggle_( size_t layerIndex );
    bool hasAlternateShades_() const;

    const char* checkboxName_;
    std::vector<Layer> layers_;
    bool enabled_ = false;
    bool alternateToothShades_ = true;
    std::vector<bool> shownLayers_;
    std::vector<size_t> layerFaceCounts_;
    std::vector<PaintedObject> paintedObjects_;
};
