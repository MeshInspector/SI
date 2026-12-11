// The PDF report is a developer tool of the Windows build, where MeshLib brings libharu; other builds have none
#ifdef _WIN32

#include "CaseSummaryPdf.h"

#include "SIPdf.h"

#include "SmileInspectorCommonPlugins/AtlasButton.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DataModelUtils/i18n.h"
#include "DataModelUtils/L10nDictionary.h"

#include "DataModel/Attachment.h"

#include "MRViewer/MRFileDialog.h"

#include <hpdf.h>
#include <hpdf_types.h>

namespace CaseSummaryPdf
{
// SP:: I do now know who and why scale pics by 40%.
// So I'll reduce the size back.
// SP::TODO Understand and think about proper solution
constexpr const float scaleCoeffLogo = 1.f / 1.4f;
constexpr const float pdfTextSize = 10.f;
constexpr const float offsetFromTitle = 100.f;
constexpr const float scaleCoeff = 0.5f;
constexpr const float shemaWidth = 1026.f;
constexpr const float shemaHeight = 82.f;
constexpr const MR::Vector3f lineColor( 0.5f, 0.5f, 1.f );
constexpr const float labelFontSize = 8.f;
constexpr const float spacingForBothSidesLabels = 200.f;
constexpr const float lineLenght = 40.f;

const std::vector<AtlasButton>& getButtonsConfig()
{
    return MLHelpers::getConfig<std::vector<AtlasButton>, "technical.ToothChartLayout.buttons">();
}

std::pair<float, float> loadToothSchema( SI::Pdf& pdfFile, float spacing = 0.f )
{
    auto y = pdfFile.getCursorPosY();
    pdfFile.setCursorPosY( y - offsetFromTitle );
    const MR::Vector2f schema_size{ scaleCoeff * shemaWidth, scaleCoeff * shemaHeight };
    pdfFile.addImageFromFile(
        ImGuiHelpers::getPngFileByNameFromResource( "toothchart/schema_upper.png" ), { schema_size } );

    y = pdfFile.getCursorPosY();
    pdfFile.setCursorPosY( y - spacing );

    pdfFile.addImageFromFile(
        ImGuiHelpers::getPngFileByNameFromResource( "toothchart/schema_lower.png" ), { schema_size } );

    return { pdfFile.getCursorPosX(), pdfFile.getCursorPosY() };
}

MR::Vector2f drawSchemaWithStatus(
    SI::Pdf& pdfFile, DentalContainer<MR::Vector2f>& teethCenters, float spacing = 0.f, bool addDentalLabels = false )
{
    float cursorPosYStart = pdfFile.getCursorPosY() - lineLenght - 18.f;
    const std::vector<AtlasButton>& cfgButtons = getButtonsConfig();
    auto [cursorPosX, cursorPosY] = loadToothSchema( pdfFile, spacing );

    cursorPosY += scaleCoeff * shemaHeight; // SP:: I do not know why...
    for ( const auto& tooth : cfgButtons )
    {
        auto toothId = ToothID::fromFdi( tooth.fdi );
        bool lower = toothId.isLower();
        float yShift = lower ? 0.f : shemaHeight;
        float yPos = shemaHeight / 2.f + yShift;
        float xPos = tooth.uv.x + tooth.uvSize.x / 2.f;
        if ( lower )
            yPos -= ( 18.f ); // SI::Pdf::spacing
        else
            yPos += spacing / scaleCoeff;

        xPos *= scaleCoeff;
        yPos *= scaleCoeff;

        teethCenters[toothId] = { xPos, yPos };

        const ToothChartStatus status = DataModel::getToothStatus( DataModel::getActiveJawPair(), toothId );
        const std::string toothLabel = toString( toothId );
        const bool drawsSign = status == ToothChartStatus::Extracted || status == ToothChartStatus::NotExist;
        xPos -= drawsSign ? pdfTextSize / 2.f : pdfFile.getToothLabelTextWidth( toothLabel ) / 2.f;

        pdfFile.setCursorPosX( cursorPosX + xPos );
        pdfFile.setCursorPosY( cursorPosY + yPos );

        if ( status == ToothChartStatus::Extracted )
        {
            pdfFile.setCursorPosY( pdfFile.getCursorPosY() - 5.f );
            pdfFile.addImageFromFile(
                ImGuiHelpers::getPngFileByNameFromResource( "toothchart/extracted_tooth_sign.png" ),
                { { 10.f, 10.f } } );
        }
        else if ( status == ToothChartStatus::NotExist )
        {
            pdfFile.setCursorPosY( pdfFile.getCursorPosY() - 5.f );
            pdfFile.addImageFromFile(
                ImGuiHelpers::getPngFileByNameFromResource( "toothchart/missing_tooth_sign.png" ), { { 10.f, 10.f } } );
        }
        else
            pdfFile.addToothLabelText( toothLabel );
    }
    if ( addDentalLabels )
    {
        constexpr const float labelLenght = 10.f;
        auto box = pdfFile.getPageWorkArea();
        float cursorPosXStart = box.min.x;
        float cursorPosXEnd = box.max.x;
        float cursorPosYEnd = cursorPosY - lineLenght;

        pdfFile.setCursorPosX( cursorPosXStart );
        pdfFile.setCursorPosY( cursorPosYStart );
        pdfFile.addText( i18n::l10n( "Additive" ) );

        pdfFile.setCursorPosX( cursorPosXEnd - labelLenght * labelFontSize );
        pdfFile.setCursorPosY( cursorPosYStart );
        pdfFile.addText( i18n::l10n( "Additive" ) );

        pdfFile.setCursorPosX( cursorPosXStart );
        pdfFile.setCursorPosY( cursorPosYEnd );
        pdfFile.addText( i18n::l10n( "Additive" ) );

        pdfFile.setCursorPosX( cursorPosXEnd - labelLenght * labelFontSize );
        pdfFile.setCursorPosY( cursorPosYEnd );
        pdfFile.addText( i18n::l10n( "Additive" ) );

        pdfFile.setCursorPosX( cursorPosXStart );
        pdfFile.setCursorPosY( cursorPosYStart - shemaHeight - 2 * lineLenght );
        pdfFile.addText( i18n::l10n( "Subtractive" ) );

        pdfFile.setCursorPosX( cursorPosXEnd - labelLenght * labelFontSize );
        pdfFile.setCursorPosY( cursorPosYStart - shemaHeight - 2 * lineLenght );
        pdfFile.addText( i18n::l10n( "Subtractive" ) );

        pdfFile.setCursorPosX( cursorPosXStart );
        pdfFile.setCursorPosY( cursorPosYEnd + shemaHeight + 2 * lineLenght );
        pdfFile.addText( i18n::l10n( "Subtractive" ) );

        pdfFile.setCursorPosX( cursorPosXEnd - labelLenght * labelFontSize );
        pdfFile.setCursorPosY( cursorPosYEnd + shemaHeight + 2 * lineLenght );
        pdfFile.addText( i18n::l10n( "Subtractive" ) );
    }
    return { cursorPosX, cursorPosY };
}

void addTable( SI::Pdf& pdfFile )
{
    const std::string& caseName = DataModel::Case::instance().getCaseName();
    const DataModel::CaseMetadata& metadata = DataModel::Case::instance().getCaseMetadata();

    auto doctorName = metadata.doctorFirstName + " " + metadata.doctorLastName;
    auto patientName = metadata.patientFirstName + " " + metadata.patientLastName;

    const auto& jawPair = DataModel::getActiveJawPair();
    // SP:: no aligner for initial stage
    const int upperAlignersNumber = std::max( 0, DataModel::getTeethStagesCount( jawPair, JawType::Upper ) - 1 );
    const int lowerAlignersNumber = std::max( 0, DataModel::getTeethStagesCount( jawPair, JawType::Lower ) - 1 );

    pdfFile.newTable( 2 );
    pdfFile.setTableCustomRule(
        []( int, int column, const std::string& cellValueText )
        {
            SI::Pdf::CellCustomParams cellCustomParams;
            cellCustomParams.colorCellBg = MR::Color::white();
            cellCustomParams.colorCellBorder = MR::Color::white();
            if ( column )
                cellCustomParams.alignment = HPDF_TALIGN_RIGHT;
            else
                cellCustomParams.alignment = HPDF_TALIGN_LEFT;
            cellCustomParams.text = cellValueText;
            cellCustomParams.fontSize = 8.f;
            return cellCustomParams;
        } );

    // auto x = pdfFile.getCursorPosX() + 200;
    // pdfFile.setCursorPosX( x );

    (void)pdfFile.addRow( { { i18n::l10n( "Order" ) }, { caseName } } );
    (void)pdfFile.addRow( { { i18n::l10n( "Patient" ) }, { patientName } } );
    (void)pdfFile.addRow( { { i18n::l10n( "Doctor" ) }, { doctorName } } );
    (void)pdfFile.addRow( { { i18n::l10n( "Maxillary aligners number" ) }, { upperAlignersNumber } } );
    (void)pdfFile.addRow( { { i18n::l10n( "Mandibular aligners number" ) }, { lowerAlignersNumber } } );
}
void pageHeader( SI::Pdf& pdfFile )
{
    if ( !pdfFile )
    {
        return;
    }
    float logoWidth = 72;
    float logoHeight = 72.f;
    const MR::Vector2f size{ scaleCoeffLogo * logoWidth, scaleCoeffLogo * logoHeight };
    pdfFile.addImageFromFile( ImGuiHelpers::getPngFileByNameFromResource( "SmileInspectorLogo.png" ), { size } );
    addTable( pdfFile );
}

void chapterPhoto( SI::Pdf& pdfFile, const std::vector<std::filesystem::path> downloadedFiles )
{
    pageHeader( pdfFile );
    pdfFile.addText( i18n::l10n( "Treatment plan and photo" ), true );

    constexpr const float photoWidth = 170.f;
    float currentX = pdfFile.getCursorPosX();
    float currentY = pdfFile.getCursorPosY();
    float minNewYPos = FLT_MAX;

    size_t length = downloadedFiles.size();
    for ( size_t i = 0; i < length; i++ )
    {
        if ( i % 3 == 0 ) // new row
        {
            currentX = pdfFile.getCursorPosX();
            currentY = pdfFile.getCursorPosY();
            if ( currentY > minNewYPos )
            {
                currentY = minNewYPos;
            }
            minNewYPos = pdfFile.getCursorPosY();
        }
        pdfFile.setCursorPosX( currentX + ( photoWidth + 2 ) * ( i % 3 ) );
        pdfFile.setCursorPosY( currentY );
        SI::Pdf::ImageParams pdfImageParams;
        pdfImageParams.size = { photoWidth, 0.f };
        pdfImageParams.uniformScaleFromWidth = true;
        pdfFile.addImageFromFile( downloadedFiles[i], pdfImageParams );
        if ( minNewYPos > pdfFile.getCursorPosY() )
        {
            minNewYPos = pdfFile.getCursorPosY();
        }
        if ( currentY < pdfFile.getCursorPosY() ) // new page
        {
            auto pageWorkArea = pdfFile.getPageWorkArea();
            float borderFieldTop = pageWorkArea.max.y;
            currentY = borderFieldTop;
            minNewYPos = pdfFile.getCursorPosY();
        }
    }
    pdfFile.newPage();
}

void chapterTreatmentSummary( SI::Pdf& pdfFile )
{
    pageHeader( pdfFile );
    pdfFile.addText( i18n::l10n( "Treatment summary" ), true );
    pdfFile.newPage();
}

void drawContactIpr(
    SI::Pdf& pdfFile, const DentalContainer<MR::Vector2f>& teethCenters, ToothID id, ToothID nid,
    const std::map<int, float>& ipr, const MR::Vector2f& anchor )
{
    float dir = id.isLower() ? -1.f : 1.f;
    MR::Vector2f center0 = anchor + teethCenters[id];
    MR::Vector2f center1 = anchor + teethCenters[nid];
    MR::Vector2f center = 0.5f * ( center0 + center1 );
    if ( id.isLower() )
        center.y -= 18.f; // SI::Pdf::spacing

    HPDF_Page page = pdfFile.getActivePage();
    HPDF_Font font = pdfFile.getFont();
    HPDF_Page_SetLineWidth( page, 2.0f );
    HPDF_Page_SetRGBStroke( page, lineColor.x, lineColor.y, lineColor.z );
    HPDF_Page_SetLineCap( page, HPDF_ROUND_END );

    HPDF_Page_MoveTo( page, center.x, center.y );
    float lineEndY = center.y + dir * lineLenght;
    HPDF_Page_LineTo( page, center.x, lineEndY );
    HPDF_Page_Stroke( page );

    MR::Vector2f stageLabelStart( center.x, lineEndY );
    MR::Vector2f fontSizeXVector( labelFontSize, 0.f );
    MR::Vector2f fontSizeYVector( 0.f, labelFontSize );
    MR::Vector2f twoFullFontSizeVector( 1.8f * labelFontSize, labelFontSize );
    MR::Vector2f twoFullFontSizeVectorDown = twoFullFontSizeVector;
    twoFullFontSizeVectorDown.y *= -1.f;
    for ( const auto& stageIPR : ipr )
    {
        int stage = stageIPR.first;
        float value = stageIPR.second;

        // SP:: stage number label
        MR::Box2f rect;
        rect.include( stageLabelStart - fontSizeXVector );
        rect.include( stageLabelStart + fontSizeXVector + 2.f * dir * fontSizeYVector );

        HPDF_Page_SetFontAndSize( page, font, labelFontSize );
        HPDF_Page_SetTextLeading( page, labelFontSize );
        HPDF_Page_SetRGBFill( page, lineColor.x, lineColor.y, lineColor.z );

        HPDF_Page_BeginText( page );
        HPDF_Page_TextRect(
            page, rect.min.x, rect.max.y, rect.max.x, rect.min.y, fmt::format( "{}", stage ).c_str(),
            HPDF_TALIGN_CENTER, nullptr );

        // SP:: up value label
        HPDF_Page_SetRGBFill( page, 0.3f, 0.3f, 0.3f );
        MR::Box2f rectUP = rect;
        rectUP.min += twoFullFontSizeVector - fontSizeXVector;
        rectUP.max += twoFullFontSizeVector + fontSizeXVector;
        HPDF_Page_TextRect(
            page, rectUP.min.x, rectUP.max.y, rectUP.max.x, rectUP.min.y, fmt::format( "{:.2f}", value ).c_str(),
            HPDF_TALIGN_CENTER, nullptr );

        // SP:: bottom value label
        HPDF_Page_SetRGBFill( page, 0.f, 0.f, 0.f );
        MR::Box2f rectDown = rect;
        rectDown.min += twoFullFontSizeVectorDown;
        rectDown.max += twoFullFontSizeVectorDown;
        HPDF_Page_TextRect(
            page, rectDown.min.x, rectDown.max.y, rectDown.max.x, rectDown.min.y,
            fmt::format( "{:.2f}", value ).c_str(), HPDF_TALIGN_CENTER, nullptr );
        HPDF_Page_EndText( page );

        // SP::Midline
        MR::Vector2f midlineSeparatorStart;
        midlineSeparatorStart.x = rect.max.x;
        midlineSeparatorStart.y = ( rect.max.y + rect.min.y ) / 2.f;
        MR::Vector2f midlineSeparatorStop = midlineSeparatorStart + 1.5f * fontSizeXVector;

        HPDF_Page_SetRGBStroke( page, 0.f, 0.f, 0.f );
        HPDF_Page_MoveTo( page, midlineSeparatorStart.x, midlineSeparatorStart.y );
        HPDF_Page_LineTo( page, midlineSeparatorStop.x, midlineSeparatorStop.y );
        HPDF_Page_Stroke( page );
    }
}

void drawSeparationLabels(
    SI::Pdf& pdfFile, const DentalContainer<MR::Vector2f>& teethCenters, const MR::Vector2f& anchor )
{
    auto iprMap = DataModel::getActiveJawPair()->getIPR();
    for ( const auto& contactIpr : iprMap )
    {
        const auto& toothId = contactIpr.first.toothId;
        const auto& nextToothId = contactIpr.first.nextToothId;
        drawContactIpr( pdfFile, teethCenters, toothId, nextToothId, contactIpr.second, anchor );
    }
}

void chapterSeparationSchema( SI::Pdf& pdfFile )
{
    pageHeader( pdfFile );
    pdfFile.addText( i18n::l10n( "Separation schema" ), true );

    DentalContainer<MR::Vector2f> teethCenters;
    MR::Vector2f anchor = drawSchemaWithStatus( pdfFile, teethCenters );
    drawSeparationLabels( pdfFile, teethCenters, anchor );

    pdfFile.newPage();
}

void drawToothAttachmentLabelsOneSide(
    SI::Pdf& pdfFile, const DentalContainer<MR::Vector2f>& teethCenters, ToothID id,
    std::vector<std::pair<int, int>> startStop, const MR::Vector2f& anchor, bool sub = false )
{
    float dir = id.isLower() ? -1.f : 1.f;
    if ( sub )
        dir = -dir;
    MR::Vector2f center = anchor + teethCenters[id];
    if ( id.isLower() )
    {
        center.y -= 18.f; // SI::Pdf::spacing
    }
    if ( sub )
    {
        center.y += 2 * dir * 18.f; // SI:: move to tooth icon top (tooth cusp)
    }
    else
        center.y += dir * 18.f; // SI:: move to tooth icon bottom

    HPDF_Page page = pdfFile.getActivePage();
    auto font = pdfFile.getFont();

    HPDF_Page_SetLineWidth( page, 2.0f );
    HPDF_Page_SetRGBStroke( page, lineColor.x, lineColor.y, lineColor.z );
    HPDF_Page_SetLineCap( page, HPDF_ROUND_END );

    HPDF_Page_MoveTo( page, center.x, center.y );
    float lineEndY = center.y + dir * 40.f;
    HPDF_Page_LineTo( page, center.x, lineEndY );
    HPDF_Page_Stroke( page );

    MR::Vector2f stageLabelStart( center.x, lineEndY + 2.f );
    MR::Vector2f fontSizeXVector( labelFontSize, 0.f );
    MR::Vector2f fontSizeYVector( 0.f, labelFontSize );

    int numStages = DataModel::StageController::instance().count();

    for ( auto& ss : startStop )
    {
        // SP:: stage number label
        MR::Box2f rect;
        rect.include( stageLabelStart - 3 * fontSizeXVector );
        rect.include( stageLabelStart + 3 * fontSizeXVector + 1.5f * dir * fontSizeYVector );

        HPDF_Page_SetFontAndSize( page, font, labelFontSize );
        HPDF_Page_SetTextLeading( page, labelFontSize );
        HPDF_Page_SetRGBFill( page, lineColor.x, lineColor.y, lineColor.z );

        HPDF_Page_BeginText( page );
        HPDF_Page_TextRect(
            page, rect.min.x, rect.max.y, rect.max.x, rect.min.y,
            fmt::format( "{}-{}", ss.first, std::min( ss.second, numStages ) ).c_str(), HPDF_TALIGN_CENTER, nullptr );
        HPDF_Page_EndText( page );

        float newStartY = dir * std::max( dir * rect.min.y, dir * rect.max.y );
        stageLabelStart.y = newStartY;
    }
}

void drawAttachmentsLabels(
    SI::Pdf& pdfFile, const DentalContainer<MR::Vector2f>& teethCenters, const MR::Vector2f& anchor,
    bool bothSides = false )
{
    if ( auto jawPair = DataModel::getActiveJawPair() )
    {
        for ( const auto& tooth : DataModel::getTeeth( jawPair ) )
        {
            auto attachments = DataModel::getAttachments( tooth );
            if ( attachments.size() )
            {
                std::vector<std::pair<int, int>> startStop, startStopAdd, startStopSub;
                for ( const auto& attachment : attachments )
                {
                    [[maybe_unused]] const auto libName = attachment->getLibraryName();
                    [[maybe_unused]] const auto shapeName = attachment->getShapeName();
                    [[maybe_unused]] const auto& xfFromShape = attachment->getXfFromShape();
                    [[maybe_unused]] auto volumeMod = attachment->getVolumeModificationType();
                    const auto& range = attachment->getAvailabilityRange();
                    if ( bothSides )
                    {
                        if ( volumeMod == DataModel::Attachment::VolumeModificationType::VOLUME_ADD )
                        {
                            startStopAdd.push_back( { range.stageStart, range.stageEnd } );
                        }
                        else
                        {
                            startStopSub.push_back( { range.stageStart, range.stageEnd } );
                        }
                    }
                    else
                        startStop.push_back( { range.stageStart, range.stageEnd } );
                }
                if ( bothSides )
                {
                    if ( startStopAdd.size() )
                        drawToothAttachmentLabelsOneSide(
                            pdfFile, teethCenters, ( *tooth )->getToothID(), startStopAdd, anchor );
                    if ( startStopSub.size() )
                        drawToothAttachmentLabelsOneSide(
                            pdfFile, teethCenters, ( *tooth )->getToothID(), startStopSub, anchor, true );
                }
                else
                    drawToothAttachmentLabelsOneSide(
                        pdfFile, teethCenters, ( *tooth )->getToothID(), startStop, anchor );
            }
        }
    }
}

void chapterAttachmentsSpecification( SI::Pdf& pdfFile )
{
    pageHeader( pdfFile );
    pdfFile.addText( i18n::l10n( "Attachments specification" ), true );

    DentalContainer<MR::Vector2f> teethCenters;
    MR::Vector2f anchor = drawSchemaWithStatus( pdfFile, teethCenters );
    drawAttachmentsLabels( pdfFile, teethCenters, anchor );

    pdfFile.newPage();
}

void chapterAlignersSpecification( SI::Pdf& pdfFile )
{
    pageHeader( pdfFile );
    pdfFile.addText( i18n::l10n( "Aligners specification" ), true );

    DentalContainer<MR::Vector2f> teethCenters;
    MR::Vector2f anchor = drawSchemaWithStatus( pdfFile, teethCenters, spacingForBothSidesLabels, true );
    drawAttachmentsLabels( pdfFile, teethCenters, anchor, true );

    pdfFile.newPage();
}

void chapterAdditionalInfo( SI::Pdf& pdfFile )
{
    pageHeader( pdfFile );
    pdfFile.addText( i18n::l10n( "Additional information" ), true );
}

void pdf( const std::filesystem::path& savePath, const std::vector<std::filesystem::path>* downloadedFiles )
{
    if ( !DataModel::isCaseOpened() )
        return;

    if ( savePath.empty() )
        return;

    SI::PdfParameters params;
    params.defaultFont = Utils::Platform::findFontFile( "NotoSans-Regular.ttf" );
    params.tableFont = Utils::Platform::findFontFile( "NotoSansMono-Regular.ttf" );
    params.toothLabelFont = Utils::Platform::findFontFile( "SmileInspectorPalmer.ttf" );
    params.titleSize = 12;
    params.textSize = pdfTextSize;
    SI::Pdf pdfFile( params );
    if ( !pdfFile )
    {
        return;
    }
    const auto lang = MLHelpers::getConfig<std::string, "technical.personal.CaseSummaryPdfLang">();
    i18n::pushLang( lang.c_str() );

    std::string title = i18n::l10n( "Treatment plan" );

    pdfFile.addText( title, true );
    if ( downloadedFiles && downloadedFiles->size() )
        chapterPhoto( pdfFile, *downloadedFiles );
    chapterTreatmentSummary( pdfFile );
    chapterSeparationSchema( pdfFile );
    chapterAttachmentsSpecification( pdfFile );
    chapterAlignersSpecification( pdfFile );
    chapterAdditionalInfo( pdfFile );

    i18n::popLang();
    pdfFile.saveToFile( savePath );
}

std::filesystem::path getSummaryPdfFileNameWithExtension()
{
    std::string id = DataModel::isCaseOpenedFromCMS() ? DataModel::Case::instance().getCloudCMSId()
                                                      : DataModel::Case::instance().getCaseName();
    std::filesystem::path fileName( fmt::format( "case_summary_info_{}.pdf", id ) );
    return fileName;
}

} // namespace CaseSummaryPdf

#endif // _WIN32
