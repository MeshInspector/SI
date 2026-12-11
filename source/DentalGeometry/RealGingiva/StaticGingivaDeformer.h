#pragma once

#include "DataModel/IGingivaDeformer.h"

namespace RealGingiva
{

// Shows the zero-stage gingiva unchanged on every stage. Also the fallback whenever a deformer fails to prepare.
class StaticGingivaDeformer : public DataModel::IGingivaDeformer
{
public:
    virtual DataModel::GingivaDeformerType type() const override { return DataModel::GingivaDeformerType::Static; }

    virtual MR::Expected<void> prepare(
        const MR::Mesh&, const DataModel::RealGingivaMarkup&, const DataModel::GingivaBasis&,
        const DataModel::BaseRingLayout* = nullptr ) override
    {
        return {};
    }

    [[nodiscard]] virtual MR::Expected<void> deformPoints(
        const DataModel::GingivaDeformerInput&, MR::VertCoords& ) const override
    {
        return {};
    }
};

} // namespace RealGingiva
