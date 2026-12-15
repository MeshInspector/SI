#include "BiteClassificationPlugin.h"

#include "DeveloperModePlugin.h"
#include "GuiViewPortLimitation.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DentalGeometry/ToothLandmarkUtils.h"

#include "Geometry/VectorUtils.h"

#include "MRMesh/MRPointCloud.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

BiteClassificationPlugin* sInstance{ nullptr };

} // namespace

BiteClassificationPlugin::BiteClassificationPlugin() : PluginParent( "Bite Classification" )
{
    sInstance = this;
}

BiteClassificationPlugin::~BiteClassificationPlugin() noexcept
{
    sInstance = nullptr;
}

BiteClassificationPlugin* BiteClassificationPlugin::instance()
{
    return sInstance;
}

std::string BiteClassificationPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    const auto& jawPair = DataModel::getActiveJawPair();

    if ( const auto checkTeethExist = DataModel::checkBothJawsTeethExist( jawPair ); !checkTeethExist )
        return checkTeethExist.error();

    if ( const auto checkScansFacialOcclusalAdjusted = DataModel::checkScansFacialOcclusalAdjusted();
         !checkScansFacialOcclusalAdjusted )
        return checkScansFacialOcclusalAdjusted.error();

    if ( const auto checkAllToothPairsAreInvalid = checkToothIdsInvalidToClassify_(); checkAllToothPairsAreInvalid )
        return checkAllToothPairsAreInvalid.value();

    return "";
}

void BiteClassificationPlugin::preDraw_()
{
    if ( !changedIds_.empty() )
    {
        reclassify_();
        changedIds_.clear();
        needClassify_ = false;
    }
    else if ( needClassify_ )
    {
        classify_();
        needClassify_ = false;
    }
}

void BiteClassificationPlugin::postDraw_()
{
    if ( showLines_ )
    {
        updateVisualization2D_();
    }
}

void BiteClassificationPlugin::drawDialogContent_( ImGuiContext* )
{
    const std::string text = fmt::format(
        f_tr( "Teeth: {} and {}\nClass: {} - {}" ), ::toString( upperTid_ ), ::toString( lowerTid_ ),
        magic_enum::enum_name( resultClass_ ), s_tr( biteClassCommentMap_.at( resultClass_ ).c_str() ) );
    ImGui::Text( "%s", text.c_str() );

    const auto showLinesId = s_tr( "Show lines" ) + "##BiteClassificationPlugin";
    SI::UI::checkbox( showLinesId.c_str(), &showLines_ );

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        const auto showLandmarksId = s_tr( "Show landmarks" ) + "##BiteClassificationPlugin";
        if ( SI::UI::checkbox( showLandmarksId.c_str(), &showLandmarks_ ) )
        {
            changeLandmarksVisibility_();
        }
    }
}

MR::ImGuiMeasurementIndicators::Params BiteClassificationPlugin::getMeasurementParams_()
{
    MR::ImGuiMeasurementIndicators::Params params;

    params.list = ImGui::GetBackgroundDrawList();
    params.colorMain = MR::Color::black();
    params.colorText = MR::Color::white();
    params.colorTextOutline = MR::Color::black();
    params.textOutlineRounding = 5.f;
    params.colorOutline = MR::Color::black();
    params.width = 0.1f;
    params.arrowLen = 8;
    params.arrowHalfWidth = 3;

    return params;
}

void BiteClassificationPlugin::updateVisualization2D_()
{
    static MR::ImGuiMeasurementIndicators::Params measurementParams = getMeasurementParams_();

    for ( const MR::Viewport& viewport : viewer->viewport_list )
    {
        HelpersUI::LimitImGuiToViewport limit( viewport, { measurementParams.list } );

        if ( !upperData_.tooth || !lowerData_.tooth ||
             ( !upperData_.tooth->globalVisibility() && !lowerData_.tooth->globalVisibility() ) )
            return;

        MR::ImGuiMeasurementIndicators::Text label =
            fmt::format( "{:.1f} mm\nClass {}", resultDistance_, magic_enum::enum_name( resultClass_ ) );

        const MR::Vector3f occlusalDir = DataModel::getGlobalOcclusalDirection();
        constexpr float shift = 5.f; // mm

        const MR::Vector3f point1 = lowerData_.pointToClassify;
        const MR::Vector3f point2 = upperData_.pointToClassify;
        const MR::Vector3f point3 = point1 - shift * occlusalDir;
        const MR::Vector3f point4 = point2 + shift * occlusalDir;

        MR::ImGuiMeasurementIndicators::line(
            MR::ImGuiMeasurementIndicators::Element::both, measurementParams,
            ::transformToScreenCoords( viewport, point1 ), ::transformToScreenCoords( viewport, point3 ) );

        MR::ImGuiMeasurementIndicators::line(
            MR::ImGuiMeasurementIndicators::Element::both, measurementParams,
            ::transformToScreenCoords( viewport, point2 ), ::transformToScreenCoords( viewport, point4 ) );

        // highest priority
        MR::ImGuiMeasurementIndicators::distance(
            MR::ImGuiMeasurementIndicators::Element::both, measurementParams,
            ::transformToScreenCoords( viewport, point1 ), ::transformToScreenCoords( viewport, point2 ), label );
    }
}

