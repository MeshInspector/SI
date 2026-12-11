#include "ToothLandmarksPositioningPlugin.h"

#include "PluginsManager.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DentalMeshObjectUtils.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/LibrariesTeethManager.h"

#include "Geometry/VectorUtils.h"

#include "Utils/LastFolderHelper.h"

#include "MRMesh/MRObjectSave.h"
#include "MRMesh/MRObjectSaveSettings.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"

static constexpr MR::Color sPickedPointColor = MR::Color::blue();
static constexpr MR::Color sAcceptedPointColor = MR::Color::black();

namespace
{

ToothLandmarksPositioningPlugin* sInstance{ nullptr };

constexpr const char* cLastFolderHintKey = "LastLandmartFolderAdded";
} // namespace

ToothLandmarksPositioningPlugin::ToothLandmarksPositioningPlugin() : PluginParent( "Tooth Landmarks Positioning" )
{
    sInstance = this;
}

ToothLandmarksPositioningPlugin::~ToothLandmarksPositioningPlugin()
{
    sInstance = nullptr;
}

ToothLandmarksPositioningPlugin* ToothLandmarksPositioningPlugin::instance()
{
    return sInstance;
}

struct ToothLandmarksPositioningDialogStyle : public BaseDialogStyle
{
    ToothLandmarksPositioningDialogStyle()
    {
        dialogWidth_ =
            MLHelpers::getConfig<float, "technical.Plugins.ToothLandmarksPositioningPlugin.DialogStyle.dialogWidth">();
    }
};

void ToothLandmarksPositioningPlugin::createDialogStyle_()
{
    style_ = std::make_unique<ToothLandmarksPositioningDialogStyle>();
}

std::shared_ptr<ToothLandmarksPositioningDialogStyle> ToothLandmarksPositioningPlugin::style()
{
    return std::dynamic_pointer_cast<ToothLandmarksPositioningDialogStyle>( style_ );
}

void ToothLandmarksPositioningPlugin::onSaveLibrary_()
{
    const auto saveAs = [this]( const std::filesystem::path& path )
    {
        if ( path.empty() || !library_ )
            return;

        MR::ProgressBar::orderWithMainThreadPostProcessing(
            _tr( "Save Library As" ),
            [path, this]() -> std::function<void()>
            {
                if ( const auto libraryToSave = std::dynamic_pointer_cast<DataModel::Library>( library_->cloneTree() ) )
                {
                    // no need in resetting ObjectPoints, since they are ancillary
                    const auto res = DataModel::saveToFile(
                        *libraryToSave, path, DataModel::CaseFileType::Default, {},
                        MR::ProgressBar::callBackSetProgress );
                    return [res]()
                    {
                        if ( !res )
                            MR::pushNotification(
                                { .text = translateError( res.error() ), .type = MR::NotificationType::Error } );
                    };
                }
                else
                {
                    return []()
                    {
                        MR::pushNotification(
                            { .text = _tr( "Invalid library cloning." ), .type = MR::NotificationType::Error } );
                    };
                }
            } );

        needSave_ = false; // saved right now
        showNeedSaveNotification_ = true; // to default
    };

    MR::FileParameters params;
    params.baseFolder = DataModel::Case::instance().getCasePath();
    params.filters.push_back( { _tr( "ZIP File" ), "*.zip" } );
    MR::saveFileDialogAsync( saveAs, params );
}

void ToothLandmarksPositioningPlugin::onLoadLibrary_()
{
    const auto open = [this]( const std::filesystem::path& path )
    {
        if ( path.empty() )
            return;

        if ( !onSmilePluginDisable_() )
        {
            Logs::error( "Invalid plugin disabling before loading new library." );
            return;
        }

        if ( Libraries::LibrariesTeeth::instance().loadLibrary( path ) )
        {
            LastFolderHelper::setLastFolder( cLastFolderHintKey, path.parent_path() );
            if ( !onSmilePluginEnable_() )
                Logs::error( "Invalid plugin enabling after loading a new library." );
            else
                setCameraOnEnable_();
        }

        needSave_ = false; // now completely unchanged
        showNeedSaveNotification_ = true; // to default
    };

    MR::FileParameters params;
    params.filters.push_back( { _tr( "ZIP File" ), "*.zip" } );
    params.baseFolder = LastFolderHelper::getLastFolder( cLastFolderHintKey );
    MR::openFileDialogAsync( open, params );
}

