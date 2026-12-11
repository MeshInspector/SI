#pragma once
#include "exports.h"

#include "DentalBitset.h"
#include "ToothId.h"

#include "MRMesh/MRMeshDistance.h"
#include "MRPch/MRFmt.h"

namespace DataModel
{

struct ToothOcclusion
{
    ToothID id; // id of a tooth, to whom the occlusion is assigned

    bool dirty = true; // need to update

    MR::VertScalars vertDistances;
    // if distance in vertDistances more or equals than distanceLimit the it is equal no data
    float distanceLimit = 0.f;
    // teeth from other jaw, whose bboxes cross bbox of id
    DentalBitset oppositeJawTeethWithExpandedBBoxIntersection;

    bool isDirty() const { return dirty; }
};

} // namespace DataModel