bool BiteClassificationPlugin::onSmilePluginEnable_()
{
    readConfig_();

    if ( !initDataToClassify_() )
    {
        Logs::error( "BiteClassificationPlugin::onSmilePluginEnable_() failed" );
        return false;
    }

    return true;
}

void BiteClassificationPlugin::setCameraOnEnable_()
{
    if ( upperTid_.isRightSide() )
        CameraUtils::setRightView( viewer->viewport().id );
    else // left side
        CameraUtils::setLeftView( viewer->viewport().id );
}

void BiteClassificationPlugin::readConfig_()
{
    pluginParams_ = MLHelpers::getConfig<
        BiteClassificationPlugin::BiteClassificationPluginParams,
        "technical.BiteClassificationPlugin.BiteClassificationPluginParams">();

    showLandmarks_ = MLHelpers::getConfig<bool, "technical.BiteClassificationPlugin.showLandmarks">();
    showLines_ = MLHelpers::getConfig<bool, "technical.BiteClassificationPlugin.showLines">();
}

std::optional<std::string> BiteClassificationPlugin::checkToothIdsInvalidToClassify_() const
{
    const auto& jawPair = DataModel::getActiveJawPair();

    std::vector<std::pair<ToothID, ToothID>> toothIdPairs;

    // check for egregious errors
    for ( const auto& [fdi1, fdi2] : toothPairs_ )
    {
        const ToothID tid1 = ToothID::fromFdi( fdi1 );
        const ToothID tid2 = ToothID::fromFdi( fdi2 );

        // must be valid
        if ( !tid1.isValid() || !tid2.isValid() )
        {
            return fmt::format( "Invalid defined teeth: {}, {}.", ::toString( tid1 ), ::toString( tid2 ) );
        }

        // must be on opposite jaws
        if ( tid1.isUpper() == tid2.isUpper() )
        {
            return fmt::format( "Defined teeth are of the same jaw: {}, {}.", ::toString( tid1 ), ::toString( tid2 ) );
        }

        // must be on the same side
        if ( tid1.isRightSide() != tid2.isRightSide() )
        {
            return fmt::format(
                "Defined teeth are of the different sides: {}, {}.", ::toString( tid1 ), ::toString( tid2 ) );
        }

        toothIdPairs.emplace_back( tid1, tid2 /*std::make_pair( tid1, tid2 ) */ );
    }

    bool validPairExists = false;
    for ( const auto& [tid1, tid2] : toothIdPairs )
    {
        const auto tooth1 = DataModel::getTooth( jawPair, tid1 );
        const auto tooth2 = DataModel::getTooth( jawPair, tid2 );
        if ( tooth1 && tooth2 )
        {
            validPairExists = true;
            break;
        }
    }

    if ( !validPairExists )
        return fmt::format( "At least one pair of teeth has to exist: (16 and 46) or (26 and 36)." );

    return std::nullopt;
}

bool BiteClassificationPlugin::initToothIdsToClassify_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    for ( const auto& [fdi1, fdi2] : toothPairs_ )
    {
        const ToothID tid1 = ToothID::fromFdi( fdi1 );
        const ToothID tid2 = ToothID::fromFdi( fdi2 );

        const ToothID upperTid = tid1.isUpper() ? tid1 : tid2;
        const ToothID lowerTid = tid1.isLower() ? tid1 : tid2;

        if ( const auto upperTooth = DataModel::getTooth( jawPair, upperTid ); !upperTooth )
        {
            Logs::warn( "No upper tooth exists: {}", ::toString( upperTid ) );
            continue;
        }

        if ( const auto lowerTooth = DataModel::getTooth( jawPair, lowerTid ); !lowerTooth )
        {
            Logs::warn( "No lower tooth exists: {}", ::toString( lowerTid ) );
            continue;
        }

        upperTid_ = upperTid;
        lowerTid_ = lowerTid;
        break;
    }

    if ( !upperTid_.isValid() || !lowerTid_.isValid() )
    {
        Logs::error(
            "At least one defined tooth is invalid: upper - {}, lower - {}.", ::toString( upperTid_ ),
            ::toString( lowerTid_ ) );
        return false;
    }

    Logs::info(
        "Selected teeth for Bite Classification: upper - {}, lower - {}.", ::toString( upperTid_ ),
        ::toString( lowerTid_ ) );

    return true;
}