void ToothLandmarksPositioningPlugin::drawDialogContent_( ImGuiContext* )
{
    MR::UI::transparentText( _tr( "Load / Save library" ) );

    if ( MR::UI::button( _tr( "Save Library As" ) ) )
    {
        onSaveLibrary_();
    }

    ImGui::SameLine();

    if ( MR::UI::button( _tr( "Load New Library" ) ) )
    {
        onLoadLibrary_();
    }

    MR::UI::transparentText( _tr( "Landmarks" ) );

    if ( SI::UI::checkbox( _tr( "Show landmark labels" ), &showLandmarkLabels_ ) )
    {
        changeLandmarkLabelsVisibility_();
    }

    const std::string text = fmt::format( f_tr( "Selected tooth: {}" ), toString( currentTid_ ) );
    ImGui::Text( "%s", text.c_str() );

    const auto prevToothLabel = s_tr( "Prev tooth" ) + "##ToothLandmarksPositioningPlugin";
    if ( MR::UI::button( prevToothLabel.c_str() ) )
    {
        onSelectAnotherTooth_( false );
    }
    ImGui::SameLine();
    const auto nextToothLabel = s_tr( "Next tooth" ) + "##ToothLandmarksPositioningPlugin";
    if ( MR::UI::button( nextToothLabel.c_str() ) )
    {
        onSelectAnotherTooth_( true );
    }

    if ( currentLm_ == DataModel::ToothLandmarkPoint::INVALID )
    {
        updateCurrentLandmarkToTheFirstUnaccepted_();
    }

    if ( !currentTid_.isValid() )
        return;

    const auto& landmarksMap = landmarkPointsToDefine_.at( currentTid_ );
    for ( const auto& [lm, accepted] : landmarksMap )
    {
        const std::string meaning = DataModel::toothLandmarkPointToMeaningMap.at( lm );
        const std::string lmName = fmt::format( "{} ({})##ToothLandmarksPositioningPlugin", toString( lm ), meaning );
        if ( SI::UI::radioButton( lmName.c_str(), (int*)&currentLm_, static_cast<int>( lm ) ) )
        {
            Logs::debug( "Selected landmark: {}", toString( currentLm_ ) );

            // we want to remove an already picked point while changing the landmark value
            resetPickedPoint_();
        }

        if ( accepted )
        {
            ImGui::SameLine();
            MR::UI::transparentText( _tr( "Accepted" ) );
        }
    }

    {
        const bool isButtonDisabled = !currentTid_.isValid() || !pickedLmPoint_.has_value() ||
            ( currentLm_ == DataModel::ToothLandmarkPoint::INVALID );
        ImGui::BeginDisabled( isButtonDisabled );

        const auto acceptLabel = s_tr( "Accept landmark" ) + "##ToothLandmarksPositioningPlugin";
        if ( MR::UI::button( acceptLabel.c_str() ) )
            onAcceptLandmark_();

        if ( isButtonDisabled )
            MR::UI::setTooltipIfHovered( _tr( "Any point has to be picked on the selected tooth." ) );

        ImGui::EndDisabled();
    }
}

void ToothLandmarksPositioningPlugin::changeLandmarkLabelsVisibility_()
{
    for ( const ToothID& tid : DataModel::getTeethIds( library_ ) )
        if ( const auto tooth = DataModel::getTooth( library_, tid ) )
            for ( const auto& child : tooth->children() )
                if ( auto ptsObj = std::dynamic_pointer_cast<MR::ObjectPoints>( child ) )
                    ptsObj->setVisualizeProperty(
                        showLandmarkLabels_, MR::VisualizeMaskType::Name, MR::ViewportMask::all() );

    forEachLandmarkPointObject_(
        [this]( const auto obj )
        { obj->setVisualizeProperty( showLandmarkLabels_, MR::VisualizeMaskType::Name, MR::ViewportMask::all() ); } );
}

