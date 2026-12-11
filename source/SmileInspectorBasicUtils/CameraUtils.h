#pragma once
#include "exports.h"

namespace CameraUtils
{

// Predefined viewing directions. Mirrors the set*View / setJawTopView functions below.
enum class Projection
{
    Facial, // front, both jaws visible
    Back, // rear, both jaws visible
    Left, // left profile, both jaws visible
    Right, // right profile, both jaws visible
    Top, // looking down; only the lower jaw is visible (its occlusal surface)
    Bottom, // looking up; only the upper jaw is visible (its occlusal surface)
    ChinUp, // tilted front, both jaws (uses technical.GlobalChinUpAngleDegrees)
    Upper, // jaw-specific occlusal view of the upper jaw (only upper visible)
    Lower, // jaw-specific occlusal view of the lower jaw (only lower visible)
};

struct CameraDirection
{
    MR::Vector3f dir;
    MR::Vector3f up;
    // Recomputed on every call: the underlying global directions read from MLHelpers::getConfig
    // each time, so the configuration service can update them at runtime. Returned by value (the
    // struct is two Vector3f -- 24 bytes -- so there is no need for caching).
    BASICUTILS_API static CameraDirection getFrontView();
    BASICUTILS_API static CameraDirection getTopView();
    BASICUTILS_API static CameraDirection getBottomView();
    BASICUTILS_API static CameraDirection getLeftView();
    BASICUTILS_API static CameraDirection getRightView();
    BASICUTILS_API static CameraDirection getChinUpView();
    BASICUTILS_API static CameraDirection getBackView();
};

// Turns the camera towards newDir, keeping the current zoom and panning.
BASICUTILS_API void setCameraDirection(
    const MR::ViewportId viewportId, const MR::Vector3f& newDir, const MR::Vector3f& up );

BASICUTILS_API void setCamera(
    const MR::ViewportId viewportId, const MR::Vector3f& newDir, const MR::Vector3f& up, const float fitDataScale );

BASICUTILS_API float defaultCameraFitScale();

BASICUTILS_API void setFrontView( const MR::ViewportId viewportId );
BASICUTILS_API void setTopView( const MR::ViewportId viewportId );
BASICUTILS_API void setBottomView( const MR::ViewportId viewportId );
BASICUTILS_API void setLeftView( const MR::ViewportId viewportId );
BASICUTILS_API void setRightView( const MR::ViewportId viewportId );
BASICUTILS_API void setBackView( const MR::ViewportId viewportId );
BASICUTILS_API void setChinUpView( const MR::ViewportId viewportId );
BASICUTILS_API void setJawTopView( const MR::ViewportId viewportId, const JawType jawType );

// Dispatches to the matching set*View / setJawTopView above based on the enum.
BASICUTILS_API void setView( const MR::ViewportId viewportId, const Projection projection );

BASICUTILS_API void setVisibility( const MR::ViewportId viewportId, const bool upperVisible, const bool lowerVisible );

} // namespace CameraUtils