bool BiteClassificationPlugin::initDataToClassify_()
{
    if ( !initToothIdsToClassify_() )
        return false;

    if ( !updateToothData_( upperTid_ ) )
        return false;

    if ( !updateToothData_( lowerTid_ ) )
        return false;

    classify_();
    return true;
}

void BiteClassificationPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::TeethXfChanged || event.type() == Event::Type::TeethMeshChanged ||
                 event.type() == Event::Type::TeethCrownChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
                {
                    changedIds_ = eventData->toothIds;
                }
            }
            // Bite jump moves the jaw with the teeth on it, so none of them reports a move of its own
            else if ( event.type() == Event::Type::JawXfChanged )
            {
                needClassify_ = true;
            }
        } );
}

void BiteClassificationPlugin::reclassify_()
{
    bool updated = false;
    if ( changedIds_[upperTid_] )
    {
        if ( updateToothData_( upperTid_ ) )
            updated = true;
    }

    if ( changedIds_[lowerTid_] )
    {
        if ( updateToothData_( lowerTid_ ) )
            updated = true;
    }

    if ( updated )
        classify_();
}

void BiteClassificationPlugin::visibilityOnEnable_()
{
    const auto& jawPair = DataModel::getActiveJawPair();

    doShowGingivaOnDisable_ = Visibility::isGingivaVisible( jawPair, JawType::Upper ) ||
        Visibility::isGingivaVisible( jawPair, JawType::Lower );

    Visibility::setOriginalScansVisible( false, jawPair );
    Visibility::setJawScansVisible( false, jawPair );
    Visibility::setGingivaScansVisible( false, jawPair );
    Visibility::setCrownsTreesVisible( false, jawPair );
    Visibility::setGingivasVisible( false, jawPair );
    Visibility::setArchesVisible( false, jawPair );
    Visibility::setTeethTreesVisible( true, jawPair );
}

void BiteClassificationPlugin::visibilityOnDisable_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    Visibility::setGingivasVisible( doShowGingivaOnDisable_, jawPair );
    Visibility::setTeethTreesVisible( true, jawPair );
}

bool BiteClassificationPlugin::onSmilePluginDisable_()
{
    reset_();

    return true;
}

void BiteClassificationPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

