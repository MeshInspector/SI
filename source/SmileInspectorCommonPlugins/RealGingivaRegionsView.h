#pragma once

#include "FaceRegionsView.h"

namespace DataModel
{
struct DeformerParams;
class RealGingiva;
class ZeroStageGingiva;
} // namespace DataModel

// Developer-mode view of the shown real gingiva's regions, and on the zero-stage topology of its markup too.
class RealGingivaRegionsView : public FaceRegionsView
{
public:
    RealGingivaRegionsView();
private:
    virtual std::vector<std::shared_ptr<DataModel::DentalMeshObject>> collectObjects_() const override;
    virtual void paintLayers_( const DataModel::DentalMeshObject& object, LayerPainter& painter ) override;
    virtual bool drawOptions_() override;
    virtual bool isSubclassPaintStale_() const override;
    virtual void onRepaint_() override;

    void paintMarkupLayers_( const DataModel::RealGingiva& realGingiva, LayerPainter& painter );
    // the extraction sites as the deformers smooth them: down the wall too, when the tuning says so
    const DentalContainer<MR::FaceBitSet>& findSmoothedSockets_(
        const DataModel::ZeroStageGingiva& zeroStage, const DataModel::DeformerParams& params );
    // the jaw of the active pair this gingiva belongs to
    std::optional<JawType> findJawType_( const DataModel::DentalMeshObject& object ) const;

    bool missingTeethSocketsOnly_ = true;
    int paintedStageIndex_ = -1;

    // what of the tuning decides which extraction sites are painted
    struct SocketTuning
    {
        bool smoothSockets = false;
        bool smoothSocketCutLine = false;
        float socketWallReach = 0.f;

        static SocketTuning from( const DataModel::DeformerParams& params );
        bool operator==( const SocketTuning& ) const = default;
    };
    SocketTuning paintedSocketTuning_;
    // some shown gingiva had faces filled anew, which the zero stage's markup does not index
    bool remeshedGingivaPainted_ = false;

    struct WallSockets
    {
        std::weak_ptr<const MR::Mesh> zeroStageMesh;
        float wallReach = 0.f;
        DentalContainer<MR::FaceBitSet> sockets;
    };
    // measured once per zero stage and reach, 0 when they stay off the wall, not on every repaint a drag makes
    std::vector<WallSockets> wallSockets_;
};