void ToothLandmarksPositioningPlugin::onSelectAnotherTooth_( bool next )
{
    resetPickedPoint_();

    const int currentIndex = currentTid_.index();
    const int anotherIndex = next ? ( currentIndex + 1 ) : ( currentIndex - 1 );
    const ToothID newTid = ToothID::fromIndex( anotherIndex );
    if ( !newTid.isValid() )
        return;

    resetCurrentToothColor_();

    currentTid_ = newTid;
    setCurrentToothColor_();

    updateCurrentLandmarkToTheFirstUnaccepted_();
}

void ToothLandmarksPositioningPlugin::resetPickedPoint_()
{
    if ( pickedLmPoint_ )
        pickedLmPoint_.reset();

    if ( pickedLmPointObj_ )
    {
        pickedLmPointObj_->detachFromParent(); // from the tooth
        pickedLmPointObj_.reset();
    }
}

void ToothLandmarksPositioningPlugin::updateCurrentLandmarkToTheFirstUnaccepted_()
{
    bool updated = false;

    const auto& landmarksMap = landmarkPointsToDefine_.at( currentTid_ );
    for ( const auto& [lm, accepted] : landmarksMap )
    {
        if ( !accepted )
        {
            currentLm_ = lm;
            updated = true;
            break;
        }
    }

    if ( !updated )
        resetCurrentLandmark_();
}

void ToothLandmarksPositioningPlugin::onAcceptLandmark_()
{
    if ( !currentTid_.isValid() || !pickedLmPoint_ || currentLm_ == DataModel::ToothLandmarkPoint::INVALID )
        return;

    const auto& [pickedVert, pickedPoint] = *pickedLmPoint_;
    setLandmarkAndCreatePointObject_( currentTid_, pickedPoint );

    {
        const ToothID symmetricTid = currentTid_.symmetric();
        const auto symmetricTooth = DataModel::getTooth( library_, symmetricTid );
        // we can use the same vertex since topology of the symmetric teeth is the same
        const MR::Vector3f& symmetricPoint = symmetricTooth->meshPtr()->points[pickedVert];

        setLandmarkAndCreatePointObject_( symmetricTid, symmetricPoint );
    }

    updateCurrentLandmarkOnAccept_();
    resetPickedPoint_();

    needSave_ = true; // need save the library if at least one new landmark has been accepted
    showNeedSaveNotification_ = true; // to default
}

void ToothLandmarksPositioningPlugin::setLandmarkAndCreatePointObject_(
    const ToothID& toothId, const MR::Vector3f& point )
{
    const auto tooth = DataModel::getTooth( library_, toothId );
    tooth->setLandmarkPoint( currentLm_, point );

    auto lmPointObj = createPointObject_( currentLm_, point, sAcceptedPointColor );
    lmPointObj->setVisualizeProperty( showLandmarkLabels_, MR::VisualizeMaskType::Name, MR::ViewportMask::all() );
    tooth->addChild( lmPointObj );
    landmarkPointObjs_.at( toothId ).at( currentLm_ ) = std::move( lmPointObj );

    Logs::info(
        "Tooth: {}, accepted landmark: {}, position: {}, {}, {}", toString( toothId ), toString( currentLm_ ), point.x,
        point.y, point.z );
}

void ToothLandmarksPositioningPlugin::updateCurrentLandmarkOnAccept_()
{
    auto& landmarksMap = landmarkPointsToDefine_.at( currentTid_ );
    auto it = landmarksMap.find( currentLm_ );
    it->second = true; // accepted !!

    if ( std::next( it ) != landmarksMap.end() )
        currentLm_ = std::next( it )->first;
    else
        updateCurrentLandmarkToTheFirstUnaccepted_();
}

std::string ToothLandmarksPositioningPlugin::disableReason_() const
{
    if ( const auto checkLibraryLoaded =
             Libraries::LibrariesTeeth::instance().getLibrary( DataModel::getActiveCaseType() );
         !checkLibraryLoaded )
        return _tr( "No teeth library loaded" );

    return "";
}