bool BiteClassificationPlugin::updateToothData_( const ToothID& tid )
{
    ToothData& toothData = tid.isUpper() ? upperData_ : lowerData_;

    const auto& jawPair = DataModel::getActiveJawPair();
    const auto tooth = DataModel::getTooth( jawPair, tid );

    const auto maybeMBC = tooth->getLandmarkPoint( DataModel::ToothLandmarkPoint::MBC );
    if ( !maybeMBC )
        Logs::warn( "No MBC landmark defined for tooth {}.", ::toString( tid ) );

    const auto maybeMIP = tooth->getLandmarkPoint( DataModel::ToothLandmarkPoint::MIP );
    if ( !maybeMIP )
        Logs::warn( "No MIP landmark defined for tooth {}.", ::toString( tid ) );

    const auto maybeDIP = tooth->getLandmarkPoint( DataModel::ToothLandmarkPoint::DIP );
    if ( !maybeDIP )
        Logs::warn( "No DIP landmark defined for tooth {}.", ::toString( tid ) );

    const auto maybeCMP = tooth->getLandmarkPoint( DataModel::ToothLandmarkPoint::CMP );
    if ( !maybeCMP )
        Logs::warn( "No CMP landmark defined for tooth {}.", ::toString( tid ) );

    const auto crown = DataModel::getCrown( jawPair, tid );

    const MR::Vector3f& lmMBC =
        maybeMBC.has_value() ? maybeMBC.value() : ToothLandmarkUtils::calculateMbcLandmark( tooth, crown );

    const auto& [lmMIP, lmDIP] = ( maybeMIP.has_value() && maybeDIP.has_value() )
        ? std::make_pair( maybeMIP.value(), maybeDIP.value() )
        : ToothLandmarkUtils::calculateMipAndDipLandmarks( tooth, crown );

    const MR::Vector3f& lmCMP =
        maybeCMP.has_value() ? maybeCMP.value() : ToothLandmarkUtils::calculateCmpLandmark( lmMIP, lmDIP );

    toothData.tooth = tooth;
    toothData.lmMBC = lmMBC;
    toothData.lmMIP = lmMIP;
    toothData.lmDIP = lmDIP;
    toothData.lmCMP = lmCMP;

    {
        if ( toothData.landmarksObject )
        {
            toothData.landmarksObject->detachFromParent(); // from the tooth
            toothData.landmarksObject.reset();
        }

        MR::ObjectPoints ptsObj;
        ptsObj.setFrontColor( MR::Color{ 70, 160, 50 }, false );
        ptsObj.setPointSize( 15.f );
        // a saved name must not follow the UI notation
        ptsObj.setName( "Landmark_" + std::to_string( tid.fdi() ) );
        ptsObj.setPickable( false );
        ptsObj.setVisible( showLandmarks_ );

        MR::PointCloud cloud;
        cloud.addPoint( lmMBC );
        cloud.addPoint( lmMIP );
        cloud.addPoint( lmDIP );
        cloud.addPoint( lmCMP ); // still not visible
        ptsObj.setPointCloud( std::make_shared<MR::PointCloud>( std::move( cloud ) ) );

        toothData.landmarksObject = std::make_shared<MR::ObjectPoints>( std::move( ptsObj ) );
        toothData.tooth->addChild( toothData.landmarksObject );
    }

    return true;
}

void BiteClassificationPlugin::changeLandmarksVisibility_()
{
    if ( upperData_.landmarksObject )
        upperData_.landmarksObject->setVisible( showLandmarks_ );

    if ( lowerData_.landmarksObject )
        lowerData_.landmarksObject->setVisible( showLandmarks_ );
}

void BiteClassificationPlugin::reset_()
{
    upperTid_.reset();
    lowerTid_.reset();

    upperData_.reset();
    lowerData_.reset();
}

void BiteClassificationPlugin::calculateDistance_()
{
    const MR::Vector3f& upperLmMBC = upperData_.lmMBC;
    const MR::Vector3f& lowerLmCMP = lowerData_.lmCMP;
    const MR::Vector3f& lowerLmMIP = lowerData_.lmMIP;

    const MR::AffineXf3f lowerXf = lowerData_.tooth->worldXf();
    const MR::AffineXf3f upperXf = upperData_.tooth->worldXf();

    const float coef = pluginParams_.biteClassCoef;
    // some intermediate point between CMP and MIP landmarks
    const MR::Vector3f lowerPointToClassify = lowerXf( lowerLmCMP * coef + lowerLmMIP * ( 1 - coef ) );

    // just an upper MBC landmark
    const MR::Vector3f upperPointToClassify = upperXf( upperLmMBC );

    // already normalized and perpendicular to the occlusial direction by design
    const MR::Vector3f facial = DataModel::getGlobalFacialDirection();
    const MR::Line3f xLine{ upperPointToClassify, facial };
    lowerData_.pointToClassify = xLine.project( lowerPointToClassify );
    upperData_.pointToClassify = upperPointToClassify;

    const MR::Vector3f vecToClassify = upperData_.pointToClassify - lowerData_.pointToClassify;
    resultDistance_ = MR::dot( vecToClassify, facial ); // MR::dot since we want to get a sign as well
}

void BiteClassificationPlugin::calculateClass_()
{
    if ( std::abs( resultDistance_ ) <= pluginParams_.normalBite )
        resultClass_ = BiteClass::I;
    else if ( resultDistance_ > pluginParams_.normalBite )
        resultClass_ = BiteClass::II;
    else // resultDistance_ < -pluginParams_.normalBite
        resultClass_ = BiteClass::III;
}

void BiteClassificationPlugin::classify_()
{
    calculateDistance_();
    calculateClass_();

    Logs::info(
        "Bite Classification. distance: {}, class: {} - {}.", resultDistance_, magic_enum::enum_name( resultClass_ ),
        biteClassCommentMap_.at( resultClass_ ) );
}

MR_REGISTER_RIBBON_ITEM( BiteClassificationPlugin )
