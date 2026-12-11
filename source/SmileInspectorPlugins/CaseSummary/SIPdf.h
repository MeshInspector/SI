#pragma once

// The PDF report is a developer tool of the Windows build, where MeshLib brings libharu; other builds have none
#ifdef _WIN32

#include "../exports.h"

#include "MRMesh/MRBox.h"
#include "MRMesh/MRColor.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector2.h"

#include <hpdf.h>
#include <hpdf_types.h>

#include <filesystem>
#include <optional>
#include <variant>

namespace SI
{

/**
 * @brief Parameters of document style
 */
struct PdfParameters
{
    float titleSize = 18.f;
    float textSize = 14.f;

    /// <summary>
    /// Fonts included in libharu
    /// please note that using default font does not allow UTF-8 encoding
    /// </summary>
    enum class BuildinFont
    {
        Courier,
        CourierBold,
        CourierOblique,
        CourierBoldOblique,
        Helvetica,
        HelveticaBold,
        HelveticaOblique,
        HelveticaBoldOblique,
        TimesRoman,
        TimesBold,
        TimesItalic,
        TimesBoldItalic,
        Symbol,
        ZapfDingbats,
        Count
    };

    /**
     * @brief Font name
     */
    std::variant<BuildinFont, std::filesystem::path> defaultFont = BuildinFont::Helvetica;
    std::variant<BuildinFont, std::filesystem::path> defaultFontBold = BuildinFont::HelveticaBold;
    /**
     * Font name for table (monospaced)
     */
    std::variant<BuildinFont, std::filesystem::path> tableFont = BuildinFont::Courier;
    std::variant<BuildinFont, std::filesystem::path> tableFontBold = BuildinFont::CourierBold;
    /**
     * Font carrying the tooth position glyphs, which the body font does not have
     */
    std::variant<BuildinFont, std::filesystem::path> toothLabelFont = BuildinFont::Helvetica;
};

/**
 * Class for simple creation pdf.
 */
class Pdf
{
public:
    /// Ctor
    SMILEINSPECTORPLUGINS_API Pdf( const PdfParameters& params = PdfParameters() );
    SMILEINSPECTORPLUGINS_API Pdf( Pdf&& other ) noexcept;
    SMILEINSPECTORPLUGINS_API Pdf& operator=( Pdf other ) noexcept; // Sic, passing by value.
    /// Dtor. Automatically do close
    SMILEINSPECTORPLUGINS_API ~Pdf();

    /**
     * Add text block in current cursor position.
     * Move cursor.
     * Box horizontal size is page width without offset.
     * Box vertical size is automatically for text.
     * horAlignment = left
     * if isTitle - horAlignment = center, use titleFontSize
     */
    SMILEINSPECTORPLUGINS_API void addText( const std::string& text, bool isTitle = false );

    // Same as addText, with the font that carries the tooth position glyphs of the Palmer notation
    SMILEINSPECTORPLUGINS_API void addToothLabelText( const std::string& text );

    /**
     * Add set of pair string - value in current cursor position.
     * Move cursor.
     * Box horizontal size is page width without offset.
     * Box vertical size is automatically for text.
     */
    SMILEINSPECTORPLUGINS_API void addTable( const std::vector<std::pair<std::string, float>>& table );

    struct PaletteRowStats
    {
        MR::Color color;
        std::string rangeMin;
        std::string rangeMax;
        std::string percent;
    };
    SMILEINSPECTORPLUGINS_API void addPaletteStatsTable( const std::vector<PaletteRowStats>& paletteStats );

    /// Parameters to adding image from file
    struct ImageParams
    {
        /// image size in page space
        /// if == {0, 0} - use image size
        /// if .x or .y < 0 use the available page size from the current cursor position (caption size is also accounted
        /// for)
        MR::Vector2f size;
        /// caption if not empty - add caption under marks (if exist) or image.
        std::string caption;
        /// set height to keep same scale as width scale
        bool uniformScaleFromWidth = false;
    };
    /**
     * @brief Add image from file in current cursor position.
     * If image bigger than page size, autoscale image to page size.
     * Move cursor.
     */
    SMILEINSPECTORPLUGINS_API void addImageFromFile(
        const std::filesystem::path& imagePath, const ImageParams& params );

    /// Add new pageand move cursor on it
    SMILEINSPECTORPLUGINS_API void newPage();

    /// Save document to file
    SMILEINSPECTORPLUGINS_API void saveToFile( const std::filesystem::path& documentPath );