bool ToothLandmarksPositioningPlugin::onSmilePluginEnable_()
{
    library_ = Libraries::LibrariesTeeth::instance().getLibrary( DataModel::getActiveCaseType() );
    if ( !library_ )
    {
        Logs::error( "No teeth library loaded." );
        return false;
    }
    else
    {
        const std::string libraryName =
            Libraries::LibrariesTeeth::instance().getLibraryName( DataModel::getActiveCaseType() );
        Logs::info( "Current teeth library: {}", libraryName );
    }

    const DentalBitset tids = DataModel::getTeethIds( library_ );
    if ( tids.empty() )
    {
        Logs::error( "No teeth exist." );
        return false;
    }

    const ToothID startTid = *tids.begin();
    if ( !startTid.isValid() )
    {
        Logs::error( "Start tooth ID is invalid: {}", toString( startTid ) );
        return false;
    }

    MR::SceneRoot::get().addChild( library_ );

    currentTid_ = startTid;
    setCurrentToothColor_();

    collectLandmarksToDefine_();

    return true;
}

void ToothLandmarksPositioningPlugin::collectLandmarksToDefine_()
{
    for ( const ToothID tid : DataModel::getTeethIds( library_ ) )
    {
        const DataModel::ToothType toothType = DataModel::getToothType( tid );
        const std::set<DataModel::ToothLandmarkPoint>& landmarksAllowed =
            DataModel::toothTypeToAllowedLandmarkPoints.at( toothType );
        if ( landmarksAllowed.empty() )
            continue;

        const auto tooth = DataModel::getTooth( library_, tid );
        if ( !tooth )
            continue;

        std::map<DataModel::ToothLandmarkPoint, bool> landmarksMap;
        std::map<DataModel::ToothLandmarkPoint, std::shared_ptr<MR::ObjectPoints>> pointObjsMap;

        for ( const DataModel::ToothLandmarkPoint lm : landmarksAllowed )
        {
            if ( !DataModel::toothLandmarkPointsToPlaceManually.contains( lm ) )
                continue;

            std::optional<MR::Vector3f> maybeLm = tooth->getLandmarkPoint( lm );
            if ( maybeLm && !VectorUtils::isZeroVector( *maybeLm ) )
            {
                auto ptsObj = createPointObject_( lm, *maybeLm, sAcceptedPointColor );
                tooth->addChild( ptsObj );

                pointObjsMap[lm] = std::move( ptsObj );
                landmarksMap[lm] = true;
            }
            else
            {
                pointObjsMap[lm] = nullptr;
                landmarksMap[lm] = false;
            }
        }

        landmarkPointsToDefine_.try_emplace( tid, std::move( landmarksMap ) );
        landmarkPointObjs_.try_emplace( tid, std::move( pointObjsMap ) );
    }
}

bool ToothLandmarksPositioningPlugin::onMouseClick_( MR::MouseButton button, int modifiers )
{
    if ( !currentTid_.isValid() )
        return false;

    if ( currentLm_ == DataModel::ToothLandmarkPoint::INVALID )
    {
        Logs::warn( "No landmarks selected: {}", toString( currentLm_ ) );
        return false;
    }

    if ( button == MR::MouseButton::Left && modifiers == 0 )
    {
        if ( const auto [pickedObj, hitPoint] = viewer->viewport().pick_render_object(); pickedObj )
        {
            if ( const auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( pickedObj ) )
            {
                if ( toothObj->getToothID() == currentTid_ )
                {
                    onProcessPick_( hitPoint.operator MR::PointOnFace() );
                }
                else
                {
                    Logs::warn( "Picked not selected tooth." );
                }
            }
        }
    }
    return false;
}

