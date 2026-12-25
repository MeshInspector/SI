#include "DataModelUtils/i18n.h"

#include "Utils/Translator.h"

#include "MRMesh/MRExpected.h"
#include "MRViewer/MRI18n.h"

#include <fmt/format.h>
#include <gtest/gtest.h>

#include <string>

namespace
{

// Translation that shows everything translator was given
std::string sShowText( const Utils::TranslatableText& text )
{
    return fmt::format( "[{}|{}|{}|{}]", text.context, text.text, text.plural, text.count );
}

class Translator : public testing::Test
{
protected:
    void TearDown() override { Utils::installTranslator( nullptr ); }
};

} // namespace

TEST_F( Translator, OriginalIsReturnedWithoutTranslator )
{
    EXPECT_EQ( Utils::translate( "Save" ), "Save" );
    EXPECT_EQ( Utils::translate( "Jaw switcher", "Upper jaw" ), "Upper jaw" );
    EXPECT_EQ( Utils::translate( "{} tooth", "{} teeth", 1 ), "{} tooth" );
    EXPECT_EQ( Utils::translate( "{} tooth", "{} teeth", 3 ), "{} teeth" );
    EXPECT_EQ( Utils::translate( "Chart", "{} tooth", "{} teeth", 0 ), "{} teeth" );
}

TEST_F( Translator, EveryFormReachesTranslator )
{
    Utils::installTranslator( &sShowText );
    EXPECT_EQ( Utils::translate( "Save" ), "[|Save||1]" );
    EXPECT_EQ( Utils::translate( "Jaw switcher", "Upper jaw" ), "[Jaw switcher|Upper jaw||1]" );
    EXPECT_EQ( Utils::translate( "{} tooth", "{} teeth", 3 ), "[|{} tooth|{} teeth|3]" );
    EXPECT_EQ( Utils::translate( "Chart", "{} tooth", "{} teeth", 3 ), "[Chart|{} tooth|{} teeth|3]" );
}

TEST_F( Translator, MacrosCallTranslatorAfterHeaderOfMeshLib )
{
    Utils::installTranslator( &sShowText );
    EXPECT_STREQ( _tr( "Save" ), "[|Save||1]" );
    EXPECT_EQ( s_tr( "Jaw switcher", "Upper jaw" ), "[Jaw switcher|Upper jaw||1]" );

    Utils::installTranslator( []( const Utils::TranslatableText& ) { return std::string( "Zuby: {}" ); } );
    EXPECT_EQ( fmt::format( f_tr( "Teeth: {}" ), 3 ), "Zuby: 3" );
}

TEST_F( Translator, CancellationIsNotTranslated )
{
    Utils::installTranslator( &sShowText );
    EXPECT_EQ( translateError( MR::stringOperationCanceled() ), MR::stringOperationCanceled() );
    EXPECT_EQ( translateError( "No case" ), "[|No case||1]" );
}