    void setCursorPosX( float posX ) { cursorX_ = posX; }
    void setCursorPosY( float posY ) { cursorY_ = posY; }
    float getCursorPosX() const { return cursorX_; }
    float getCursorPosY() const { return cursorY_; }

    SMILEINSPECTORPLUGINS_API MR::Vector2f getPageSize() const;
    SMILEINSPECTORPLUGINS_API MR::Box2f getPageWorkArea() const;

    /// Checking the ability to work with a document
    SMILEINSPECTORPLUGINS_API operator bool() const;

    // Table part
    struct EmptyCell
    {};
    // class to convert values to string with set format
    struct Cell
    {
        using Value = std::variant<int, float, bool, std::string, EmptyCell>;
        Value data;

        template <typename T>
        Cell( T value ) : data( value )
        {}

        // get strang from contained value
        // \param fmtStr format string like fmt::format
        SMILEINSPECTORPLUGINS_API std::string toString( const std::string& fmtStr = "{}" ) const;
    };

    // set up new table (clear table customization, reset parameters to default values)
    SMILEINSPECTORPLUGINS_API void newTable( int columnCount );
    // set table column widths
    SMILEINSPECTORPLUGINS_API MR::Expected<void> setTableColumnWidths( const std::vector<float>& widths );
    // add in pdf table row with titles
    SMILEINSPECTORPLUGINS_API MR::Expected<void> addTableTitles( const std::vector<std::string>& titles );
    // set format for conversion values to string for each column
    SMILEINSPECTORPLUGINS_API MR::Expected<void> setColumnValuesFormat( const std::vector<std::string>& formats );
    // add in pdf table row with values
    SMILEINSPECTORPLUGINS_API MR::Expected<void> addRow( const std::vector<Cell>& cells );
    // return text width (for table font parameters)
    SMILEINSPECTORPLUGINS_API float getTableTextWidth( const std::string& text );

    // Width of a tooth label in the font that carries the tooth position glyphs
    SMILEINSPECTORPLUGINS_API float getToothLabelTextWidth( const std::string& text );
    // parameters to customization table cell
    struct CellCustomParams
    {
        std::optional<MR::Color> colorText;
        std::optional<MR::Color> colorCellBg;
        std::optional<MR::Color> colorCellBorder;
        std::optional<std::string> text;
        // SP::TODO Use own enum for alignment, do not reuse Haru
        HPDF_TextAlignment alignment = HPDF_TALIGN_CENTER;
        float fontSize = 12.f;
    };
    using TableCustomRule = std::function<CellCustomParams( int row, int column, const std::string& cellValueText )>;
    // add rule to customize table cells
    void setTableCustomRule( TableCustomRule rule ) { tableCustomRule_ = rule; }

    // SP::maybe protected
    HPDF_Page getActivePage();
    HPDF_Font getFont();
private:
    struct TextParams;
    // common method for adding different types of text
    void addText_( const std::string& text, const TextParams& params );

    // draw text in specific rect on page
    // text will be cropped by rect
    void drawTextRect_( const std::string& text, const MR::Box2f& rect, const TextParams& params );

    // draw rect (filled with border)
    void drawRect_( const MR::Box2f& rect, const MR::Color& fillColor, const MR::Color& strokeColor );

    struct TextCellParams;
    void drawTextCell_( const std::string& text, const TextCellParams& params );

    // close pdf document without saving. After this impossible add anything in document.
    void reset_();

    // count the number of rows with auto-transfer in mind for a given page (page, font and font size)
    int calcTextLinesCount_( const std::string& text );

    struct State;
    std::unique_ptr<State> state_;

    PdfParameters params_;

    float cursorX_ = 0;
    float cursorY_ = 0;

    bool checkDocument_( const std::string& logAction ) const;
    void moveCursorToNewLine();

    // table parts
    int rowCounter_ = 0;
    struct ColumnInfo
    {
        float width = 100;
        std::string valueFormat = "{}";
    };
    std::vector<ColumnInfo> columnsInfo_;
    TableCustomRule tableCustomRule_;
    struct TableGeneralParams
    {
        MR::Color colorTitleText = MR::Color::white();
        MR::Color colorTitleBg{ 42, 102, 246 };

        MR::Color colorCellText = MR::Color::black();
        MR::Color colorCellBg1{ 170, 194, 251 };
        MR::Color colorCellBg2{ 212, 224, 253 };

        MR::Color colorLines = MR::Color::white();

        float fontSize = 12.f;
    } tableParams_;
};

} // namespace SI

#endif // _WIN32