void ToothLandmarksPositioningPlugin::onProcessPick_( const MR::PointOnFace& pof )
{
    const auto tooth = DataModel::getTooth( library_, currentTid_ );
    const MR::Mesh& toothMesh = *tooth->meshPtr();
    const MR::VertId landmarkVert = toothMesh.getClosestVertex( pof );

    // for better tooth landmarks reflection on the teeth of the same jaw
    const MR::Vector3f& landmarkPoint = toothMesh.points[landmarkVert];

    pickedLmPoint_ = PickedPoint{ .v = landmarkVert, .p = landmarkPoint };

    Logs::debug(
        "Selected tooth: {}, selected landmark: {}, point: {}, {}, {}", toString( currentTid_ ), toString( currentLm_ ),
        landmarkPoint.x, landmarkPoint.y, landmarkPoint.z );

    if ( !landmarkPointObjs_.contains( currentTid_ ) || !landmarkPointsToDefine_.contains( currentTid_ ) )
    {
        Logs::error( "Weird selection of the current tid: {}", toString( currentTid_ ) );
        return;
    }

    if ( auto& landmarks = landmarkPointObjs_.at( currentTid_ ); landmarks.contains( currentLm_ ) )
    {
        if ( auto& landmarkObj = landmarks.at( currentLm_ ) )
        {
            landmarkObj->detachFromParent(); // from the tooth
            landmarkObj.reset(); // nullptr by default
            // will be added later on "Accept"
        }
    }

    if ( auto& landmarks = landmarkPointsToDefine_.at( currentTid_ );
         landmarks.contains( currentLm_ ) && landmarks.at( currentLm_ ) )
    {
        landmarks.at( currentLm_ ) = false; // unaccept, if already accepted
    }

    if ( pickedLmPointObj_ )
    {
        MR::PointCloud cloud;
        cloud.addPoint( landmarkPoint );
        pickedLmPointObj_->setPointCloud( std::make_shared<MR::PointCloud>( std::move( cloud ) ) );
        pickedLmPointObj_->setDirtyFlags( MR::DIRTY_ALL );
    }
    else
    {
        pickedLmPointObj_ = createPointObject_( currentLm_, landmarkPoint, sPickedPointColor );
        DataModel::getTooth( library_, currentTid_ )->addChild( pickedLmPointObj_ );
    }
}

std::shared_ptr<MR::ObjectPoints> ToothLandmarksPositioningPlugin::createPointObject_(
    const DataModel::ToothLandmarkPoint lm, const MR::Vector3f& point, const MR::Color& color )
{
    MR::ObjectPoints ptsObj;
    ptsObj.setFrontColor( color, false );
    ptsObj.setPointSize( 15.f );
    ptsObj.setName( toString( lm ) );
    ptsObj.setPickable( false );
    ptsObj.setVisible( true );
    ptsObj.setAncillary( true ); // to avoid serializing

    MR::PointCloud cloud;
    cloud.addPoint( point );
    ptsObj.setPointCloud( std::make_shared<MR::PointCloud>( std::move( cloud ) ) );

    return std::make_shared<MR::ObjectPoints>( std::move( ptsObj ) );
}

void ToothLandmarksPositioningPlugin::setCurrentToothColor_() const
{
    MR::MeshTexture texture;

    const MR::Color color{ 255, 255, 204, 127 };
    texture.pixels = { color };
    texture.resolution = { 1, 1 };

    const auto currentTooth = DataModel::getTooth( library_, currentTid_ );

    MR::VertUVCoords uvs;
    const int validVertsCount = currentTooth->meshPtr()->topology.lastValidVert() + 1;
    uvs.reserve( validVertsCount );
    for ( int i = 0; i < validVertsCount; ++i )
        uvs.emplace_back( MR::UVCoord{ 0.5f, 0.5f } );

    currentTooth->setVisualizeProperty( true, MR::MeshVisualizePropertyType::Texture, MR::ViewportMask::all() );
    currentTooth->setTextures( { std::move( texture ) } );
    currentTooth->setUVCoords( std::move( uvs ) );
}

void ToothLandmarksPositioningPlugin::resetCurrentToothColor_() const
{
    const auto currentTooth = DataModel::getTooth( library_, currentTid_ );
    DentalMeshObjectUtils::resetTextures( currentTooth );
}

