#pragma once

// Keep MRViewer out: MRStatePlugin.h pulls the global ImGui operators, which break Eigen-heavy geometry TUs.
#include "ObjectsNonSolidTransformation.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRICP.h"
#include "MRMesh/MRICPEnums.h"
#include "MRMesh/MRMeshFwd.h"

struct RegistrationParams
{
    bool transform = true;
    int maxIteration = 25;
    float cosThreshold = 0.7f;
    float ICP_matchTwoObjectsMaxDistance = 20.0f; // mm
    MR::ICPMethod method = MR::ICPMethod::Combined;
    bool enableRotationInFit = true;
    float farDistFactor = 3.0;
    float exitVal = 1e-6f;
    bool mutualPoints = false;

    MLHELPERS_REFLECTED( ( method ) ( cosThreshold ) 
                         ( transform ) ( exitVal ) 
                         ( maxIteration ) ( ICP_matchTwoObjectsMaxDistance )
                         ( enableRotationInFit ) ( farDistFactor ) 
                         ( mutualPoints )
    )
};
