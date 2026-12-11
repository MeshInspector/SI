#pragma once

#include "SmileInspectorCommonPlugins/FaceRegionsView.h"

// Developer-mode view of the Printable model bitsets, painted as a per-face color map.
class PrintableModelRegionsView : public FaceRegionsView
{
public:
    PrintableModelRegionsView();
private:
    virtual std::vector<std::shared_ptr<DataModel::DentalMeshObject>> collectObjects_() const override;
    virtual void paintLayers_( const DataModel::DentalMeshObject& object, LayerPainter& painter ) override;
};
