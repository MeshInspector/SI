#include "Utils/PathUtils.h"

#include <gtest/gtest.h>

#include <filesystem>

namespace PathUtils
{

TEST( SmileInspectorTests_PathUtils, ExtensionIsMatchedWhateverItsLetterCase )
{
    EXPECT_TRUE( hasExtension( "case.zip", FileExtension::Zip ) );
    EXPECT_TRUE( hasExtension( "case.ZIP", FileExtension::Zip ) );
    EXPECT_TRUE( hasExtension( "C:/cases/Case.Zip", FileExtension::Zip ) );
    EXPECT_TRUE( hasExtension( std::filesystem::path( u8"кейс.zip" ), FileExtension::Zip ) );
    EXPECT_TRUE( hasExtension( "theme.JSON", FileExtension::Json ) );
    EXPECT_TRUE( hasExtension( "shot.png", FileExtension::Png ) );
    EXPECT_TRUE( hasExtension( "teeth.ctm", FileExtension::Ctm ) );
}

TEST( SmileInspectorTests_PathUtils, JpgTakesJpegToo )
{
    EXPECT_TRUE( hasExtension( "photo.jpg", FileExtension::Jpg ) );
    EXPECT_TRUE( hasExtension( "photo.JPEG", FileExtension::Jpg ) );
    EXPECT_FALSE( hasExtension( "photo.jpe", FileExtension::Jpg ) );
}

TEST( SmileInspectorTests_PathUtils, OnlyLastExtensionCounts )
{
    EXPECT_FALSE( hasExtension( "archive.zip.bak", FileExtension::Zip ) );
    EXPECT_TRUE( hasExtension( "archive.tar.zip", FileExtension::Zip ) );
    EXPECT_FALSE( hasExtension( "case.zip", FileExtension::Json ) );
}

TEST( SmileInspectorTests_PathUtils, NameWithoutExtensionHasNone )
{
    EXPECT_FALSE( hasExtension( "zip", FileExtension::Zip ) );
    EXPECT_FALSE( hasExtension( "", FileExtension::Zip ) );
    EXPECT_FALSE( hasExtension( "folder.zip/", FileExtension::Zip ) );
    // a dot file has no extension: ".zip" is its whole name
    EXPECT_FALSE( hasExtension( ".zip", FileExtension::Zip ) );
}

} // namespace PathUtils
