#include "ToothDirectionsGraphics.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRArrow.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRPolyline.h"

struct Params
{
    MR::Vector4i axisBuccalColor;
    MR::Vector4i axisOcclusalColor;
    float arrowLength = FLT_MAX;
    float arrowThickness = FLT_MAX;
    float arrowConeRadiusQuotient = FLT_MAX;
    float arrowConeLengthQuotient = FLT_MAX;
    MLHELPERS_REFLECTED(
        ("axisBuccalColor", axisBuccalColor)
        ("axisOcclusalColor", axisOcclusalColor)
        ("arrowLength", arrowLength)
        ("arrowThickness", arrowThickness)
        ("arrowConeRadiusQuotient", arrowConeRadiusQuotient)
        ("arrowConeLengthQuotient", arrowConeLengthQuotient) )
};

static MR::Polyline3 makeDottedPoly(
    const MR::Vector3f& p1, const MR::Vector3f& p2, const float dotDensity, const int N )
{
    assert( N > 0 );
    assert( 0.f < dotDensity );
    assert( dotDensity < 1.f );

    MR::Polyline3 poly;
    MR::Vector3f fragment = ( p2 - p1 ) / float( N ); // empty + not empty part
    for ( int i = 0; i < N; ++i )
    {
        MR::Vector3f points[2];
        points[0] = ( float( N - i ) * p1 + float( i ) * p2 ) / float( N );
        points[1] = points[0] + dotDensity * fragment;

        poly.addFromPoints( points, 2 );
    }

    return poly;
}

ToothDirectionsGraphics::ToothDirectionsGraphics()
{
    this->setAncillary( true );

    Params params = MLHelpers::getConfig<Params, "technical.ToothDirectionsGraphics">();

    auto addArrow = [this, params]( const MR::Color& color, const MR::Vector3f& axisDir )
    {
        const float& cLength = params.arrowLength;
        const float& cThickness = params.arrowThickness;
        const float cConeRadius = params.arrowConeRadiusQuotient * cThickness;
        const float cConeLength = params.arrowConeLengthQuotient * cThickness;

        constexpr float dotDensity = 0.25f; // quotient of dot length to length of fragment (dot + space);
        constexpr float negativeSideLengthQuotient = 1.f;

        std::shared_ptr<MR::ObjectLines> lineObj = std::make_shared<MR::ObjectLines>();
        std::shared_ptr<MR::Polyline3> poly = std::make_shared<MR::Polyline3>(
            MR::Contour3f{ MR::Vector3f(), -negativeSideLengthQuotient * cLength * axisDir } );
        lineObj->setPolyline( poly );
        lineObj->setAncillary( true );
        lineObj->setFrontColor( color, false );
        lineObj->setLineWidth( 3.f );
        this->addChild( lineObj );

        std::shared_ptr<MR::ObjectMesh> arrowObj = std::make_shared<MR::ObjectMesh>();
        arrowObj->setMesh(
            std::make_shared<MR::Mesh>(
                MR::makeArrow( MR::Vector3f(), cLength * axisDir, cThickness, cConeRadius, cConeLength ) ) );
        arrowObj->setAncillary( true );
        arrowObj->setFrontColor( color, false );
        this->addChild( arrowObj );

        std::shared_ptr<MR::ObjectLines> dottedLineObj = std::make_shared<MR::ObjectLines>();
        std::shared_ptr<MR::Polyline3> dottedPoly = std::make_shared<MR::Polyline3>(
            makeDottedPoly( cLength * axisDir, -negativeSideLengthQuotient * cLength * axisDir, dotDensity, 100 ) );
        dottedLineObj->setPolyline( dottedPoly );
        dottedLineObj->setAncillary( true );
        dottedLineObj->setFrontColor( color, false );
        dottedLineObj->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
        dottedLineObj->setLineWidth( 1.f );
        this->addChild( dottedLineObj );
    };

    // buccal
    addArrow( MR::Color( params.axisBuccalColor ), MR::Vector3f::plusY() );

    // occlusal
    addArrow( MR::Color( params.axisOcclusalColor ), MR::Vector3f::plusZ() );

    this->worldXfChangedSignal.connect(
        [this]()
        {
            if ( auto tooth = dynamic_cast<DataModel::Tooth*>( this->parent() ) )
            {
                tooth->setAnatomicalBasis( this->xf() );
            }
        } );
}

std::shared_ptr<MR::Object> ToothDirectionsGraphics::clone() const
{
    auto res = std::make_shared<ToothDirectionsGraphics>( ProtectedStruct{}, *this );
    return res;
}

std::shared_ptr<MR::Object> ToothDirectionsGraphics::shallowClone() const
{
    auto res = std::make_shared<ToothDirectionsGraphics>( ProtectedStruct{}, *this );
    return res;
}

void ToothDirectionsGraphics::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<ToothDirectionsGraphics>() )
    {
        std::swap<ToothDirectionsGraphics>( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
}