void ToothLandmarksPositioningPlugin::preDraw_()
{
    const MR::Vector3f toUser = viewer->viewport().getBackwardDirection();
    constexpr float cShiftContour = 0.1f;
    const MR::AffineXf3f xf = MR::AffineXf3f::translation( cShiftContour * toUser );

    if ( pickedLmPointObj_ )
        pickedLmPointObj_->setXf( xf );

    for ( const ToothID& tid : DataModel::getTeethIds( library_ ) )
        if ( const auto tooth = DataModel::getTooth( library_, tid ) )
            for ( const auto& child : tooth->children() )
                if ( auto ptsObj = std::dynamic_pointer_cast<MR::ObjectPoints>( child ) )
                    ptsObj->setXf( xf );
}

bool ToothLandmarksPositioningPlugin::onSmilePluginDisable_()
{
    if ( needSave_ && showNeedSaveNotification_ )
    {
        MR::pushNotification(
            { .text = _tr( "You didn't save your changes." ),
              .type = MR::NotificationType::Error,
              .lifeTimeSec = 5.f,
              .tags = MR::NotificationTags::Important } );

        showNeedSaveNotification_ = false;
        return false;
    }
    else
    {
        reset_();
        return true;
    }
}

void ToothLandmarksPositioningPlugin::visibilityOnEnable_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    Visibility::setOriginalScansVisible( false, jawPair );
    Visibility::setJawScansVisible( false, jawPair );
    Visibility::setGingivaScansVisible( false, jawPair );
    Visibility::setCrownsTreesVisible( false, jawPair );
    Visibility::setGingivasVisible( false, jawPair );
    Visibility::setArchesVisible( false, jawPair );
    Visibility::setTeethTreesVisible( false, jawPair );
}

void ToothLandmarksPositioningPlugin::visibilityOnDisable_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    Visibility::setTeethTreesVisible( true, jawPair );
    Visibility::setGingivasVisible( true, jawPair );
}

void ToothLandmarksPositioningPlugin::setCameraOnEnable_()
{
    CameraUtils::setRightView( viewer->viewport().id );
}

void ToothLandmarksPositioningPlugin::setCameraOnDisable_()
{
    CameraUtils::setFrontView( viewer->viewport().id );
}

void ToothLandmarksPositioningPlugin::resetCurrentLandmark_()
{
    currentLm_ = DataModel::ToothLandmarkPoint::INVALID;
}

void ToothLandmarksPositioningPlugin::resetLandmarkMaps_()
{
    landmarkPointsToDefine_.clear();

    forEachLandmarkPointObject_(
        []( std::shared_ptr<MR::ObjectPoints> obj )
        {
            if ( obj )
            {
                obj->detachFromParent();
                obj.reset();
            }
        } );

    landmarkPointObjs_.clear();
}

void ToothLandmarksPositioningPlugin::forEachLandmarkPointObject_(
    std::function<void( std::shared_ptr<MR::ObjectPoints> )> action )
{
    for ( auto& [tid, lmToObjMap] : landmarkPointObjs_ )
        for ( auto& [lm, obj] : lmToObjMap )
            if ( obj )
                action( obj );
}

void ToothLandmarksPositioningPlugin::resetTeethChildren_()
{
    for ( const ToothID& tid : DataModel::getTeethIds( library_ ) )
        if ( const auto tooth = DataModel::getTooth( library_, tid ) )
            for ( const auto& child : tooth->children() )
                if ( auto ptsObj = std::dynamic_pointer_cast<MR::ObjectPoints>( child ) )
                {
                    ptsObj->detachFromParent();
                    ptsObj.reset();
                }
}

void ToothLandmarksPositioningPlugin::reset_()
{
    resetCurrentToothColor_();
    resetCurrentLandmark_();
    resetPickedPoint_();

    resetLandmarkMaps_();
    resetTeethChildren_();

    library_->detachFromParent();
    library_.reset();

    currentTid_.reset();

    showLandmarkLabels_ = false;

    needSave_ = false;
    showNeedSaveNotification_ = true;
}

MR_REGISTER_RIBBON_ITEM( ToothLandmarksPositioningPlugin )
